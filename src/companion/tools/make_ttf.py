# 東雲 16 ドット (JIS X 0208、パブリックドメイン) のドットを四角の輪郭にした TTF を作る
# 1 ドット = 64 単位、高さ 16 ドット (上 14・下 2)。16 ピクセルで描くと 1 ドット = 1 ピクセルになる
# 使い方: python make_ttf.py <shnmk16.bdf> <出力.ttf>
import re, sys
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

U = 64
bdf_path, out = sys.argv[1], sys.argv[2]
bdf = open(bdf_path, encoding='latin-1').read()

def jis_to_uni(code):
    hi, lo = code >> 8, code & 0xFF
    try:
        return bytes([hi | 0x80, lo | 0x80]).decode('euc_jp')
    except Exception:
        return None

glyphs = {}
for m in re.finditer(r'ENCODING (\d+)\n.*?BBX (\d+) (\d+) (-?\d+) (-?\d+)\nBITMAP\n(.*?)ENDCHAR', bdf, re.S):
    code = int(m.group(1))
    ch = jis_to_uni(code)
    if not ch or len(ch) != 1: continue
    w, h, ox, oy = map(int, m.group(2, 3, 4, 5))
    rows = [int(r, 16) for r in m.group(6).split()]
    bits = []
    for r in rows:
        nb = (len('%x' % r) + 1) // 2 * 8 if r else 16
        bits.append(r)
    glyphs[ord(ch)] = (w, h, ox, oy, rows)

def draw(rows, w, h, oy):
    pen = TTGlyphPen(None)
    nbytes = (w + 7) // 8
    # 行ごとのランを、同じ位置のランが下に続く間はまとめて一つの四角にする
    runs_prev = {}
    rects = []
    for y, r in enumerate(rows):
        bits = [(r >> (nbytes * 8 - 1 - x)) & 1 for x in range(w)]
        runs = []
        x = 0
        while x < w:
            if bits[x]:
                s = x
                while x < w and bits[x]: x += 1
                runs.append((s, x))
            else:
                x += 1
        cur = {}
        for run in runs:
            if run in runs_prev:
                rect = runs_prev[run]; rect[3] = y + 1
            else:
                rect = [run[0], y, run[1], y + 1]; rects.append(rect)
            cur[run] = rect
        runs_prev = cur
    top = h + oy   # ベースラインから上端までのドット数
    for x0, y0, x1, y1 in rects:
        X0, X1 = x0 * U, x1 * U
        Y0, Y1 = (top - y1) * U, (top - y0) * U   # 下端・上端
        pen.moveTo((X0, Y0)); pen.lineTo((X0, Y1)); pen.lineTo((X1, Y1)); pen.lineTo((X1, Y0)); pen.closePath()
    return pen.glyph()

order = ['.notdef']
cmap = {}
tt = {'.notdef': TTGlyphPen(None).glyph()}
adv = {'.notdef': (16 * U, 0)}
for cp in sorted(glyphs):
    w, h, ox, oy, rows = glyphs[cp]
    name = 'u%04X' % cp
    order.append(name)
    cmap[cp] = name
    tt[name] = draw(rows, w, h, oy)
    adv[name] = (16 * U, 0)

fb = FontBuilder(16 * U, isTTF=True)
fb.setupGlyphOrder(order)
fb.setupCharacterMap(cmap)
fb.setupGlyf(tt)
fb.setupHorizontalMetrics(adv)
fb.setupHorizontalHeader(ascent=14 * U, descent=-2 * U)
fb.setupNameTable({'familyName': 'Shinonome16', 'styleName': 'Regular',
                   'copyright': 'Shinonome 16 dot font (Public Domain)'})
fb.setupOS2(sTypoAscender=14 * U, sTypoDescender=-2 * U, sTypoLineGap=0, usWinAscent=14 * U, usWinDescent=2 * U)
fb.setupPost()
fb.save(out)
print('文字', len(cmap), '→', out)
