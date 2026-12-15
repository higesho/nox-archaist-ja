# プログラム・マップ・セーブの英文候補を text/en_ui_<ver>.tsv に出す（ファイル, 位置, 終端, 本文）
import sys, os, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from strs import strs
ver = sys.argv[1] if len(sys.argv) > 1 else 'v137'
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
src = os.path.join(root, 'orig', ver, 'NA')
FILES = ['GAME', 'LOADER.P', 'NOXARCH.MAIN', 'LWR.MAIN.RTNS', 'BS.AUX.RTN.BK1', 'BS.AUX.RTN.BK2',
         'BS.ROUTINES.BK1', 'BS.ROUTINES.BK2', 'SRTN.COMBAT.S', 'SRTN.INVENTORY', 'SRTN.NPC.TALK',
         'NPC.JOIN2', 'NPC.JOIN3', 'NPC.JOIN4', 'NPC.JOIN6', 'NPC.JOIN8', 'MOCK.DRIVER', 'CWSPEAK',
         'DATA.MAP.CSTL', 'DATA.MAP.KEEP', 'DATA.MAP.RUIN', 'DATA.MAP.SURF', 'DATA.MAP.SURF1', 'DATA.MAP.SURF2',
         'DATA.MAP.TOWN', 'DATA.MAP.TOWN2', 'DATA.MAP.UM', 'DATA.SAVE.GAMEN']
OK = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ,.'!?\"-:;()/\n+*%#$&")
def good(s):
    t = s.strip()
    if len(t) < 2: return False
    if sum(ch in OK for ch in t) < len(t) * 0.95: return False
    letters = sum(ch.isalpha() for ch in t)
    if letters < 2: return False
    # 繰り返しの多いもの（絵のデータ）を落とす
    if len(set(t.replace(' ', ''))) <= max(2, len(t) // 6): return False
    words = re.findall(r'[A-Za-z]+', t)
    if not words: return False
    # 母音のない長い語ばかりのものを落とす
    vow = sum(1 for w in words if re.search(r'[aeiouyAEIOUY]', w) or len(w) <= 2)
    if vow < len(words) * 0.8: return False
    # 大文字小文字の入り混じり方が不自然なもの
    odd = sum(1 for w in words if len(w) > 2 and re.search(r'[a-z][A-Z]', w))
    if odd > len(words) * 0.2: return False
    return True
out = open(os.path.join(root, 'text', 'en_ui_%s.tsv' % ver), 'w', encoding='utf-8', newline='\n')
tot = 0
for f in FILES:
    p = os.path.join(src, f)
    if not os.path.exists(p): continue
    d = open(p, 'rb').read()
    n = 0
    for o, s, t in strs(d, 2):
        if good(s):
            out.write('%s\t%05X\t%02X\t%s\n' % (f, o, t, s.replace('\n', '\\n'))); n += 1
    print(f, n); tot += n
print('計', tot)
