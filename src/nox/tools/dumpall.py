# DATA.TLK.* と DATA.LOOK* を全部展開して work/tlk/ に .bin と .txt を出す
import sys, os, glob
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nxlz
ver = sys.argv[1] if len(sys.argv) > 1 else 'v137'
src = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'orig', ver, 'NA')
out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'work', 'tlk_' + ver)
os.makedirs(out, exist_ok=True)
def text(b):
    s = []
    for x in b:
        c = x & 0x7f
        if x == 0x8d: s.append('\n')
        elif x >= 0xa0 and c < 0x7f: s.append(chr(c))
        else: s.append('[%02X]' % x)
    return ''.join(s)
for f in sorted(glob.glob(os.path.join(src, 'DATA.TLK.*')) + glob.glob(os.path.join(src, 'DATA.LOOK*'))):
    d = open(f, 'rb').read()
    base = os.path.basename(f)
    lines = []
    if '.LOOK' in base:
        raw, a, e = nxlz.decompress_tail(d)
        open(os.path.join(out, base + '.bin'), 'wb').write(raw)
        open(os.path.join(out, base + '.txt'), 'w', encoding='utf-8').write(text(raw))
        print(base, len(raw)); continue
    for cid, ofs, data in nxlz.chunks(d):
        try:
            raw, s, e = nxlz.decompress(data)
        except Exception as ex:
            lines.append('### %02X 失敗 %s' % (cid, ex)); continue
        open(os.path.join(out, '%s.%02X.bin' % (base, cid)), 'wb').write(raw)
        lines.append('### %s %02X (%d)' % (base, cid, len(raw)))
        lines.append(text(raw))
    open(os.path.join(out, base + '.txt'), 'w', encoding='utf-8').write('\n'.join(lines))
    print(base, len(nxlz.chunks(d)))
