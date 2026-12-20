/* 画面の文字 (Dear ImGui) と会話ログの日本語化
 *
 *  - nac.exe に組み込まれた Dear ImGui の関数を、機械語の並び（署名）で探す。番地は決め打ちしない。
 *  - ImFont::RenderText と ImFontCalcTextSizeEx の入口で、英語の文字列を訳に差し替える。
 *    幅の計算と描画の両方で同じ訳を使うので、並びが崩れない。ウインドウの名前などの ID は変えない。
 *  - 使われたフォントに、東雲 16 ドットの日本語の字形を合成する（1 フレームを表示した後に）。
 *  - 日本語を含む文は、ImFontCalcWordWrapPositionEx の代わりに 1 字単位（禁則つき）で折り返す。
 *  - 会話ログ: 英語の受け口 (g_noxLogCallback) を差し替え、届いた英語は控えるだけにする。
 *    画面で訳した右欄の段落のうち、英語が届いたものを日本語で書き込む (nacjp.c の log_screen)。
 */
#include "nacjp.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <float.h>

/* ------------------------------------------------------------------ 署名 */
/* Dear ImGui 1.92.7 を MSVC 14.52 /O2 で作ったときの関数の頭 48 バイト。?? は番地などで変わる所 */
static const char SIG_RENDERTEXT[] = "4C 8B DC 4D 89 4B 20 F3 0F 11 54 24 18 49 89 53 10 49 89 4B 08 55 41 54 41 57 48 81 EC 30 01 00 00 F3 41 0F 2C 41 04 4C 8B A4 24 78 01 00 00 48";
static const char SIG_CALCTEXT[]   = "48 8B C4 48 89 50 10 53 56 48 81 EC D8 00 00 00 48 8B 9C 24 18 01 00 00 48 8B F1 48 89 78 E8 48 8B FA 4C 89 68 D8 4C 89 70 D0 4C 8B B4 24 28 01";
static const char SIG_WRAP[]       = "40 53 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 98 00 00 00 0F 29 B4 24 80 00 00 00 4D 8B F9 0F 29 7C 24 70 4D 8B E8 44 0F 29 44 24 60 0F 28 F1";
static const char SIG_ADDFONT[]    = "40 53 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 28 48 8B F2 48 8B F9 48 83 B9 B0 02 00 00 00 75 05 E8 ?? ?? ?? ?? 4C 63 67 68 45 33 ED 41 BE 08";

static uint8_t *g_text; static size_t g_ntext;

static int parse_sig(const char *s, uint8_t *b, uint8_t *m)
{
    int n = 0;
    while (*s) {
        if (*s == ' ') { s++; continue; }
        if (s[0] == '?') { b[n] = 0; m[n] = 0; n++; s += 2; continue; }
        b[n] = (uint8_t)strtoul((char[3]){ s[0], s[1], 0 }, NULL, 16); m[n] = 1; n++; s += 2;
    }
    return n;
}

/* 署名に合う所がちょうど一つならその番地 */
static uint8_t *find_sig(const char *sig)
{
    uint8_t b[128], m[128], *hit = NULL;
    int n = parse_sig(sig, b, m), k;
    size_t i;
    for (i = 0; i + n <= g_ntext; i++) {
        if (g_text[i] != b[0]) continue;
        for (k = 1; k < n; k++) if (m[k] && g_text[i + k] != b[k]) break;
        if (k < n) continue;
        if (hit) return NULL;       /* 二つ以上: 使わない */
        hit = g_text + i;
    }
    return hit;
}

/* 関数の頭 steal バイト（命令の切れ目）を写した中継を作り、頭を自分の関数への飛び先に替える */
static void *hook_inline(uint8_t *fn, int steal, void *mine)
{
    uint8_t *tr;
    DWORD op;
    if (steal < 14) return NULL;
    tr = (uint8_t *)VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!tr) return NULL;
    memcpy(tr, fn, steal);
    tr[steal] = 0xFF; tr[steal + 1] = 0x25; *(uint32_t *)(tr + steal + 2) = 0;   /* jmp [rip+0] */
    *(uint64_t *)(tr + steal + 6) = (uint64_t)(fn + steal);
    VirtualProtect(tr, 64, PAGE_EXECUTE_READ, &op);
    if (!VirtualProtect(fn, steal, PAGE_EXECUTE_READWRITE, &op)) return NULL;
    memset(fn, 0xCC, steal);
    fn[0] = 0xFF; fn[1] = 0x25; *(uint32_t *)(fn + 2) = 0;
    *(uint64_t *)(fn + 6) = (uint64_t)mine;
    VirtualProtect(fn, steal, op, &op);
    FlushInstructionCache(GetCurrentProcess(), fn, steal);
    return tr;
}

