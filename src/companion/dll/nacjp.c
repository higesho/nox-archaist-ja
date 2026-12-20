/* Nox Archaist Companion 日本語化 (winmm.dll 代理)
 *
 * しくみ
 *  1. nac.exe のデータ領域から、内蔵の AppleWin のページ表 (memshadow / memwrite) を探し、
 *     Apple //e の主メモリ・補助メモリ・作業用の像 (mem) の場所を知る。
 *  2. 補助メモリ $5900 の字形 (FONT1) が読み込まれたら、元の字形を控えてから
 *     「見えない目印」の字形に替える。画素は 0 で、各行の bit7 に文字コードが入る。
 *     ゲームが描いた文字は黒で見えず、画面メモリには文字コードが残る。
 *  3. ゲームの絵 (BGRA) がテクスチャに送られる直前 (glTexSubImage2D) に、
 *     表示中のハイレゾ画面から文字を読み戻し、英文 (空白を除いた形) の FNV-1a で訳を引き、
 *     12 ドットの東雲フォントで絵の写しに描いてから送る。
 *     画面にあるのが長い文の一部なら、エミュレータのメモリから元の文を探して丸ごと引く。
 *  4. 会話ログの受け口 (g_noxLogCallback) と画面の文字 (Dear ImGui) は nacui.c で訳す。
 * nac.exe やゲームのファイルは書き換えない。
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include "font12.inc"
#include "nacjp.h"

void proxy_init(void);

/* ------------------------------------------------------------------ 記録 */
char g_dir[MAX_PATH];  /* NacJP フォルダ (末尾 \) */
#ifdef NACJP_TEST
static CRITICAL_SECTION g_logcs;
void jlog(const char *fmt, ...)
{
    char p[MAX_PATH]; FILE *f; va_list ap;
    EnterCriticalSection(&g_logcs);
    sprintf(p, "%snacjp_log.txt", g_dir);
    f = fopen(p, "a");
    if (f) { va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap); fputc('\n', f); fclose(f); }
    LeaveCriticalSection(&g_logcs);
}
#endif

uint64_t fnv(const void *p, size_t n)
{
    const uint8_t *s = (const uint8_t *)p; uint64_t h = 1469598103934665603ULL;
    while (n--) { h ^= *s++; h *= 1099511628211ULL; }
    return h;
}

/* ------------------------------------------------------------------ メモリ探し */
static uint8_t *g_main, *g_img;            /* 主メモリの置き場と作業用の像 (mem) */
static uint8_t *g_auxc[8]; static int g_nauxc; /* 補助メモリの候補。字形が見つかったものに決める */
static uint8_t *g_aux;
static uint8_t *volatile *g_shadow;        /* memshadow[256] */
static volatile LONG g_ready;

static int readable(const void *p, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi;
    const uint8_t *a = (const uint8_t *)p;
    while (n) {
        size_t k;
        if (!VirtualQuery(a, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT ||
            !(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE))) return 0;
        k = (size_t)((uint8_t *)mbi.BaseAddress + mbi.RegionSize - a);
        if (k >= n) return 1;
        n -= k; a += k;
    }
    return 1;
}

/* 主か補助の 1 バイトの場所。そのページが作業用の像に写っていれば像の方が新しい */
static __inline uint8_t *bank_ptr(uint32_t idx)
{
    uint8_t *b = idx < 0x10000 ? g_main : g_aux;
    uint32_t a = idx & 0xFFFF;
    if (!b) return NULL;
    if (a < 0xC000 && g_shadow[a >> 8] == b + (a & 0xFF00)) return g_img + a;
    return b + a;
}
static __inline uint8_t rd(uint32_t idx) { uint8_t *p = bank_ptr(idx); return p ? *p : 0; }

/* 表 p[0..255] が memshadow らしいか。主メモリの置き場を返す */
static uint8_t *shadow_main(uint8_t **p)
{
    uintptr_t v[2] = {0, 0}; int n[2] = {0, 0}, i;
    for (i = 0; i < 0xC0; i++) {
        uintptr_t b = (uintptr_t)p[i] - (uintptr_t)i * 256;
        if (!p[i] || ((uintptr_t)p[i] >> 47)) return NULL;
        if (!v[0] || v[0] == b) { v[0] = b; n[0]++; }
        else if (!v[1] || v[1] == b) { v[1] = b; n[1]++; }
        else return NULL;
    }
    i = n[0] >= n[1] ? 0 : 1;
    if (n[i] < 100) return NULL;
    /* 表の始まりを確かめる: ゼロページとスタックは同じ置き場、$C0 は RAM の並びから外れる */
    if ((uintptr_t)p[0] != (uintptr_t)p[1] - 0x100) return NULL;
    {
        uintptr_t c = (uintptr_t)p[0xC0] - 0xC000;
        if (c == v[0] || c == v[1]) return NULL;
    }
    /* 主メモリは $08..$1F のページで必ず使われる */
    if ((uintptr_t)p[0x10] - 0x1000 != v[i]) return NULL;
    return (uint8_t *)v[i];
}

/* memwrite らしいか ($C0..$CF は書けないので NULL)。作業用の像を返す */
static uint8_t *write_img(uint8_t **p)
{
    uintptr_t m = (uintptr_t)p[0x10] - 0x1000; int i, n = 0;
    for (i = 0xC0; i < 0xD0; i++) if (p[i]) return NULL;
    if (!m || (m & 0xFFFF)) return NULL;              /* 像は 64KB 境界に置かれる */
    for (i = 2; i < 0xC0; i++) if ((uintptr_t)p[i] - (uintptr_t)i * 256 == m) n++;
    return n >= 100 ? (uint8_t *)m : NULL;
}

static void add_auxc(uint8_t *p)
{
    int i;
    if (!p || p == g_main || p == g_img || g_nauxc >= 8) return;
    for (i = 0; i < g_nauxc; i++) if (g_auxc[i] == p) return;
    if (!readable(p, 0x10000)) return;
    g_auxc[g_nauxc++] = p;
}

