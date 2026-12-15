# 東雲12（JIS X 0208、パブリックドメイン）から DLL に埋め込む字の表を作る: src/font12.inc
#  - 全角: Unicode 順に並べた (コード, 12 行 x 16 ビット)
#  - 英数（半角）: 全角英数の字形を左右の空きを詰めて切り出した、幅つきのプロポーショナル字
import os, re
here = os.path.dirname(os.path.abspath(__file__))
root = os.path.join(here, '..')
bdf = open(os.path.join(root, 'font', 'shnmk12.bdf'), encoding='latin-1').read()
glyphs = {}
for m in re.finditer(r'ENCODING (\d+)\n.*?BITMAP\n(.*?)ENDCHAR', bdf, re.S):
    jis = int(m.group(1))
    rows = [int(x, 16) for x in m.group(2).split()]
    if len(rows) != 12: continue
    try:
        ch = bytes([(jis >> 8) | 0x80, (jis & 0xff) | 0x80]).decode('euc_jp')
    except Exception:
        continue
    glyphs[ord(ch)] = rows
# よく使うが JIS の対応が Unicode で揺れる字を足す
alias = {0xFF5E: 0x301C, 0x2212: 0xFF0D, 0x2015: 0x2014, 0xFFE0: 0x00A2, 0xFFE1: 0x00A3, 0xFFE2: 0x00AC}
for a, b in alias.items():
    if a not in glyphs and b in glyphs: glyphs[a] = glyphs[b]
    if b not in glyphs and a in glyphs: glyphs[b] = glyphs[a]
codes = sorted(glyphs)
# 半角英数: U+0021..U+007E を全角形 U+FF01..U+FF5E の字から切り出す
half = {}
for c in range(0x21, 0x7F):
    f = 0xFF01 + c - 0x21
    src = glyphs.get(f)
    if c == 0x5C: src = glyphs.get(0xFF3C) or glyphs.get(0x005C)
    if src is None: src = glyphs.get({0x22: 0x201D, 0x27: 0x2019}.get(c, -1))
    if src is None:
        continue
    ink = 0
    for r in src: ink |= r
    if ink == 0: continue
    cols = [x for x in range(16) if ink & (0x8000 >> x)]
    l, r = cols[0], cols[-1]
    w = r - l + 1
    rows = [((row << l) & 0xFFFF) for row in src]
    half[c] = (w + 1, rows)  # 1 ドットあける
out = ['/* 自動生成: tools/make_font.py （東雲12 ゴシック、パブリックドメイン） */',
       '#define FONT_N %d' % len(codes),
       'static const unsigned short font_code[FONT_N] = {']
for i in range(0, len(codes), 16):
    out.append('  ' + ','.join('0x%04X' % c for c in codes[i:i+16]) + ',')
out.append('};')
out.append('static const unsigned short font_bits[FONT_N][12] = {')
for c in codes:
    out.append('  {' + ','.join('0x%04X' % r for r in glyphs[c]) + '},')
out.append('};')
out.append('/* 半角（0x20..0x7E）: 幅と 12 行。幅 0 は無い字 */')
out.append('static const unsigned char half_w[95] = {' + ','.join(str(4 if c == 0x20 else half.get(c, (0,))[0]) for c in range(0x20, 0x7F)) + '};')
out.append('static const unsigned short half_bits[95][12] = {')
for c in range(0x20, 0x7F):
    rows = half.get(c, (0, [0]*12))[1]
    out.append('  {' + ','.join('0x%04X' % r for r in rows) + '},')
out.append('};')
open(os.path.join(root, 'src', 'font12.inc'), 'w', encoding='utf-8', newline='\r\n').write('\n'.join(out) + '\n')
print(len(codes), 'glyphs, half', len(half), 'missing', [chr(c) for c in range(0x21, 0x7F) if c not in half])