/* ------------------------------------------------------------------ UI の訳の表 */
typedef struct { uint64_t h; const char *ja; int len; } UiEnt;
static UiEnt *g_ui; static size_t g_nui;
/* 値の入る形: 決まった部分 (数は # にした形) の長さとハッシュの並び。間に値が入る */
#define PAT_SEG 8
typedef struct { int nseg; int len[PAT_SEG]; uint64_t h[PAT_SEG]; const char *ja; int jalen; } UiPat;
static UiPat *g_pat; static int g_npat;
static FILETIME g_ui_time;

static int ui_cmp(const void *a, const void *b)
{
    uint64_t x = ((const UiEnt *)a)->h, y = ((const UiEnt *)b)->h;
    return x < y ? -1 : x > y;
}

static void load_ui(void)
{
    char path[MAX_PATH], line[16384];
    FILE *f;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    size_t cap = 0;
    sprintf(path, "%snacui.tsv", g_dir);
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa)) g_ui_time = fa.ftLastWriteTime;
    f = fopen(path, "rb");
    if (!f) { jlog("UI の表がない"); return; }
    g_nui = 0;   /* 古い表の文字列は放さない（描画中の参照が残るため） */
    g_ui = NULL; g_pat = NULL; g_npat = 0;
    while (fgets(line, sizeof line, f)) {
        char *t, *e, *o, *p;
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        e = line + strlen(line);
        while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        t = strchr(line, '\t'); if (!t) continue; *t++ = 0;
        /* \n を改行に */
        o = (char *)malloc(strlen(t) + 1);
        for (p = o; *t; t++) {
            if (t[0] == '\\' && t[1] == 'n') { *p++ = '\n'; t++; }
            else *p++ = *t;
        }
        *p = 0;
        if (line[0] == 'P') {   /* P長さ:ハッシュ,長さ:ハッシュ,... */
            UiPat pt; char *q = line + 1;
            memset(&pt, 0, sizeof pt);
            while (*q && pt.nseg < PAT_SEG) {
                pt.len[pt.nseg] = (int)strtol(q, &q, 10);
                if (*q == ':') q++;
                pt.h[pt.nseg++] = _strtoui64(q, &q, 16);
                if (*q == ',') q++;
            }
            if (pt.nseg < 2) continue;
            pt.ja = o; pt.jalen = (int)(p - o);
            g_pat = (UiPat *)realloc(g_pat, (g_npat + 1) * sizeof(UiPat));
            g_pat[g_npat++] = pt;
            continue;
        }
        if (g_nui >= cap) { cap = cap ? cap * 2 : 2048; g_ui = (UiEnt *)realloc(g_ui, cap * sizeof(UiEnt)); }
        g_ui[g_nui].h = _strtoui64(line, NULL, 16);
        g_ui[g_nui].ja = o;
        g_ui[g_nui].len = (int)(p - o);
        g_nui++;
    }
    fclose(f);
    qsort(g_ui, g_nui, sizeof(UiEnt), ui_cmp);
    jlog("UI の表 %u 件、値の入る形 %d 件", (unsigned)g_nui, g_npat);
}

static const UiEnt *ui_find(uint64_t h)
{
    size_t lo = 0, hi = g_nui;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        if (g_ui[m].h == h) return &g_ui[m];
        if (g_ui[m].h < h) lo = m + 1; else hi = m;
    }
    return NULL;
}

