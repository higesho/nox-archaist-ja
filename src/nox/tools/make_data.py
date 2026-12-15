# 訳の表 NoxJP/noxjp.tsv を作る（英文は入れず、照合キーのハッシュだけ）
#   会話: text/en_tlk_v137.tsv（id 頭 英文）＋ text/out/tlk_*.tsv（id 訳）→ キー＋文脈（Lxxx.YY）
#   UI  : text/ja_ui.tsv（英文 訳）→ キーのみ
# 使い方: python make_data.py [出力先フォルダ]
import os, sys, glob, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jphash import key, norm
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
outdir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, 'build', 'NoxJP')
os.makedirs(outdir, exist_ok=True)

UNIFY = [('ワインマールの島々', 'ワインマール諸島'), ('大神殿', '大寺院')]   # 表記ゆれの統一
def fix_ja(s):
    s = s.replace('\r', '').replace('\t', ' ')
    for a, b in UNIFY: s = s.replace(a, b)
    s = re.sub(r'(\\n){3,}', r'\\n\\n', s)          # 空行の続きは 1 つに
    s = re.sub(r'^(\\n)+|(\\n)+$', '', s)
    return s

def paras_en(body):
    # DLL と同じ数え方: 改行 2 つ以上を挟んで字が続くところが段落の切れ目
    t = body.replace('\\n', '\n')
    t = t.strip('\n')
    return len(re.findall(r'\S\n\s*\n\s*(?=\S)', t)) if t else 0

def paras_ja(s):
    return s.count('\\n\\n')

en = {}
for l in open(os.path.join(root, 'text', 'en_tlk_v137.tsv'), encoding='utf-8'):
    f = l.rstrip('\n').split('\t')
    if len(f) >= 3: en[f[0]] = f[2]
ja = {}
for p in sorted(glob.glob(os.path.join(root, 'text', 'out', 'tlk_*.tsv'))):
    for l in open(p, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 2 and f[0] in en: ja[f[0]] = fix_ja(f[1])
fix = os.path.join(root, 'text', 'fixes_tlk.tsv')     # 手直し（id 訳）が最優先
if os.path.exists(fix):
    for l in open(fix, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 2 and f[0] in en: ja[f[0]] = fix_ja(f[1])

rows = {}        # (キー, 文脈) → 訳
plain = {}       # キー → 訳（文脈なし。最初に出たもの）
bad_par = []
for id_, body in en.items():
    if id_ not in ja or not norm(body): continue
    j = ja[id_]
    if paras_en(body) != paras_ja(j): bad_par.append(id_)
    k = key(body)
    file_, chunk = id_.split('.')[:2]
    rows[(k, file_ + '.' + chunk)] = j
    plain.setdefault(k, j)
# 旧版（v114、DLC なし）にだけある会話: text/ja_tlk_v114.tsv（id 訳）
p114 = os.path.join(root, 'text', 'en_tlk_v114.tsv')
j114 = os.path.join(root, 'text', 'ja_tlk_v114.tsv')
n114 = 0
if os.path.exists(p114) and os.path.exists(j114):
    jv = {}
    for l in open(j114, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) >= 2: jv[f[0]] = fix_ja(f[1])
    for l in open(p114, encoding='utf-8'):
        f = l.rstrip('\n').split('\t')
        if len(f) < 3 or f[0] not in jv or not norm(f[2]): continue
        k = key(f[2]); file_, chunk = f[0].split('.')[:2]
        if paras_en(f[2]) != paras_ja(jv[f[0]]): bad_par.append('v114:' + f[0])
        rows.setdefault((k, file_ + '.' + chunk), jv[f[0]])
        plain.setdefault(k, jv[f[0]]); n114 += 1
print('v114 だけの会話', n114)
ui = 0
uien = []
for name in ('ja_ui.tsv', 'ja_look.tsv', 'ja_ui_v114.tsv'):
    p = os.path.join(root, 'text', name)
    if not os.path.exists(p): continue
    for l in open(p, encoding='utf-8'):
        if l.startswith('#'): continue
        f = l.rstrip('\n').split('\t')
        if len(f) < 2 or not f[1] or f[1] == '-' or not norm(f[0]): continue
        k = key(f[0])
        uien.append((f[0], fix_ja(f[1])))
        if k not in plain: plain[k] = fix_ja(f[1]); ui += 1
# 手直し（英文 訳）は何よりも優先。英文の数字の所を # にすると、数を差し込む形になる
p = os.path.join(root, 'text', 'ja_extra.tsv')
if os.path.exists(p):
    for l in open(p, encoding='utf-8'):
        if l.startswith('#'): continue
        f = l.rstrip('\n').split('\t')
        if len(f) < 2 or not norm(f[0]): continue
        plain[key(f[0])] = fix_ja(f[1]); ui += 1
        uien.append((f[0], fix_ja(f[1])))
# 画面の幅で切れた名前（"Lg. Heater Shie"）: 1 行の短い英文の頭の部分も引けるようにする（ほかと重なるものは除く）
pre = {}
for e, j in uien:
    if '\\n' in e or len(e) < 11 or len(e) > 40: continue
    for L in range(9, len(e)):
        if e[L - 1] == ' ': continue
        k = key(e[:L])
        if k in plain: continue
        pre.setdefault(k, set()).add(j)
npre = 0
for k, js in pre.items():
    if len(js) == 1: plain[k] = js.pop(); npre += 1
print('切れた名前', npre)

with open(os.path.join(outdir, 'noxjp.tsv'), 'w', encoding='utf-8', newline='\n') as o:
    o.write('# Nox Archaist 日本語化 訳の表（照合キー\t文脈\t訳）\n')
    for (k, c), j in sorted(rows.items()):
        o.write('%s\t%s\t%s\n' % (k, c, j))
    for k, j in sorted(plain.items()):
        o.write('%s\t\t%s\n' % (k, j))
print('会話', len(ja), '/', len(en), '行', len(rows), '文脈なし', len(plain), 'UI', ui)
if bad_par:
    print('段落の数が合わない', len(bad_par), ' '.join(bad_par[:30]))
