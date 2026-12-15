# 会話の英文を text/en_tlk.tsv に出す（id, 頭, 本文）。id = ファイル.塊.番号
import sys, glob, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import parse_tlk as P
ver = sys.argv[1] if len(sys.argv) > 1 else 'v137'
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
out = open(os.path.join(root, 'text', 'en_tlk_%s.tsv' % ver), 'w', encoding='utf-8', newline='\n')
n = 0
for f in sorted(glob.glob(os.path.join(root, 'work', 'tlk_' + ver, 'DATA.TLK.*.bin'))):
    raw = open(f, 'rb').read(); name = os.path.basename(f)[9:-4]
    for k, (o, h, b) in enumerate(P.parse(raw)):
        if not h: continue
        out.write('%s.%02d\t%s\t%s\n' % (name, k, P.htext(h), P.btext(b))); n += 1
print(n)