#ifdef NACJP_TEST
/* 訳のない文字列を一度ずつ記録する */
static void ui_miss(const char *b, size_t n)
{
    static uint64_t seen[16384]; static int nseen;
    uint64_t h = fnv(b, n); int i, letters = 0;
    char s[1024];
    for (i = 0; i < (int)n; i++) if ((b[i] | 32) >= 'a' && (b[i] | 32) <= 'z') { letters = 1; break; }
    if (!letters) return;
    for (i = 0; i < (int)n; i++) if ((uint8_t)b[i] >= 0x80) return;   /* もう日本語 */
    for (i = 0; i < nseen; i++) if (seen[i] == h) return;
    if (nseen < 16384) seen[nseen++] = h;
    if (n > 1000) n = 1000;
    for (i = 0; i < (int)n; i++) s[i] = b[i] == '\n' ? '|' : b[i] == '\t' ? ' ' : b[i];
    s[n] = 0;
    jlog("UI未訳\t%016llx\t%s", (unsigned long long)h, s);
}
#else
#define ui_miss(b, n) ((void)0)
#endif

/* 値の入る形に合うか。合えば値の位置 (# にした形の中) を cs/ce に返す */
static int pat_match(const UiPat *pt, const char *t, int tn, int *cs, int *ce)
{
    int i, pos, last = pt->nseg - 1;
    if (pt->len[0] + pt->len[last] > tn) return 0;
    if (fnv(t, pt->len[0]) != pt->h[0]) return 0;
    if (fnv(t + tn - pt->len[last], pt->len[last]) != pt->h[last]) return 0;
    pos = pt->len[0];
    for (i = 1; i < last; i++) {
        int k, found = -1;
        for (k = pos; k + pt->len[i] <= tn - pt->len[last]; k++)
            if (fnv(t + k, pt->len[i]) == pt->h[i]) { found = k; break; }
        if (found < 0) return 0;
        cs[i - 1] = pos; ce[i - 1] = found;
        pos = found + pt->len[i];
    }
    if (tn - pt->len[last] - pos < 0) return 0;
    cs[last - 1] = pos; ce[last - 1] = tn - pt->len[last];
    return 1;
}

static int count_hash(const char *t, int a, int b) { int n = 0; for (; a < b; a++) n += t[a] == '#'; return n; }

/* 英語の文字列 [b,e) の訳。数を含むときは数を # にした形でも引き、訳の # に数を戻す。
   値の入る形 (表の P 行) にも当て、値は訳があれば訳して、なければそのまま戻す */
static int tr_lookup(const char *b, const char *e, const char **jb, const char **je, char *buf, int bufsz)
{
    size_t n = (size_t)(e - b), i;
    const UiEnt *r;
    char t[4096], nums[16][24];
    int pos[4097];
    int tn = 0, nn = 0, o = 0, k;
    if ((!g_nui && !g_npat) || n == 0 || n > 4000) return 0;
    r = ui_find(fnv(b, n));
    if (r) { *jb = r->ja; *je = r->ja + r->len; return 1; }
    for (i = 0; i < n;) {
        pos[tn] = (int)i;
        if (b[i] >= '0' && b[i] <= '9') {
            int m = 0;
            while (i < n && ((b[i] >= '0' && b[i] <= '9'))) { if (m < 23 && nn < 16) nums[nn][m++] = b[i]; i++; }
            if (nn < 16) { nums[nn][m] = 0; nn++; }
            t[tn++] = '#';
        } else t[tn++] = b[i++];
    }
    pos[tn] = (int)n;
    if (nn) {
        r = ui_find(fnv(t, tn));
        if (r) {
            const char *p;
            k = 0;
            for (p = r->ja; p < r->ja + r->len && o < bufsz - 32; p++) {
                if (*p == '#' && k < nn) { const char *q = nums[k++]; while (*q) buf[o++] = *q++; }
                else buf[o++] = *p;
            }
            buf[o] = 0;
            *jb = buf; *je = buf + o;
            return 1;
        }
    }
    for (k = 0; k < g_npat; k++) {
        const UiPat *pt = &g_pat[k];
        int cs[PAT_SEG], ce[PAT_SEG], w = 0, x = 0;
        const char *p;
        if (!pat_match(pt, t, tn, cs, ce)) continue;
        for (p = pt->ja; p < pt->ja + pt->jalen && o < bufsz - 64; p++) {
            if (*p == '#' && x < nn) { const char *q = nums[x++]; while (*q && o < bufsz - 64) buf[o++] = *q++; }
            else if (*p == '*' && w < pt->nseg - 1) {
                const char *vb = b + pos[cs[w]], *ve = b + pos[ce[w]];
                const UiEnt *v = ui_find(fnv(vb, (size_t)(ve - vb)));
                char gb[512]; int gn;
                if (v) { vb = v->ja; ve = v->ja + v->len; }
                else if ((gn = game_tr(vb, (int)(ve - vb), gb, sizeof gb)) > 0) { vb = gb; ve = gb + gn; }
                while (vb < ve && o < bufsz - 64) buf[o++] = *vb++;
                x += count_hash(t, cs[w], ce[w]);
                w++;
            } else buf[o++] = *p;
        }
        buf[o] = 0;
        *jb = buf; *je = buf + o;
        return 1;
    }
    /* 最後に、文字列全体をゲームの表で引く (人の名前・品物名など。数を含むものは引かない) */
    if (!nn && n >= 3 && n < 64 && !memchr(b, '\n', n)) {
        int gn = game_tr(b, (int)n, buf, bufsz);
        if (gn > 0) { *jb = buf; *je = buf + gn; return 1; }
    }
    ui_miss(b, n);
    return 0;
}

