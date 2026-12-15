# 用語集の語が訳文で使われているか調べる（英文に語があり、訳文に決めた訳がない行を数える）
import re, glob, os, sys, collections
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
terms = []
for l in open(os.path.join(root, 'text', '用語集.md'), encoding='utf-8'):
    if not l.startswith('|') or '---' in l: continue
    f = [x.strip() for x in l.strip().strip('|').split('|')]
    if len(f) < 2 or not re.search('[A-Za-z]', f[0]) or f[0] in ('英語', 'English', '原文'): continue
    en = re.sub(r'[（(].*?[)）]', '', f[0]).strip()
    ja = re.split(r'[／/（(、,]', f[1])[0].strip()
    if not en or not ja or re.search('[A-Za-z]', ja): continue
    if len(en) < 4: continue
    terms.append((en, ja))
en = {}
for l in open(os.path.join(root, 'text', 'en_tlk_v137.tsv'), encoding='utf-8'):
    f = l.rstrip('\n').split('\t')
    if len(f) >= 3: en[f[0]] = f[2]
ja = {}
for p in sorted(glob.glob(os.path.join(root, 'text', 'out', 'tlk_*.tsv'))):
    for l in open(p, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 2: ja[f[0]] = f[1]
p = os.path.join(root, 'text', 'fixes_tlk.tsv')
if os.path.exists(p):
    for l in open(p, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 2: ja[f[0]] = f[1]
bad = collections.defaultdict(list)
for en_t, ja_t in terms:
    rx = re.compile(r'\b' + re.escape(en_t) + r'\b')
    for k, e in en.items():
        if k in ja and rx.search(e) and ja_t not in ja[k]:
            bad[(en_t, ja_t)].append(k)
tot = 0
for (e, j), ks in sorted(bad.items(), key=lambda x: -len(x[1])):
    n = sum(1 for k in en if re.search(r'\b' + re.escape(e) + r'\b', en[k]))
    tot += len(ks)
    print('%-28s %-16s %3d/%3d %s' % (e, j, len(ks), n, ' '.join(ks[:4])))
print('合計', tot, '語', len(terms))