static int find_mem(void)
{
    HMODULE m = GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)m;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)((uint8_t *)m + dh->e_lfanew);
    IMAGE_SECTION_HEADER *sh = IMAGE_FIRST_SECTION(nh);
    int s;
    for (s = 0; s < nh->FileHeader.NumberOfSections; s++) {
        uint8_t **q; size_t n, j;
        if (!(sh[s].Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        q = (uint8_t **)((uint8_t *)m + sh[s].VirtualAddress);
        n = sh[s].Misc.VirtualSize / 8;
        __try {
            for (j = 0; j + 256 + 8 + 256 <= n; j++) {
                uint8_t *mainb, *img = NULL; size_t k;
                if (!q[j + 0x10] || !q[j + 0x11] || q[j + 0x11] - q[j + 0x10] != 0x100) continue;
                mainb = shadow_main(q + j);
                if (!mainb) continue;
                /* memwrite は memshadow のすぐ後ろ（間に数語）にある */
                for (k = j + 256; k <= j + 256 + 8 && !img; k++) img = write_img(q + k);
                if (!img || !readable(mainb, 0x10000) || !readable(img, 0x10000)) continue;
                g_main = mainb; g_img = img; g_shadow = (uint8_t *volatile *)(q + j);
                /* 補助メモリ: 主メモリのすぐ後ろ (GameLink の共有領域) か、
                   memshadow に現れたもう一つの置き場か、主メモリを指す変数の近くの置き場 */
                add_auxc(mainb + 0x10000);
                {
                    int i;
                    for (i = 0; i < 0xC0; i++) {
                        uint8_t *b = q[j + i] - i * 256;
                        if (b != mainb) add_auxc(b);
                    }
                    for (k = 0; k < n; k++) if (q[k] == mainb) {
                        size_t d;
                        for (d = (k > 8 ? k - 8 : 0); d < k + 8 && d < n; d++)
                            if (q[d] && !((uintptr_t)q[d] & 0xFFF) && !((uintptr_t)q[d] >> 47)) add_auxc(q[d]);
                    }
                }
                jlog("メモリ発見 shadow=%p main=%p img=%p 補助の候補 %d", (void *)g_shadow, g_main, g_img, g_nauxc);
                return 1;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    return 0;
}

/* ------------------------------------------------------------------ 字形の差し替え */
#define FONTIDX (0x10000 + 0x5900)
static uint8_t g_orig[768];
static volatile LONG g_have_orig;
static uint8_t g_mark[768];
/* 読み込まれた FONT1 の FNV-1a（版ごと）。字形そのものは持たない */
static const uint64_t k_font_hash[] = {
#include "fonthash.inc"
    0
};
static __inline int is_special(int c) { return (c >= 0x5B && c <= 0x5F) || c >= 0x7B; }
/* 元の字形から文字を引く表 (画面に元の字形が残った場合のため) */
typedef struct { uint64_t key; uint8_t code, inv; } GKey;
static GKey g_gk[192]; static int g_ngk;

static int gk_cmp(const void *a, const void *b)
{
    uint64_t x = ((const GKey *)a)->key, y = ((const GKey *)b)->key;
    return x < y ? -1 : x > y;
}

static void build_gk(void)
{
    int g, i, n = 0;
    for (g = 1; g < 96; g++) {           /* 空白は黒い所と区別できないので外す */
        uint64_t k = 0, ki = 0;
        for (i = 0; i < 8; i++) {
            k |= (uint64_t)(g_orig[g * 8 + i] & 0x7F) << (i * 8);
            ki |= (uint64_t)((g_orig[g * 8 + i] ^ 0x7F) & 0x7F) << (i * 8);
        }
        if (k == 0 || k == 0x7F7F7F7F7F7F7F7FULL || ki == 0 || ki == 0x7F7F7F7F7F7F7F7FULL) continue;
        if (is_special(0x20 + g)) continue;   /* 題字の欠片は元の字形で読まない */
        g_gk[n].key = k; g_gk[n].code = (uint8_t)(0x20 + g); g_gk[n].inv = 0; n++;
        g_gk[n].key = ki; g_gk[n].code = (uint8_t)(0x20 + g); g_gk[n].inv = 1; n++;
    }
    qsort(g_gk, n, sizeof(GKey), gk_cmp);
    g_ngk = n;
}

static const GKey *gk_find(uint64_t k)
{
    int lo = 0, hi = g_ngk - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (g_gk[m].key == k) return &g_gk[m];
        if (g_gk[m].key < k) lo = m + 1; else hi = m - 1;
    }
    return NULL;
}

static void make_mark(void)
{
    int g, i;
    for (g = 0; g < 96; g++) {
        for (i = 0; i < 7; i++) g_mark[g * 8 + i] = (uint8_t)(((g >> i) & 1) << 7);
        g_mark[g * 8 + 7] = 0x80;
    }
}

static int is_font(const uint8_t *p)
{
    uint64_t h = fnv(p, 768);
    const uint64_t *k;
    for (k = k_font_hash; *k; k++) if (*k == h) return 1;
    return 0;
}

/* 字形の 768 バイトを読む（ページごとに像か置き場か） */
static void read_font(uint8_t *o) { int i; for (i = 0; i < 768; i++) o[i] = rd(FONTIDX + i); }

/* エミュレータの合間 (絵を送る直前) に呼ぶ。字形が読み込まれていたら目印に替える */
static void watch_font(void)
{
    uint8_t cur[768];
    int i;
    if (!g_aux) {
        /* 補助メモリの候補のうち、$5900 に字形が入ったものに決める */
        for (i = 0; i < g_nauxc; i++) {
            g_aux = g_auxc[i];
            read_font(cur);
            if (is_font(cur)) { jlog("補助メモリ %p", g_aux); break; }
            g_aux = NULL;
        }
        if (!g_aux) return;
    }
    read_font(cur);
    if (!memcmp(cur, g_mark, 768) || !is_font(cur)) return;
    memcpy(g_orig, cur, 768);
    build_gk();
    InterlockedExchange(&g_have_orig, 1);
    /* 置き場に書き、ページが像に写っていれば像にも書く */
    memcpy(g_aux + 0x5900, g_mark, 768);
    for (i = 0; i < 3; i++)
        if (g_shadow[0x59 + i] == g_aux + 0x5900 + i * 256) memcpy(g_img + 0x5900 + i * 256, g_mark + i * 256, 256);
    jlog("字形を差し替え");
}

/* ------------------------------------------------------------------ 訳の表 */
typedef struct { uint64_t h; uint64_t ctx; uint32_t *ja; } Ent;
static Ent *g_tab; static size_t g_ntab, g_captab;
static uint32_t *g_strpool; static size_t g_npool, g_cappool;

static uint32_t *pool_add(const uint32_t *s, size_t n)
{
    uint32_t *r;
    if (g_npool + n + 1 > g_cappool) {  /* 新しい塊を取る（古いものは参照が残るので放さない） */
        g_cappool = (n + 1 > 1 << 20) ? n + 1 : 1 << 20;
        g_strpool = (uint32_t *)malloc(g_cappool * 4); g_npool = 0;
    }
    r = g_strpool + g_npool;
    memcpy(r, s, n * 4); r[n] = 0; g_npool += n + 1;
    return r;
}

static size_t utf8_to_32(const char *s, uint32_t *o, size_t max)
{
    size_t n = 0;
    while (*s && n < max) {
        uint8_t c = (uint8_t)*s;
        uint32_t u;
        if (c == '\\' && s[1] == 'n') { o[n++] = '\n'; s += 2; continue; }
        if (c < 0x80) { u = c; s++; }
        else if ((c & 0xE0) == 0xC0) { u = ((c & 0x1F) << 6) | (s[1] & 0x3F); s += 2; }
        else if ((c & 0xF0) == 0xE0) { u = ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); s += 3; }
        else { u = ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F); s += 4; }
        o[n++] = u;
    }
    return n;
}

static uint64_t ctx_hash(const char *s) { return *s ? fnv(s, strlen(s)) : 0; }

static int ent_cmp(const void *a, const void *b)
{
    const Ent *x = (const Ent *)a, *y = (const Ent *)b;
    if (x->h != y->h) return x->h < y->h ? -1 : 1;
    if (x->ctx != y->ctx) return x->ctx < y->ctx ? -1 : 1;
    return 0;
}

static FILETIME g_tab_time;
static void load_table(void)
{
    char path[MAX_PATH], line[16384];
    static uint32_t buf[8192];
    FILE *f;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    sprintf(path, "%snacjp.tsv", g_dir);
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa)) g_tab_time = fa.ftLastWriteTime;
    f = fopen(path, "rb");
    if (!f) { jlog("訳の表がない %s", path); return; }
    g_ntab = 0;
    while (fgets(line, sizeof line, f)) {
        char *t1, *t2, *e;
        size_t n;
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n') continue;
        e = line + strlen(line);
        while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
        t1 = strchr(line, '\t'); if (!t1) continue; *t1++ = 0;
        t2 = strchr(t1, '\t'); if (!t2) continue; *t2++ = 0;
        if (g_ntab >= g_captab) {
            g_captab = g_captab ? g_captab * 2 : 8192;
            g_tab = (Ent *)realloc(g_tab, g_captab * sizeof(Ent));
        }
        n = utf8_to_32(t2, buf, 8191);
        g_tab[g_ntab].h = _strtoui64(line, NULL, 16);
        g_tab[g_ntab].ctx = ctx_hash(t1);
        g_tab[g_ntab].ja = pool_add(buf, n);
        g_ntab++;
    }
    fclose(f);
    qsort(g_tab, g_ntab, sizeof(Ent), ent_cmp);
    jlog("訳の表 %u 件", (unsigned)g_ntab);
}

static const uint32_t *tab_find(uint64_t h, uint64_t ctx)
{
    size_t lo = 0, hi = g_ntab;
    Ent key; key.h = h; key.ctx = ctx;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        int c = ent_cmp(&g_tab[m], &key);
        if (c == 0) return g_tab[m].ja;
        if (c < 0) lo = m + 1; else hi = m;
    }
    return NULL;
}

static const uint32_t *lookup(uint64_t h, uint64_t ctx)
{
    const uint32_t *r = NULL;
    if (ctx) r = tab_find(h, ctx);
    if (!r) r = tab_find(h, 0);
    return r;
}