/* ------------------------------------------------------------------ 字形の合成 */
typedef struct {
    char Name[40];
    void *FontData;
    int FontDataSize;
    uint8_t FontDataOwnedByAtlas, MergeMode, PixelSnapH;
    int8_t OversampleH, OversampleV;
    uint16_t EllipsisChar;
    float SizePixels;
    const uint16_t *GlyphRanges, *GlyphExcludeRanges;
    float GlyphOffset[2];
    float GlyphMinAdvanceX, GlyphMaxAdvanceX, GlyphExtraAdvanceX;
    uint32_t FontNo, FontLoaderFlags;
    float RasterizerMultiply, RasterizerDensity, ExtraSizeScale;
    int Flags;
    void *DstFont;
    const void *FontLoader;
    void *FontLoaderData;
    uint8_t PixelSnapV;
} ImFontConfig;   /* imgui.h 1.92.7 と同じ並び */

typedef struct { int Size, Capacity; void *Data; } ImVector;
#define FONT_ATLAS(f)   (*(void **)((uint8_t *)(f) + 8))
#define FONT_SIZE(f)    (*(float *)((uint8_t *)(f) + 28))
#define FONT_SOURCES(f) ((ImVector *)((uint8_t *)(f) + 32))
static const char k_jpname[] = "NacJP Shinonome16";

typedef void *(*PFN_AddFont)(void *atlas, const ImFontConfig *cfg);
static PFN_AddFont g_AddFont;
static void *g_ttf; static int g_nttf;
static void *g_used[32]; static int g_nused;   /* この 1 フレームで使われたフォント */

static void note_font(void *f)
{
    int i;
    for (i = 0; i < g_nused; i++) if (g_used[i] == f) return;
    if (g_nused < 32) g_used[g_nused++] = f;
}

static int has_jp(void *f)
{
    ImVector *v = FONT_SOURCES(f);
    int i;
    for (i = 0; i < v->Size; i++) {
        ImFontConfig *c = ((ImFontConfig **)v->Data)[i];
        if (c && !strcmp(c->Name, k_jpname)) return 1;
    }
    return 0;
}

