# UI の訳をまとめる: text/ui_src*.tsv（id 出所 英文）＋ text/out/ui_*.tsv（id 訳）→ text/ja_ui.tsv（英文 訳）
import glob, os
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
src = {}
for p in ('ui_src.tsv', 'ui_src2.tsv', 'ui_src3.tsv'):
    for l in open(os.path.join(root, 'text', p), encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 3: src[f[0]] = f[2]
ja = {}
for p in sorted(glob.glob(os.path.join(root, 'text', 'out', 'ui_*.tsv'))):
    for l in open(p, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 2: ja[f[0]] = f[1]
miss = [k for k in src if k not in ja]
with open(os.path.join(root, 'text', 'ja_ui.tsv'), 'w', encoding='utf-8', newline='\n') as o:
    o.write('# 英文\t訳（merge_ui.py で ui_src*.tsv と out/ui_*.tsv から作る。手直しは ja_extra.tsv へ）\n')
    for k, e in src.items():
        if k in ja: o.write('%s\t%s\n' % (e, ja[k]))
print('UI', len(ja), '/', len(src), '未訳', len(miss))