/* UI の値 (品物名・地名など) をゲームの表で引く。1 行の短い訳だけ。UTF-8 で返す */
int game_tr(const char *s, int n, char *out, int max)
{
    char k[256]; int m = 0, i, o = 0;
    const uint32_t *r;
    for (i = 0; i < n && m < 255; i++) if (s[i] > 0x20 && s[i] < 0x7F) k[m++] = s[i];
    if (m < 2 || !g_ntab) return 0;
    r = lookup(fnv(k, m), 0);
    if (!r) return 0;
    for (i = 0; r[i]; i++) {
        uint32_t c = r[i];
        if (c == '\n' || o > max - 5) return 0;
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
        else { out[o++] = (char)(0xE0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    return o;
}

/* ------------------------------------------------------------------ 画面の読み取り */
typedef struct { uint8_t ch, inv, kind; } Cell;  /* kind 0 なし 1 文字 2 特別な字形 */
static Cell g_cell[24][40];
static uint8_t g_free[24][40];   /* 文字も絵もない升（訳を右へ広げられる所） */
static int g_mode;   /* 0 なし 1 ハイレゾ 2 テキスト */

static __inline uint32_t rowaddr(int y) { return ((y & 7) << 10) | (((y >> 3) & 7) << 7) | ((y >> 6) * 40); }

static DWORD g_good_t; static int g_last_ok;   /* 最後に訳しきれた時刻と、今の絵が訳しきれたものか */
static int g_scroll;   /* 縦にずれた目印の升の数（送りの途中なら 0 でない） */
static const uint32_t *g_fb; static int g_fbw, g_fbh, g_bw, g_bh;   /* 送られてきた絵 (下から上へ) */
static uint32_t g_page;   /* 表示中のハイレゾのページ。0 なら不明 */

static __inline int fb_bright(int x, int ytop)
{
    uint32_t c;
    if (x < 0 || ytop < 0 || x >= g_fbw || ytop >= g_fbh) return 0;
    c = g_fb[(g_fbh - 1 - ytop) * g_fbw + x];
    return (int)((c >> 16) & 255) + (int)((c >> 8) & 255) + (int)(c & 255);
}

/* ハイレゾのページ page が絵と合う割合 (千分率)。全部 0 の所は黒、全部 1 の所は明るいはず */
static int score_hgr(uint32_t page, int *nt)
{
    int y, x, sc = 0, n = 0;
    for (y = 1; y < 192; y += 3) {
        uint32_t ra = page + rowaddr(y);
        for (x = 1; x < 39; x++) {
            uint8_t a = rd(ra + x - 1) & 0x7F, b = rd(ra + x) & 0x7F, c = rd(ra + x + 1) & 0x7F;
            int want, br, br2;
            if (!a && !b && !c) want = 0;
            else if (a == 0x7F && b == 0x7F && c == 0x7F) want = 1;
            else continue;
            br = fb_bright(g_bw + x * 14 + 7, g_bh + y * 2);
            br2 = fb_bright(g_bw + x * 14 + 7, g_bh + y * 2 + 1);
            if (br2 > br) br = br2;
            n++;
            if ((br > 150) == want) sc++;
        }
    }
    *nt = n;
    return n ? sc * 1000 / n : 0;
}

/* 表示中のページを決める。違いの出る所が少ないときは前のまま */
static void detect_page(void)
{
    int n1, n2, s1 = score_hgr(0x2000, &n1), s2 = score_hgr(0x4000, &n2);
    if (n1 < 40 && n2 < 40) { g_page = 0; return; }
    if (s1 >= 950 && s1 > s2 + 20) g_page = 0x2000;
    else if (s2 >= 950 && s2 > s1 + 20) g_page = 0x4000;
    else if (s1 < 900 && s2 < 900) g_page = 0;
}

static uint64_t read_screen(void)
{
    uint32_t page;
    int r, c, i;
    uint64_t sig = 1469598103934665603ULL;
    memset(g_cell, 0, sizeof g_cell);
    memset(g_free, 0, sizeof g_free);
    g_mode = 0;
    page = g_page;
    if (!page) return 0;
    g_mode = 1;
    g_scroll = 0;
    for (r = 0; r < 24; r++) {
        uint32_t ra[8];
        uint8_t mis[40];
        for (i = 0; i < 8; i++) ra[i] = page + rowaddr(r * 8 + i);
        for (c = 0; c < 40; c++) {
            uint8_t b[8], pix = 0, all = 0x7F;
            Cell *e = &g_cell[r][c];
            for (i = 0; i < 8; i++) { b[i] = rd(ra[i] + c); pix |= b[i] & 0x7F; all &= b[i] & 0x7F; }
            /* 目印の字が縦にずれている（なめらかな送りの途中）: 絵のない升で、8 段目でない所に目印の印がある */
            mis[c] = (uint8_t)(pix == 0 && !(b[7] & 0x80) && ((b[0] | b[1] | b[2] | b[3] | b[4] | b[5] | b[6]) & 0x80));
            if ((b[7] & 0x80) && (pix == 0 || all == 0x7F)) {
                int v = 0;
                for (i = 0; i < 7; i++) v |= ((b[i] >> 7) & 1) << i;
                if (v <= 0x5F) {
                    e->ch = (uint8_t)(0x20 + v); e->inv = pix ? 1 : 0;
                    e->kind = is_special(e->ch) ? 2 : 1;
                }
            }
            if (!e->kind && g_have_orig && pix) {
                uint64_t k = 0; const GKey *g;
                for (i = 0; i < 8; i++) k |= (uint64_t)(b[i] & 0x7F) << (i * 8);
                g = gk_find(k);
                if (g) { e->ch = g->code; e->inv = g->inv; e->kind = is_special(g->code) ? 2 : 1; }
            }
            g_free[r][c] = (uint8_t)(pix == 0 && (!e->kind || (e->ch == ' ' && !e->inv)));
            sig = (sig ^ (e->ch | (e->inv << 7) | (e->kind << 8))) * 1099511628211ULL;
        }
        for (c = 0; c < 40; c++)
            if (mis[c] && ((c > 0 && (mis[c - 1] || g_cell[r][c - 1].kind)) || (c < 39 && (mis[c + 1] || g_cell[r][c + 1].kind)))) g_scroll++;
    }
    /* 特別な字形を含む並び（題字など）は、並びごと元の字形で描く */
    for (r = 0; r < 24; r++) {
        int c0 = 0;
        while (c0 < 40) {
            int c1 = c0, sp = 0;
            if (!g_cell[r][c0].kind) { c0++; continue; }
            while (c1 < 40 && g_cell[r][c1].kind) { if (g_cell[r][c1].kind == 2) sp = 1; c1++; }
            if (sp) for (c = c0; c < c1; c++) g_cell[r][c].kind = 2;
            c0 = c1;
        }
    }
    return sig;
}

/* ------------------------------------------------------------------ 元の文をメモリから探す */
/* 検索用の写し: 文字 (0xA1..0xFE) だけを並べ、空白 (0xA0 0x8D) は飛ばし、それ以外は区切り 0 */
static char g_nv[0x20000 + 16];
static uint32_t g_nvidx[0x20000 + 16];
static int g_nvlen;
static void build_nv(void)
{
    uint32_t i; int n = 0;
    for (i = 0; i < 0x20000; i++) {
        uint8_t b = rd(i);
        if (b >= 0xA1 && b <= 0xFE) { g_nv[n] = (char)(b & 0x7F); g_nvidx[n] = i; n++; }
        else if (b == 0xA0 || b == 0x8D) continue;
        else if (n && g_nv[n - 1]) { g_nv[n] = 0; g_nvidx[n] = i; n++; }
    }
    g_nv[n] = 0; g_nvlen = n;
}

static int nv_find(const char *s, int len, int from)
{
    int i;
    for (i = from; i + len <= g_nvlen; i++)
        if (g_nv[i] == s[0] && !memcmp(g_nv + i, s, len)) return i;
    return -1;
}

/* 会話の台本 (主メモリ $9A00..) を読み、p を含む項目の本文の範囲を返す */
static int talk_entry(uint32_t p, uint32_t *bs, uint32_t *be)
{
    uint32_t i = 0x9A00, n = 0xAE00;
    while (i < n) {
        uint8_t x = rd(i);
        uint32_t body = 0, e;
        if (x != 0xA4) return 0;
        for (;;) {
            if (i >= n) return 0;
            x = rd(i);
            if (x == 0xA4) {
                char c, c2; int np;
                i++;
                c = rd(i) & 0x7F;
                if (c == '!') {
                    i++;
                    while (i < n && rd(i) != 0xBA && rd(i) != 0xAE && rd(i) != 0) i++;
                    if (rd(i) == 0) { body = i; break; }
                    if (rd(i) == 0xBA) { i++; if (rd(i) != 0xA4 && rd(i) != 0xAE) { body = i; break; } }
                    continue;
                }
                c2 = rd(i + 1) & 0x7F;
                if ((c == 'S' || c == 'P') && (c2 == '1' || c2 == '2')) { np = 2; i += 2; }
                else if (c == 'T') { np = 1; i += 1; }
                else if (c == 'H') { np = 4; i += 1; }
                else { i++; continue; }
                i += np;
                while (i < n && rd(i) < 0xA0 && rd(i) != 0x8D) i++;
                x = rd(i);
                if (x != 0xA4 && x != 0xBA && x != 0xAE) { body = i; break; }
                continue;
            }
            if (x == 0xBA) { i++; continue; }
            if (x == 0xAE) { i++; body = i; break; }
            return 0;
        }
        e = body;
        while (e < n && rd(e) != 0) e++;
        if (p >= body && p < e) { *bs = body; *be = e; return 1; }
        i = e + 1;
    }
    return 0;
}

static __inline int normc(uint8_t b)
{
    if (b >= 0xA1 && b <= 0xFE) return b & 0x7F;
    if (b >= 0x21 && b <= 0x7E) return b;
    return 0;
}

/* 範囲 [s,e) の英文を正規化。段落 (空行) の切れ目の位置を par に入れる */
static int norm_range(uint32_t s, uint32_t e, char *out, int max, int *par, int *npar)
{
    int n = 0, cr = 0, np = 0;
    uint32_t i;
    for (i = s; i < e && n < max; i++) {
        uint8_t b = rd(i);
        int c = normc(b);
        if (b == 0x8D) { cr++; continue; }
        if (c) {
            if (cr >= 2 && n > 0 && np < 63) par[np++] = n;
            cr = 0;
            out[n++] = (char)c;
        }
    }
    *npar = np;
    return n;
}

static void talk_ctx(char *ctx)
{
    /* $6CD9: 開いているファイル名（長さ付き）。会話なら DATA.TLK.Lxxx。$067D: 塊の番号 */
    int len = rd(0x6CD9), i;
    char nm[32];
    ctx[0] = 0;
    if (len < 13 || len > 20) return;
    for (i = 0; i < len; i++) nm[i] = (char)(rd(0x6CDA + i) & 0x7F);
    nm[len] = 0;
    if (strncmp(nm, "DATA.TLK.", 9)) return;
    sprintf(ctx, "%s.%02X", nm + 9, rd(0x067D));
}

/* ------------------------------------------------------------------ 描く文の組み立て */
typedef struct {
    int kind;            /* 1 訳 (ブロック) 2 訳 (1 行) */
    int r0, r1, c0, c1;  /* 範囲（セル） */
    int inv, center;
    const uint32_t *ja;  /* 訳 */
    int pa, pb;          /* 表示する段落 (-1 なら全部) */
    int nrows; uint8_t rows[24];   /* 英文のあった行 */
    char tail[33]; int ntail;      /* 英文 (空白を除く) の終わり 32 字。会話ログとの照合用 */
} Item;
static Item g_item[128]; static int g_nitem;
static uint8_t g_cover[24][40];   /* 訳で覆うセル */
static int g_miss;                /* この画面で訳の見つからなかった文の数 */
static uint32_t g_dyn[65536]; static int g_ndyn;   /* その場で組み立てた訳 */

typedef struct { int r, c0, c1, inv; } Seg;

static void log_miss(const char *what, const char *s)
{
    const char *p;
    for (p = s; *p; p++) if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) break;
    if (!*p) return;            /* 数字や記号だけの行は数えない */
    g_miss++;
#ifdef NACJP_TEST
    {
        static uint64_t seen[8192]; static int nseen;
        uint64_t h = fnv(s, strlen(s)); int i;
        for (i = 0; i < nseen; i++) if (seen[i] == h) return;
        if (nseen < 8192) seen[nseen++] = h;
        jlog("未訳%s\t%016llx\t%s", what, (unsigned long long)h, s);
    }
#else
    (void)what;
#endif
}

static uint32_t *dyn_alloc(int n)
{
    uint32_t *r;
    if (g_ndyn + n + 1 > (int)(sizeof g_dyn / 4)) return NULL;
    r = g_dyn + g_ndyn; g_ndyn += n + 1;
    return r;
}

static int seg_text(const Seg *s, char *o, int norm)
{
    int c, n = 0;
    for (c = s->c0; c < s->c1; c++) {
        int ch = g_cell[s->r][c].ch;
        if (norm && ch == ' ') continue;
        o[n++] = (char)ch;
    }
    o[n] = 0;
    return n;
}

static int has_digit(const char *b, int n) { int i; for (i = 0; i < n; i++) if (b[i] >= '0' && b[i] <= '9') return 1; return 0; }

static const char *g_cur_en; static int g_cur_enn;   /* add_item に渡す項目の英文 (空白を除く) */

/* 英文の終わり 32 字を足す */
static void add_tail(Item *it, const char *en, int n)
{
    int k;
    if (!en || n <= 0) return;
    if (n >= 32) { memcpy(it->tail, en + n - 32, 32); it->ntail = 32; return; }
    k = it->ntail + n - 32;
    if (k > 0) { memmove(it->tail, it->tail + k, it->ntail - k); it->ntail -= k; }
    memcpy(it->tail + it->ntail, en, n); it->ntail += n;
}

static void add_item(int kind, const uint32_t *ja, const Seg *sg, int ns, int pa, int pb, int alone)
{
    Item *it; int i, c, r, c1 = 0;
    /* 同じ訳を近くの別の行で引いたときは、前の項目を広げる */
    for (i = 0; i < g_nitem; i++) {
        it = &g_item[i];
        /* 長い文の段落に当てた項目は、字下げで桁がずれていても一つにまとめる */
        if (it->ja == ja && it->pa == pa && it->pb == pb && (it->c0 == sg[0].c0 || pa >= 0) &&
            sg[0].r <= it->r1 + 3 && sg[ns - 1].r + 1 >= it->r0 - 3) {
            for (c = 0; c < ns; c++) if (sg[c].c0 < it->c0) it->c0 = sg[c].c0;
            for (c = 0; c < ns; c++) if (sg[c].c1 > it->c1) it->c1 = sg[c].c1;
            if (sg[0].r < it->r0) it->r0 = sg[0].r;
            if (sg[ns - 1].r + 1 > it->r1) it->r1 = sg[ns - 1].r + 1;
            it->kind = 1; it->center = 0;
            for (r = 0; r < ns; r++) {
                int q, have = 0;
                for (q = 0; q < it->nrows; q++) if (it->rows[q] == sg[r].r) have = 1;
                if (!have && it->nrows < 24) {
                    for (q = it->nrows; q > 0 && it->rows[q - 1] > sg[r].r; q--) it->rows[q] = it->rows[q - 1];
                    it->rows[q] = (uint8_t)sg[r].r; it->nrows++;
                }
            }
            for (r = it->r0; r < it->r1; r++) for (c = it->c0; c < it->c1; c++) g_cover[r][c] = 1;
            for (r = 0; r < ns; r++) for (c = sg[r].c0; c < sg[r].c1; c++) g_cover[sg[r].r][c] = 1;
            add_tail(it, g_cur_en, g_cur_enn);
            return;
        }
    }
    if (g_nitem >= 128) return;
    it = &g_item[g_nitem++];
    memset(it, 0, sizeof *it);
    for (i = 0; i < ns; i++) if (sg[i].c1 > c1) c1 = sg[i].c1;
    it->kind = kind; it->ja = ja; it->pa = pa; it->pb = pb;
    it->r0 = sg[0].r; it->r1 = sg[ns - 1].r + 1; it->c0 = sg[0].c0; it->c1 = c1;
    it->inv = sg[0].inv && ns == 1;
    it->center = alone && ns == 1;
    for (i = 0; i < ns && i < 24; i++) it->rows[i] = (uint8_t)sg[i].r;
    it->nrows = ns < 24 ? ns : 24;
    for (r = it->r0; r < it->r1; r++) for (c = it->c0; c < it->c1; c++) g_cover[r][c] = 1;
    for (i = 0; i < ns; i++) for (c = sg[i].c0; c < sg[i].c1; c++) g_cover[sg[i].r][c] = 1;
    add_tail(it, g_cur_en, g_cur_enn);
}

/* 訳の中の印を置き換える。'#' は数 (nums)、"$K" は語 (word) */
static const uint32_t *subst(const uint32_t *ja, char nums[][16], int nn, const char *word)
{
    uint32_t *o = dyn_alloc(2048);
    int n = 0, k = 0;
    const uint32_t *p;
    if (!o) return ja;
    for (p = ja; *p && n < 2000; p++) {
        if (*p == '#' && nums && k < nn) { const char *q = nums[k++]; while (*q) o[n++] = (uint8_t)*q++; continue; }
        if (*p == '$' && p[1] == 'K' && word) { const char *q = word; while (*q && n < 2000) o[n++] = (uint8_t)*q++; p++; continue; }
        o[n++] = *p;
    }
    o[n] = 0;
    return o;
}

/* 数を '#' にした形で引く */
static const uint32_t *num_pattern(const char *b, int n)
{
    static char t[2048]; char nums[8][16];
    int tn = 0, i = 0, nn = 0;
    const uint32_t *ja;
    while (i < n && tn < 2000) {
        if (b[i] >= '0' && b[i] <= '9') {
            int k = 0;
            while (i < n && b[i] >= '0' && b[i] <= '9') { if (k < 15 && nn < 8) nums[nn][k++] = b[i]; i++; }
            if (nn < 8) { nums[nn][k] = 0; nn++; }
            t[tn++] = '#';
        } else t[tn++] = b[i++];
    }
    if (!nn) return NULL;
    ja = lookup(fnv(t, tn), 0);
    return ja ? subst(ja, nums, nn, NULL) : NULL;
}

/* 元の文の範囲を探す。順位 0 会話の台本 1 文の頭 2 段落の頭 3 文の途中（長いときだけ） */
static int find_src(const char *b, int n, int talk_only, uint32_t *pbs, uint32_t *pbe, int *rank_out)
{
    int pos = nv_find(b, n, 0), best = 99;
    while (pos >= 0) {
        uint32_t ri = g_nvidx[pos], bs = 0, be = 0, k;
        int rank;
        if (ri >= 0x9A00 && ri < 0xAE00 && talk_entry(ri, &bs, &be)) rank = 0;
        else if (talk_only) rank = 99;
        else {
            bs = ri; while (bs > 0 && ri - bs < 4096 && (rd(bs - 1) >= 0xA0 || rd(bs - 1) == 0x8D)) bs--;
            be = ri; while (be < 0x20000 && be - ri < 4096 && (rd(be) >= 0xA0 || rd(be) == 0x8D)) be++;
            k = ri; while (k > bs && rd(k - 1) == 0xA0) k--;
            if (k == bs) rank = 1;
            else if (rd(k - 1) == 0x8D) rank = 2;
            else rank = n >= 12 ? 3 : 99;
        }
        if (rank < best) { best = rank; *pbs = bs; *pbe = be; if (!rank) break; }
        pos = nv_find(b, n, pos + 1);
    }
    *rank_out = best;
    return best < 99;
}

/* 範囲の英文を正規化して引く。前に付いたごみの字は 24 字まで、後ろは 3 字まで削って試す */
static const uint32_t *lookup_src(uint32_t bs, uint32_t be, const char *ctx, char *s, int *sn, int *par, int *npar, int *trim)
{
    int i, j, n = norm_range(bs, be, s, 8191, par, npar);
    uint64_t ch = ctx_hash(ctx);
    *sn = n; *trim = 0;
    for (j = 0; j < 4 && j < n; j++)
        for (i = 0; i < 24 && i + j < n; i++) {
            const uint32_t *ja = lookup(fnv(s + i, n - i - j), ch);
            if (ja) { *trim = i; *sn = n - j; return ja; }
        }
    return NULL;
}

/* "$K" を含む英文 p と画面の b が合うか。合えば語を cap に */
static int wild_match(const char *p, int pn, const char *b, int bn, char *cap)
{
    int i, pre = -1;
    for (i = 0; i + 1 < pn; i++) if (p[i] == '$' && p[i + 1] == 'K') { pre = i; break; }
    if (pre < 0) return 0;
    {
        int post = pn - pre - 2, cl = bn - pre - post;
        if (cl < 1 || cl > 30) return 0;
        if (memcmp(p, b, pre) || memcmp(p + pre + 2, b + pre + cl, post)) return 0;
        memcpy(cap, b + pre, cl); cap[cl] = 0;
        return 1;
    }
}

/* ブロック（同じ桁から始まる続いた行、または 1 行）を訳す */
static int try_block(Seg *sg, int ns, int alone)
{
    static char b[2048], s[8192];
    int n = 0, i, rank, sn, par[64], npar, trim, kind = ns > 1 ? 1 : 2;
    uint32_t bs, be;
    const uint32_t *ja;
    char ctx[32];
    for (i = 0; i < ns && n < 1900; i++) n += seg_text(&sg[i], b + n, 1);
    if (n < 1) return 0;
    g_cur_en = b; g_cur_enn = n;
    ja = lookup(fnv(b, n), 0);
    if (!ja && has_digit(b, n)) ja = num_pattern(b, n);
    if (ja) { add_item(kind, ja, sg, ns, -1, -1, alone); return 1; }
    /* メモリから元の文を探す */
    if (n >= 3 && find_src(b, n, 0, &bs, &be, &rank)) {
        ctx[0] = 0;
        if (rank == 0) talk_ctx(ctx);
        ja = lookup_src(bs, be, ctx, s, &sn, par, &npar, &trim);
        if (ja) {
            int k, pa = 0, pb, nj = 0, np = 0, pp[64], off = -1;
            const uint32_t *q;
            for (k = 0; k < npar; k++) if (par[k] > trim && par[k] < sn) pp[np++] = par[k] - trim;
            pb = np;
            for (q = ja; *q; q++) if (q[0] == '\n' && q[1] == '\n') { nj++; q++; }
            for (k = 0; k + n <= sn - trim; k++) if (!memcmp(s + trim + k, b, n)) { off = k; break; }
            if (nj == np && off >= 0) {
                for (k = 0; k < np; k++) if (pp[k] <= off) pa = k + 1;
                for (k = np - 1; k >= 0; k--) if (pp[k] >= off + n) pb = k;
            } else { pa = -1; pb = -1; }
            add_item(rank == 0 || ns > 1 || sn - trim > n ? 1 : kind, ja, sg, ns, pa, pb, alone && sn - trim <= n);
            return 1;
        }
        s[sn] = 0;
        log_miss("(元)", s + trim);
    }
    /* "$K"（打った語）を含む会話の返事 */
    if (n >= 6) {
        int m = n < 12 ? n : 12;
        if (find_src(b, m, 1, &bs, &be, &rank) || find_src(b + n - m, m, 1, &bs, &be, &rank)) {
            char cap[40];
            sn = norm_range(bs, be, s, 8191, par, &npar);
            if (wild_match(s, sn, b, n, cap)) {
                talk_ctx(ctx);
                ja = lookup(fnv(s, sn), ctx_hash(ctx));
                if (!ja) ja = lookup(fnv(s, sn), 0);
                if (ja) { add_item(1, subst(ja, NULL, 0, cap), sg, ns, -1, -1, 0); return 1; }
            }
        }
    }
    return 0;
}

/* 1 行を語の並びに分け、表にある長い並びから順に訳す。字のある語が全部訳せたときだけ使う */
static int try_words(Seg *s, int alone)
{
    /* 字の並び・数・記号 1 字に分け、表にある長い並びから順に訳す。字のある語が全部訳せたときだけ使う */
    char raw[64], t[64];
    int n = seg_text(s, raw, 0), nt = 0, i, j, k, on = 0;
    int ts[48], te[48], sp[48];
    uint32_t tmp[1024];
    uint32_t *o;
    for (i = 0; i < n && nt < 48;) {
        int gap = 0;
        while (i < n && raw[i] == ' ') { i++; gap = 1; }
        if (i >= n) break;
        ts[nt] = i; sp[nt] = gap;
        if ((raw[i] >= 'A' && raw[i] <= 'Z') || (raw[i] >= 'a' && raw[i] <= 'z') || raw[i] == '\'') {
            while (i < n && ((raw[i] >= 'A' && raw[i] <= 'Z') || (raw[i] >= 'a' && raw[i] <= 'z') || raw[i] == '\'')) i++;
        } else if (raw[i] >= '0' && raw[i] <= '9') {
            while (i < n && raw[i] >= '0' && raw[i] <= '9') i++;
        } else i++;
        te[nt++] = i;
    }
    if (nt < 2) return 0;
    {
        int any = 0;
        for (i = 0; i < n; i++) if ((raw[i] | 32) >= 'a' && (raw[i] | 32) <= 'z') any = 1;
        if (!any) return 0;           /* 字のない行は語ごとに訳さない */
    }
    for (i = 0; i < nt;) {
        const uint32_t *ja = NULL;
        for (j = nt; j > i; j--) {
            int tn = 0, letters = 0;
            for (k = ts[i]; k < te[j - 1]; k++) if (raw[k] != ' ') { t[tn++] = raw[k]; if ((raw[k] | 32) >= 'a' && (raw[k] | 32) <= 'z') letters = 1; }
            if (!letters) continue;           /* 数や記号だけの並びは引かない */
            ja = lookup(fnv(t, tn), 0);
            if (ja) break;
        }
        if (ja) {
            const uint32_t *p = ja;
            if (sp[i] && on > 0 && on < 1000) tmp[on++] = ' ';
            while (*p && on < 1000) tmp[on++] = *p++;
            i = j;
        } else {
            for (k = ts[i]; k < te[i]; k++) if ((raw[k] >= 'A' && raw[k] <= 'Z') || (raw[k] >= 'a' && raw[k] <= 'z')) return 0;
            if (sp[i] && on > 0 && on < 1000) tmp[on++] = ' ';
            for (k = ts[i]; k < te[i] && on < 1000; k++) tmp[on++] = (uint8_t)raw[k];
            i++;
        }
    }
    o = dyn_alloc(on);
    if (!o) return 0;
    memcpy(o, tmp, on * 4); o[on] = 0;
    {
        char en[64]; int m = 0;
        for (k = 0; k < n; k++) if (raw[k] != ' ') en[m++] = raw[k];
        g_cur_en = en; g_cur_enn = m;
        add_item(2, o, s, 1, -1, -1, alone);
        g_cur_en = NULL; g_cur_enn = 0;
    }
    return 1;
}

static void try_line(Seg *s, int alone)
{
    char raw[64];
    if (try_block(s, 1, alone)) return;
    if (try_words(s, alone)) return;
    seg_text(s, raw, 0);
    log_miss("", raw);
    if (strchr(raw, '`')) {
        /* ` は本文に出ない: 送りの途中の読み違い。英語のまま描かずに消しておく */
        int c;
        for (c = s->c0; c < s->c1; c++) g_cell[s->r][c].kind = 0;
        g_miss++;
    }
}

/* 文の訳は、右に空いた升があればそこまで広げて折り返す（字が 1 升に 1 字の大きさのため） */
static void widen_items(void)
{
    int i, r, c;
    for (i = 0; i < g_nitem; i++) {
        Item *it = &g_item[i];
        if (it->kind != 1 || it->center) continue;
        for (c = it->c1; c < 40; c++) {
            for (r = it->r0; r < it->r1; r++) if (!g_free[r][c]) break;
            if (r < it->r1) break;
        }
        if (c - 1 > it->c1) it->c1 = c - 1;   /* 境目の手前 1 桁はあける */
    }
}

static void build_items(void)
{
    static Seg seg[24 * 8];
    static int used[24 * 8];
    int ns = 0, r, c, i;
    g_nitem = 0; g_miss = 0; g_ndyn = 0;
    memset(g_cover, 0, sizeof g_cover);
    /* 行ごとの文字の並び */
    for (r = 0; r < 24; r++) {
        c = 0;
        while (c < 40) {
            int s0, e, inv;
            while (c < 40 && g_cell[r][c].kind != 1) c++;
            if (c >= 40) break;
            s0 = c; inv = g_cell[r][c].inv;
            while (c < 40 && g_cell[r][c].kind == 1 && g_cell[r][c].inv == inv) c++;
            e = c;
            if (!inv) {
                while (s0 < e && g_cell[r][s0].ch == ' ') s0++;
                while (e > s0 && g_cell[r][e - 1].ch == ' ') e--;
            }
            if (e > s0 && ns < 24 * 8) { seg[ns].r = r; seg[ns].c0 = s0; seg[ns].c1 = e; seg[ns].inv = inv; ns++; }
        }
    }
    build_nv();
    memset(used, 0, sizeof used);
    /* 同じ桁から始まる続いた行をブロックにまとめる（空行は 2 行まで） */
    for (i = 0; i < ns; i++) {
        Seg blk[24]; int nb = 0, j, last;
        if (used[i]) continue;
        blk[nb++] = seg[i]; last = seg[i].r;
        for (j = i + 1; j < ns && nb < 24; j++) {
            if (used[j]) continue;
            if (seg[j].r - last > 3) break;
            if (seg[j].r > last && seg[j].c0 == seg[i].c0 && seg[j].inv == seg[i].inv) {
                blk[nb++] = seg[j]; last = seg[j].r; used[j] = 2;
            }
        }
        for (j = i + 1; j < ns; j++) if (used[j] == 2) used[j] = 0;
        if (nb > 1) {
            /* 上から行を足していき、つないだ英文がメモリにある間は伸ばす。表にそのままある長さも見る */
            static char cat[2048];
            int k, n = 0, kmax = 0, kx = 0;
            for (k = 0; k < nb && n < 1900; k++) {
                n += seg_text(&blk[k], cat + n, 1);
                if (n >= 1 && nv_find(cat, n, 0) >= 0) kmax = k + 1; else if (kmax) break;
            }
            n = 0;
            for (k = 0; k < nb && n < 1900; k++) {
                n += seg_text(&blk[k], cat + n, 1);
                if (k > 0 && (lookup(fnv(cat, n), 0) || (has_digit(cat, n) && num_pattern(cat, n)))) kx = k + 1;
            }
            if (kx > kmax) kmax = kx;
            if (kmax > 1 && try_block(blk, kmax, 0)) {
                for (k = 0; k < kmax; k++) for (j = i; j < ns; j++) if (seg[j].r == blk[k].r && seg[j].c0 == blk[k].c0) used[j] = 1;
                continue;
            }
        }
        {
            /* 上下 3 行以内に同じ桁から始まる行がなければ、1 行だけの見出しとして真ん中に寄せる */
            /* 真ん中に寄せる: 近くに同じ桁から始まる行がない（1 行だけの見出し）か、
               始まりの桁は違うが真ん中のそろう行がある（中寄せのメニュー） */
            int alone = 1, centered = 0;
            for (j = 0; j < ns; j++) {
                if (j == i || seg[j].r == seg[i].r || abs(seg[j].r - seg[i].r) > 3) continue;
                if (seg[j].c0 == seg[i].c0) alone = 0;
                else if (abs((seg[j].c0 + seg[j].c1) - (seg[i].c0 + seg[i].c1)) <= 1) centered = 1;
            }
            alone |= centered;
            try_line(&seg[i], alone);
        }
        used[i] = 1;
    }
    widen_items();
}

/* ------------------------------------------------------------------ 字を描く */
static uint32_t *g_ov; static int g_ovw, g_ovh;
static double g_k; static int g_ox, g_oy, g_s;

static const unsigned short *glyph_full(uint32_t u)
{
    int lo = 0, hi = FONT_N - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (font_code[m] == u) return font_bits[m];
        if (font_code[m] < u) lo = m + 1; else hi = m - 1;
    }
    return NULL;
}

static __inline int aw(int c) { int w = half_w[c - 0x20]; return w < 5 ? 5 : w; }
static int char_w(uint32_t u)
{
    if (u < 0x7F) return u < 0x20 ? 0 : aw((int)u);
    if (u >= 0xFF61 && u <= 0xFF9F) return 6;
    return 12;
}

static void fill(int x0, int y0, int x1, int y1, uint32_t col)
{
    int x, y;
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 > g_ovw) x1 = g_ovw; if (y1 > g_ovh) y1 = g_ovh;
    for (y = y0; y < y1; y++) for (x = x0; x < x1; x++) g_ov[y * g_ovw + x] = col;
}