static void merge_fonts(void)
{
    int i;
    for (i = 0; i < g_nused; i++) {
        void *f = g_used[i];
        __try {
            if (!FONT_ATLAS(f) || has_jp(f)) continue;
            {
                ImFontConfig c;
                memset(&c, 0, sizeof c);
                strcpy(c.Name, k_jpname);
                c.FontData = g_ttf; c.FontDataSize = g_nttf;
                c.FontDataOwnedByAtlas = 0;
                c.MergeMode = 1;
                c.PixelSnapH = 1; c.OversampleH = 1; c.OversampleV = 1;
                c.SizePixels = 0;   /* 主のフォントと同じ大きさ */
                c.GlyphMaxAdvanceX = FLT_MAX;
                c.RasterizerMultiply = 1.0f; c.RasterizerDensity = 1.0f; c.ExtraSizeScale = 1.0f;
                c.DstFont = f;
                g_AddFont(FONT_ATLAS(f), &c);
                jlog("字形を合成 font=%p size=%.1f", f, FONT_SIZE(f));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    g_nused = 0;
}

/* ------------------------------------------------------------------ 文字列の差し替え */
typedef void (*PFN_RenderText)(void *font, void *dl, float size, const float *pos, uint32_t col, const float *clip,
                               const char *b, const char *e, float wrap, int flags);
typedef float *(*PFN_CalcEx)(float *ret, void *font, float size, float maxw, float wrapw, const char *b,
                             const char *ed, const char *e, const char **rem, float *off, int flags);
typedef const char *(*PFN_WrapEx)(void *font, float size, const char *b, const char *e, float wrapw, int flags);
static PFN_RenderText real_RenderText;
static PFN_CalcEx real_CalcEx;
static PFN_WrapEx real_WrapEx;

static void my_RenderText(void *font, void *dl, float size, const float *pos, uint32_t col, const float *clip,
                          const char *b, const char *e, float wrap, int flags)
{
    char buf[4096];
    const char *jb, *je;
    note_font(font);
    if (b) {
        if (!e) e = b + strlen(b);
        if (tr_lookup(b, e, &jb, &je, buf, sizeof buf)) { b = jb; e = je; }
    }
    real_RenderText(font, dl, size, pos, col, clip, b, e, wrap, flags);
}

static float *my_CalcEx(float *ret, void *font, float size, float maxw, float wrapw, const char *b,
                        const char *ed, const char *e, const char **rem, float *off, int flags)
{
    char buf[4096];
    const char *jb, *je;
    /* 残りの位置を返す呼び方（入力欄・省略表示）は、元の文字列の中を指す必要があるので訳さない */
    if (b && !rem) {
        const char *end = e ? e : b + strlen(b);
        if ((ed == end || !ed) && tr_lookup(b, end, &jb, &je, buf, sizeof buf)) { b = jb; ed = e = je; }
    }
    return real_CalcEx(ret, font, size, maxw, wrapw, b, ed, e, rem, off, flags);
}

/* 1 字の幅 */
static float char_adv(void *font, float size, const char *s, const char *n)
{
    float r[2];
    real_CalcEx(r, font, size, FLT_MAX, 0.0f, s, n, n, NULL, NULL, 0);
    return r[0];
}

static int u8len(const char *s) { uint8_t c = (uint8_t)*s; return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }
static uint32_t u8dec(const char *s)
{
    const uint8_t *p = (const uint8_t *)s;
    if (p[0] < 0x80) return p[0];
    if (p[0] < 0xE0) return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    if (p[0] < 0xF0) return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    return ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
}
static int jp_no_start(uint32_t u)
{
    static const uint32_t k[] = {0x3001,0x3002,0xFF0C,0xFF0E,0x30FB,0xFF1A,0xFF1B,0xFF1F,0xFF01,0x30FC,0xFF09,0x300D,0x300F,
        0x3011,0x3015,0xFF5D,0x3009,0x300B,0x3041,0x3043,0x3045,0x3047,0x3049,0x3063,0x3083,0x3085,0x3087,0x30A1,0x30A3,
        0x30A5,0x30A7,0x30A9,0x30C3,0x30E3,0x30E5,0x30E7,0x2026,0x301C,0x2019,0x201D,')',']','!','?',',','.',':',';',0};
    int i;
    for (i = 0; k[i]; i++) if (k[i] == u) return 1;
    return 0;
}
static int jp_no_end(uint32_t u) { return u == 0x300C || u == 0x300E || u == 0xFF08 || u == '(' || u == 0x3010 || u == 0x201C || u == 0x2018; }
static int is_wordc(uint32_t u) { return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '\'' || u == '-' || u == '#'; }

/* 日本語を含む文の折り返し: 幅を超える字の前で切る。英単語は割らず、行頭禁則の字は前の行に残す */
static const char *my_WrapEx(void *font, float size, const char *b, const char *e, float wrapw, int flags)
{
    const char *s, *nl;
    int jp = 0;
    for (s = b; s < e && *s != '\n'; s++) if ((uint8_t)*s >= 0x80) { jp = 1; break; }
    if (!jp) return real_WrapEx(font, size, b, e, wrapw, flags);
    nl = b;
    {
        float w = 0;
        const char *last_break = NULL;
        s = b;
        while (s < e) {
            const char *n = s + u8len(s);
            uint32_t u = u8dec(s);
            float cw;
            if (u == '\n') return s;
            if (u == '\r') { s = n; continue; }
            if (n > e) n = e;
            cw = char_adv(font, size, s, n);
            if (w + cw > wrapw && s > b) {
                /* 行頭禁則: 句読点などは前の行にぶら下げる */
                if (jp_no_start(u)) return n;
                /* 英単語の途中なら、単語の頭まで戻す（行頭からの単語なら割る） */
                if (is_wordc(u) && last_break && last_break > b) return last_break;
                return s;
            }
            w += cw;
            /* 次の字の前で切れるか */
            if (u == ' ' || (!is_wordc(u) && !jp_no_end(u))) last_break = n;
            s = n;
        }
        return e;
    }
}

/* ------------------------------------------------------------------ 会話ログ */
typedef void (*PFN_Log)(char ch, int flush);   /* bool は 1 バイトで渡る */
static PFN_Log *g_logcb;          /* nac.exe の g_noxLogCallback の場所 */
static PFN_Log real_log;
static char g_en[8192]; static int g_nen, g_enmark;   /* 届いた英語（空白を除く）と、前に画面と照らした所 */

static void my_log(char ch, int flush)
{
    (void)flush;
    if (ch <= ' ' || ch > '~') return;
    if (g_nen >= (int)sizeof g_en) {
        int cut = (int)sizeof g_en / 2;
        memmove(g_en, g_en + cut, g_nen - cut);
        g_nen -= cut; g_enmark = g_enmark > cut ? g_enmark - cut : 0;
    }
    g_en[g_nen++] = ch;
}

/* cpuconstants (全版で同じ値の欄を手がかりに) のすぐ後ろにある受け口を探す */
static int is_log_tramp(const uint8_t *p)
{
    int i;
    /* movzx eax,cl / mov rcx,[rip+x] / test rcx,rcx / je / ... / jmp rel32 */
    if (!(p[0] == 0x0F && p[1] == 0xB6 && p[2] == 0xC1 && p[3] == 0x48 && p[4] == 0x8B && p[5] == 0x0D)) return 0;
    for (i = 10; i < 40; i++) if (p[i] == 0xE9) return 1;
    return 0;
}

static void find_logcb(HMODULE m)
{
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)m;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)((uint8_t *)m + dh->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    int s;
    for (s = 0; s < nh->FileHeader.NumberOfSections; s++) {
        uint32_t *u; size_t n, j;
        if (!(sh[s].Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        u = (uint32_t *)((uint8_t *)m + sh[s].VirtualAddress);
        n = sh[s].Misc.VirtualSize / 4;
        for (j = 0; j + 64 < n; j++) {
            size_t k;
            if (!(u[j] == 0x11600 && u[j + 3] == 0x421 && u[j + 4] == 0x420 && u[j + 2] == u[j + 1] + 2 && u[j + 12] == 5)) continue;
            for (k = (j + 17 + 1) & ~(size_t)1; k < j + 64; k += 2) {
                uint8_t *v = *(uint8_t **)(u + k);
                if (v >= g_text && v < g_text + g_ntext - 64 && is_log_tramp(v)) {
                    g_logcb = (PFN_Log *)(u + k);
                    jlog("ログの受け口 %p", (void *)g_logcb);
                    return;
                }
            }
        }
    }
}

/* フレームごと: 受け口が元に戻されていたら差し替え直す */
static void watch_log(void)
{
    static DWORD t;
    if (!g_logcb) {
        DWORD now = GetTickCount();
        if (now - t < 1000) return;
        t = now;
        __try { find_logcb(GetModuleHandleA(NULL)); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (!g_logcb) return;
    }
    if (*g_logcb != (PFN_Log)my_log && *g_logcb) {
        real_log = *g_logcb;
        *g_logcb = (PFN_Log)my_log;
    }
}

int log_active(void) { return real_log != NULL; }

/* 英文 (空白を除いた形) が、前に画面と照らした所より後に届いたか */
int log_en_recent(const char *en, int n)
{
    int i, from = g_enmark > 64 ? g_enmark - 64 : 0;
    if (n <= 0) return 0;
    for (i = from; i + n <= g_nen; i++)
        if (g_en[i] == en[0] && !memcmp(g_en + i, en, n)) return 1;
    return 0;
}

void log_mark(void) { g_enmark = g_nen; }

/* 段落を書き込む (UTF-32 → UTF-8)。行の区切りは改行に */
void log_write(const uint32_t *s, int n)
{
    int i;
    if (!real_log) return;
    for (i = 0; i < n; i++) {
        uint32_t c = s[i];
        if (c == '\n') { real_log('\n', 1); continue; }
        if (c < 0x80) real_log((char)c, 0);
        else if (c < 0x800) { real_log((char)(0xC0 | (c >> 6)), 0); real_log((char)(0x80 | (c & 63)), 0); }
        else { real_log((char)(0xE0 | (c >> 12)), 0); real_log((char)(0x80 | ((c >> 6) & 63)), 0); real_log((char)(0x80 | (c & 63)), 0); }
    }
    real_log('\n', 1);
}

/* ------------------------------------------------------------------ 1 フレームの表示の後 */
typedef int (*PFN_Swap)(void *win);   /* SDL3: bool SDL_GL_SwapWindow(SDL_Window*) */
static PFN_Swap real_Swap;

static int my_Swap(void *win)
{
    int r = real_Swap(win);
    if (g_AddFont && g_ttf) merge_fonts();
    watch_log();
#ifdef NACJP_TEST
    {
        static DWORD last;
        DWORD now = GetTickCount();
        if (now - last > 1000) {
            char path[MAX_PATH]; WIN32_FILE_ATTRIBUTE_DATA fa;
            last = now;
            sprintf(path, "%snacui.tsv", g_dir);
            if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa) && CompareFileTime(&fa.ftLastWriteTime, &g_ui_time)) load_ui();
        }
    }
#endif
    return r;
}

static void load_ttf(void)
{
    char path[MAX_PATH];
    FILE *f;
    long n;
    sprintf(path, "%sshnm16jp.ttf", g_dir);
    f = fopen(path, "rb");
    if (!f) { jlog("日本語の字形がない"); return; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    g_ttf = malloc(n);
    if (g_ttf && fread(g_ttf, 1, n, f) == (size_t)n) g_nttf = (int)n;
    else { free(g_ttf); g_ttf = NULL; }
    fclose(f);
}

void ui_init(HMODULE exe)
{
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)exe;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)((uint8_t *)exe + dh->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    uint8_t *rt, *ce, *wr, *af;
    int s;
    for (s = 0; s < nh->FileHeader.NumberOfSections; s++)
        if (!memcmp(sh[s].Name, ".text", 6)) { g_text = (uint8_t *)exe + sh[s].VirtualAddress; g_ntext = sh[s].Misc.VirtualSize; }
    if (!g_text) return;
    load_ui();
    load_ttf();
    rt = find_sig(SIG_RENDERTEXT);
    ce = find_sig(SIG_CALCTEXT);
    wr = find_sig(SIG_WRAP);
    af = find_sig(SIG_ADDFONT);
    jlog("ImGui の関数 RenderText=%p CalcTextSizeEx=%p Wrap=%p AddFont=%p", rt, ce, wr, af);
    /* 文字列の差し替えは、描画と幅の計算の両方がそろったときだけ */
    if (rt && ce) {
        real_RenderText = (PFN_RenderText)hook_inline(rt, 17, (void *)my_RenderText);
        real_CalcEx = (PFN_CalcEx)hook_inline(ce, 16, (void *)my_CalcEx);
        if (wr) real_WrapEx = (PFN_WrapEx)hook_inline(wr, 20, (void *)my_WrapEx);
    }
    g_AddFont = (PFN_AddFont)af;
    hook_iat(exe, "SDL3.dll", "SDL_GL_SwapWindow", (void *)my_Swap, (void **)&real_Swap);
}