static void put_bits(int x, int y, const unsigned short *rows, int w, uint32_t col)
{
    int r, i, a, b, s = g_s;
    for (r = 0; r < 12; r++) {
        unsigned short v = rows[r];
        if (!v) continue;
        for (i = 0; i < w; i++) if (v & (0x8000 >> i)) {
            for (a = 0; a < s; a++) for (b = 0; b < s; b++) {
                int px = x + i * s + b, py = y + r * s + a;
                if (px >= 0 && py >= 0 && px < g_ovw && py < g_ovh) g_ov[py * g_ovw + px] = col;
            }
        }
    }
}

static int draw_char(int x, int y, uint32_t u, uint32_t col)
{
    if (u < 0x7F) {
        if (u >= 0x20) { int w = half_w[u - 0x20], a = aw((int)u); put_bits(x + (a - w) / 2 * g_s, y, half_bits[u - 0x20], w, col); return a * g_s; }
        return 0;
    }
    {
        const unsigned short *g = glyph_full(u);
        if (!g) g = glyph_full(0x25A1);  /* □ */
        if (g) put_bits(x, y, g, 12, col);
        return 12 * g_s;
    }
}

static int no_start(uint32_t u)
{
    static const uint32_t k[] = {0x3001,0x3002,0xFF0C,0xFF0E,0x30FB,0xFF1A,0xFF1B,0xFF1F,0xFF01,0x30FC,0xFF09,0x300D,0x300F,
        0x3011,0x3015,0xFF5D,0x3009,0x300B,0x3041,0x3043,0x3045,0x3047,0x3049,0x3063,0x3083,0x3085,0x3087,0x30A1,0x30A3,
        0x30A5,0x30A7,0x30A9,0x30C3,0x30E3,0x30E5,0x30E7,0x2026,0x301C,0x2019,0x201D,')',']','!','?',',','.',':',';',0};
    int i;
    for (i = 0; k[i]; i++) if (k[i] == u) return 1;
    return 0;
}
static int no_end(uint32_t u)
{
    return u == 0x300C || u == 0x300E || u == 0xFF08 || u == '(' || u == 0x3010 || u == 0x201C || u == 0x2018;
}
static int is_word(uint32_t u) { return (u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || u == '\'' || u == '-'; }

/* 文を幅 w (ドット) で折り返して描く。行の位置を返す数 = 行数。draw=0 なら数えるだけ */
static int layout(const uint32_t *t, int x, int y, int w, int lh, uint32_t col, int draw, int *maxw)
{
    int lines = 0, cx = 0;
    const uint32_t *p = t;
    *maxw = 0;
    while (*p) {
        int ww = 0, n = 0;
        if (*p == '\n') { if (cx > *maxw) *maxw = cx; lines++; cx = 0; p++; continue; }
        /* 次のまとまり: 英単語、または 1 字（＋行頭禁則の字）。「字(KEYW)」はひとまとまり */
        if (is_word(*p)) { while (is_word(p[n])) n++; }
        else {
            n = 1;
            while (p[n - 1] && no_end(p[n - 1]) && p[n]) n++;
        }
        if (p[n] == '(') { int m = n + 1; while (p[m] && p[m] != ')' && m - n < 12 && p[m] < 0x80) m++; if (p[m] == ')') n = m + 1; }
        while (p[n] && no_start(p[n])) n++;
        { int i; for (i = 0; i < n; i++) ww += char_w(p[i]) * g_s; }
        if (cx > 0 && cx + ww > w) {
            if (cx > *maxw) *maxw = cx;
            lines++; cx = 0;
            if (*p == ' ') { p++; continue; }
        }
        if (draw) { int i; for (i = 0; i < n; i++) cx += draw_char(x + cx, y + lines * lh, p[i], col); }
        else { cx += ww; }
        p += n;
    }
    if (cx > *maxw) *maxw = cx;
    return cx > 0 ? lines + 1 : lines;
}

/* 段落 pa..pb (含む) だけを取り出す */
static const uint32_t *pick_par(const uint32_t *ja, int pa, int pb, uint32_t *buf, int max)
{
    int k = 0, n = 0;
    const uint32_t *p = ja;
    if (pa < 0) return ja;
    while (*p && n < max - 1) {
        if (p[0] == '\n' && p[1] == '\n') {
            if (k >= pa && k < pb) { buf[n++] = '\n'; if (n < max - 1) buf[n++] = '\n'; }
            k++; p += 2; continue;
        }
        if (k >= pa && k <= pb) buf[n++] = *p;
        p++;
    }
    buf[n] = 0;
    return buf;
}

#define CX(c) (g_ox + (int)((c) * 7 * g_k + 0.5))
#define CY(r) (g_oy + (int)((r) * 8 * g_k + 0.5))
#define WHITE 0xFFFFFFFFu
#define BLACK 0xFF000000u

static void render(void)
{
    int i, r, c;
    memset(g_ov, 0, (size_t)g_ovw * g_ovh * 4);
    /* 訳で覆うところを黒く */
    for (i = 0; i < g_nitem; i++) {
        Item *it = &g_item[i];
        fill(CX(it->c0), CY(it->r0), CX(it->c1), CY(it->r1), it->inv ? WHITE : BLACK);
    }
    /* 訳 */
    for (i = 0; i < g_nitem; i++) {
        Item *it = &g_item[i];
        static uint32_t buf[8192];
        const uint32_t *t = pick_par(it->ja, it->pa, it->pb, buf, 8192);
        int x0 = CX(it->c0), y0 = CY(it->r0), w = CX(it->c1) - x0, h = CY(it->r1) - y0;
        int lh = 13 * g_s, mw, n, rowh = CY(1) - CY(0);
        uint32_t col = it->inv ? BLACK : WHITE;
        if (it->kind == 2) {
            n = layout(t, 0, 0, 100000, lh, col, 0, &mw);
            if (n <= 1) {
                int x = x0, need = mw;
                if (it->center && need < w) x = x0 + (w - need) / 2;
                if (need > w) fill(x0 + w, y0, x0 + need + g_s, y0 + h, it->inv ? WHITE : BLACK);
                layout(t, x, y0 + (rowh - 12 * g_s) / 2, 100000, lh, col, 1, &mw);
                continue;
            }
        }
        {
            int L = 1, fits = 1, q;
            const uint32_t *p;
            for (p = t; *p; p++) if (*p == '\n') L++;
            if (L > 1 && L == it->nrows) {
                uint32_t line[256];
                const uint32_t *st = t;
                for (q = 0; q < L && fits; q++) {
                    int ln = 0;
                    while (*st && *st != '\n' && ln < 255) line[ln++] = *st++;
                    line[ln] = 0; if (*st) st++;
                    if (layout(line, 0, 0, 100000, lh, col, 0, &mw) > 1 || mw > w + CX(1) - CX(0)) fits = 0;
                }
                if (fits) {
                    st = t;
                    for (q = 0; q < L; q++) {
                        int ln = 0, ry = CY(it->rows[q]);
                        while (*st && *st != '\n' && ln < 255) line[ln++] = *st++;
                        line[ln] = 0; if (*st) st++;
                        layout(line, x0, ry + (rowh - 12 * g_s) / 2, 100000, lh, col, 1, &mw);
                    }
                    continue;
                }
            }
        }
        n = layout(t, 0, 0, w, lh, col, 0, &mw);
        if (n > 1 && n * rowh <= h) {
            /* 英語の行数に収まるときは、元と同じ行の間隔で 1 行ずつ */
            layout(t, x0, y0 + (rowh - 12 * g_s) / 2, w, rowh, col, 1, &mw);
            continue;
        }
        if (n * lh > h) fill(x0, y0 + h, x0 + w, y0 + n * lh + g_s, it->inv ? WHITE : BLACK);
        layout(t, x0, y0 + (n == 1 ? (rowh - 12 * g_s) / 2 : g_s), w, lh, col, 1, &mw);
    }
    /* 訳のない文字: 語ごとに元の桁から 12 ドットの英字で。特別な字形は元の字形を拡大 */
    for (r = 0; r < 24; r++) {
        c = 0;
        while (c < 40) {
            Cell *e = &g_cell[r][c];
            int x0 = CX(c), y0 = CY(r), x1 = CX(c + 1), y1 = CY(r + 1);
            if (!e->kind || g_cover[r][c]) { c++; continue; }
            if (e->kind == 2) {
                int y, x;
                if (g_have_orig) {
                    fill(x0, y0, x1, y1, BLACK);
                    for (y = 0; y < 8; y++) {
                        uint8_t v = g_orig[(e->ch - 0x20) * 8 + y];
                        if (e->inv) v ^= 0x7F;
                        for (x = 0; x < 7; x++) if (v & (1 << x))
                            fill(g_ox + (int)((c * 7 + x) * g_k + 0.5), g_oy + (int)((r * 8 + y) * g_k + 0.5),
                                 g_ox + (int)((c * 7 + x + 1) * g_k + 0.5), g_oy + (int)((r * 8 + y + 1) * g_k + 0.5), WHITE);
                    }
                }
                c++;
                continue;
            }
            {
                int inv = e->inv, c0 = c, cx = 0;
                uint32_t col = inv ? BLACK : WHITE;
                while (c < 40 && g_cell[r][c].kind == 1 && !g_cover[r][c] && g_cell[r][c].inv == inv) c++;
                fill(x0, y0, CX(c), y1, inv ? WHITE : BLACK);
                {
                    int nsp = 0;
                    for (i = c0; i < c; i++) {
                        int ch = g_cell[r][i].ch;
                        if (ch == ' ') { nsp++; continue; }
                        if (!cx || nsp >= 2) { int nx = CX(i) + (CX(i + 1) - CX(i) - half_w[ch - 0x20] * g_s) / 2; if (nx > cx) cx = nx; }
                        else if (nsp) cx += half_w[0] * g_s + g_s;
                        nsp = 0;
                        cx += draw_char(cx, y0 + (y1 - y0 - 12 * g_s) / 2, (uint32_t)ch, col);
                    }
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ 会話ログへ */
/* 英語がログに届いた項目の段落のうち、前の画面になかったものを日本語で書き込む */
static uint64_t g_lp[64], g_lc[64]; static int g_nlp, g_nlc;

static void log_screen(void)
{
    static uint32_t buf[8192];
    int i, k;
    if (!log_active()) return;
    g_nlc = 0;
    for (i = 0; i < g_nitem; i++) {
        Item *it = &g_item[i];
        const uint32_t *t, *p, *q;
        int seen = -1;
        if (it->ntail < 3) continue;
        t = pick_par(it->ja, it->pa, it->pb, buf, 8192);
        for (p = t; *p; p = q) {
            uint64_t h; int n, old = 0;
            for (q = p; *q && !(q[0] == '\n' && q[1] == '\n'); q++) ;
            n = (int)(q - p);
            if (*q) q += 2;
            if (!n) continue;
            h = fnv(p, (size_t)n * 4);
            for (k = 0; k < g_nlp; k++) if (g_lp[k] == h) old = 1;
            if (seen < 0) seen = log_en_recent(it->tail, it->ntail);
            if (!seen) continue;
            if (!old) log_write(p, n);
            if (g_nlc < 64) g_lc[g_nlc++] = h;
        }
    }
    memcpy(g_lp, g_lc, sizeof g_lc); g_nlp = g_nlc;
    log_mark();
}

/* ------------------------------------------------------------------ 絵の写しに重ねる */
static uint32_t *g_copy;
static uint64_t g_lastsig;
static int g_lastW, g_lastH, g_have_ov;

/* 送られてきた絵を写し、訳の層 (上から下へ) の描いた所だけ上書きする */
static const void *compose(const void *px)
{
    int x, y, W = g_fbw, H = g_fbh;
    if (!g_have_ov) return px;
    memcpy(g_copy, px, (size_t)W * H * 4);
    for (y = 0; y < H; y++) {
        const uint32_t *o = g_ov + (size_t)y * W;
        uint32_t *d = g_copy + (size_t)(H - 1 - y) * W;
        for (x = 0; x < W; x++) if (o[x]) d[x] = o[x];
    }
    return g_copy;
}

static const void *frame(const void *px, int W, int H)
{
    uint64_t sig;
    g_fb = (const uint32_t *)px; g_fbw = W; g_fbh = H;
    g_bw = (W - 560) / 2; g_bh = (H - 384) / 2;
    if (W != g_lastW || H != g_lastH || !g_ov) {
        free(g_ov); free(g_copy);
        g_ov = (uint32_t *)calloc((size_t)W * H, 4);
        g_copy = (uint32_t *)malloc((size_t)W * H * 4);
        g_lastW = W; g_lastH = H; g_lastsig = 0; g_have_ov = 0;
        if (!g_ov || !g_copy) { free(g_ov); free(g_copy); g_ov = g_copy = NULL; g_lastW = 0; return px; }
        g_ovw = W; g_ovh = H;
        g_k = 2.0; g_ox = g_bw; g_oy = g_bh; g_s = 1;   /* Apple の 1 ドット = 絵の 2 ドット */
    }
#ifdef NACJP_TEST
    {   /* 表が書き換わったら読み直す */
        static DWORD last;
        DWORD now = GetTickCount();
        if (now - last > 1000) {
            char path[MAX_PATH]; WIN32_FILE_ATTRIBUTE_DATA fa;
            last = now;
            sprintf(path, "%snacjp.tsv", g_dir);
            if (GetFileAttributesExA(path, GetFileExInfoStandard, &fa) && CompareFileTime(&fa.ftLastWriteTime, &g_tab_time)) {
                load_table(); g_lastsig = 0;
            }
        }
    }
#endif
    __try { detect_page(); sig = read_screen(); } __except (EXCEPTION_EXECUTE_HANDLER) { return px; }
    if (!g_mode) { g_have_ov = 0; g_lastsig = 0; return px; }
    if (sig == g_lastsig && g_last_ok) g_good_t = GetTickCount();   /* 訳しきれた画面が続いている間は時刻を進める */
    if (sig != g_lastsig) {
        DWORD now = GetTickCount();
        /* 送りの途中は前の絵のまま待つ（止まらないときは 3 秒で描き直す） */
        static DWORD scroll_t;
        if (g_scroll >= 2) {
            if (!scroll_t) scroll_t = now;
            if (now - scroll_t < 3000) return compose(px);
        } else scroll_t = 0;
        __try { build_items(); } __except (EXCEPTION_EXECUTE_HANDLER) { g_nitem = 0; g_miss = 1; }
        /* 読めない文があるとき（なめらかな送りの途中など）は、少しの間だけ前の絵を残す */
        if (!g_miss || now - g_good_t > 400) {
#ifdef NACJP_TEST
            {
                int q;
                for (q = 0; q < g_nitem; q++) {
                    char u8[600]; int o = 0; const uint32_t *p;
                    Item *it = &g_item[q];
                    for (p = it->ja; *p && o < 580; p++) {
                        uint32_t c = *p;
                        if (c < 0x80) u8[o++] = (char)(c == '\n' ? '|' : c);
                        else if (c < 0x800) { u8[o++] = (char)(0xC0 | (c >> 6)); u8[o++] = (char)(0x80 | (c & 63)); }
                        else { u8[o++] = (char)(0xE0 | (c >> 12)); u8[o++] = (char)(0x80 | ((c >> 6) & 63)); u8[o++] = (char)(0x80 | (c & 63)); }
                    }
                    u8[o] = 0;
                    jlog("項目 k%d r%d-%d c%d-%d i%d c%d p%d-%d %s", it->kind, it->r0, it->r1, it->c0, it->c1, it->inv, it->center, it->pa, it->pb, u8);
                }
            }
#endif
            render();
            log_screen();
            g_have_ov = 1;
            g_lastsig = sig;
            g_last_ok = !g_miss;
            if (!g_miss) g_good_t = now;
        }
    }
    return compose(px);
}

/* ------------------------------------------------------------------ 絵を送る関数の横取り */
typedef void (APIENTRY *PFN_TexSub)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
typedef void (APIENTRY *PFN_TexImg)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
static PFN_TexSub real_TexSub;
static PFN_TexImg real_TexImg;

static const void *process(const void *px, int W, int H)
{
    if (!g_ready) {
        static DWORD t;
        DWORD now = GetTickCount();
        int ok = 0;
        if (t && now - t < 500) return px;
        t = now;
        __try { ok = find_mem(); } __except (EXCEPTION_EXECUTE_HANDLER) { ok = 0; }
        if (!ok) return px;
        make_mark();
        InterlockedExchange(&g_ready, 1);
    }
    __try { watch_font(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return frame(px, W, H);
}

/* ゲームの絵: BGRA で、Apple の画面 (560x384) に縁の付いた大きさ */
static __inline int is_game(GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, const void *px)
{
    return px && level == 0 && x == 0 && y == 0 && fmt == 0x80E1 /* GL_BGRA_EXT */ && type == GL_UNSIGNED_BYTE &&
           w >= 560 && h >= 384 && w <= 1200 && h <= 900;
}

static void APIENTRY my_TexSub(GLenum t, GLint lv, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum ty, const void *px)
{
    if (is_game(lv, x, y, w, h, f, ty, px)) px = process(px, w, h);
    real_TexSub(t, lv, x, y, w, h, f, ty, px);
}

static void APIENTRY my_TexImg(GLenum t, GLint lv, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum ty, const void *px)
{
    if (is_game(lv, 0, 0, w, h, f, ty, px)) px = process(px, w, h);
    real_TexImg(t, lv, ifmt, w, h, b, f, ty, px);
}

/* ------------------------------------------------------------------ 取り込み表の書き換え */
int hook_iat(HMODULE m, const char *dll, const char *fn, void *nf, void **old)
{
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)m;
    IMAGE_NT_HEADERS *nh = (IMAGE_NT_HEADERS *)((uint8_t *)m + dh->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *id;
    if (!dd->VirtualAddress) return 0;
    for (id = (IMAGE_IMPORT_DESCRIPTOR *)((uint8_t *)m + dd->VirtualAddress); id->Name; id++) {
        IMAGE_THUNK_DATA *on, *ft;
        if (_stricmp((char *)m + id->Name, dll)) continue;
        on = (IMAGE_THUNK_DATA *)((uint8_t *)m + (id->OriginalFirstThunk ? id->OriginalFirstThunk : id->FirstThunk));
        ft = (IMAGE_THUNK_DATA *)((uint8_t *)m + id->FirstThunk);
        for (; on->u1.AddressOfData; on++, ft++) {
            IMAGE_IMPORT_BY_NAME *ib;
            DWORD op;
            if (IMAGE_SNAP_BY_ORDINAL(on->u1.Ordinal)) continue;
            ib = (IMAGE_IMPORT_BY_NAME *)((uint8_t *)m + on->u1.AddressOfData);
            if (strcmp((char *)ib->Name, fn)) continue;
            VirtualProtect(&ft->u1.Function, 8, PAGE_READWRITE, &op);
            *old = (void *)ft->u1.Function;
            ft->u1.Function = (ULONG_PTR)nf;
            VirtualProtect(&ft->u1.Function, 8, op, &op);
            return 1;
        }
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    (void)r;
    if (why == DLL_PROCESS_ATTACH) {
        char *p;
        HMODULE m = GetModuleHandleA(NULL);
        DisableThreadLibraryCalls(h);
        proxy_init();
        GetModuleFileNameA(NULL, g_dir, MAX_PATH);
        p = strrchr(g_dir, '\\'); if (p) p[1] = 0;
        strcat(g_dir, "NacJP\\");
#ifdef NACJP_TEST
        InitializeCriticalSection(&g_logcs);
#endif
        load_table();
        if (hook_iat(m, "OPENGL32.dll", "glTexSubImage2D", (void *)my_TexSub, (void **)&real_TexSub) &&
            hook_iat(m, "OPENGL32.dll", "glTexImage2D", (void *)my_TexImg, (void **)&real_TexImg)) {
            jlog("開始");
        } else {
            jlog("glTexSubImage2D が見つからない");
        }
        ui_init(m);
    }
    return TRUE;
}
