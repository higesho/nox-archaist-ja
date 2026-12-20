# Companion のソースから、画面に出そうな文字列リテラルを集める（nac.exe に同じバイト列があるものだけ）
# 出力: text/en_ui_src.tsv  (ファイル:行\t英語)
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(os.path.dirname(ROOT), 'src')
EXE = open(os.path.join(os.path.dirname(ROOT), 'app', 'nac.exe'), 'rb').read()
files = [os.path.join(SRC, 'src', f) for f in sorted(os.listdir(os.path.join(SRC, 'src'))) if f.endswith(('.cpp', '.h'))]
files.append(os.path.join(SRC, 'NoxArchaistCompanion', 'Emulator', 'pp', 'postprocessor.cpp'))

lit = re.compile(r'(?<![A-Za-z0-9_])(?:u8)?"((?:[^"\\\n]|\\.)*)"')
def unescape(s):
    return (s.replace('\\n', '\n').replace('\\t', '\t').replace('\\"', '"').replace("\\'", "'")
            .replace('\\\\', '\\'))

def plausible(s):
    if not re.search('[A-Za-z]', s): return False
    if re.fullmatch(r'[a-z0-9_.\-/]+', s): return False             # キー・ファイル名
    if re.fullmatch(r'[A-Za-z0-9_]+\.(json|ini|png|bin|txt|glsl|hdv|po|bmp|ttf|spritefont|yaml|wav)', s, re.I): return False
    if s.startswith(('#version', 'gl_', 'GL_', 'uniform ', 'layout')): return False
    if '##' in s and not s.split('##')[0].strip(): return False   # 見えない ID だけ
    return True

out = []
seen = set()
for p in files:
    rel = os.path.relpath(p, SRC).replace('\\', '/')
    for no, line in enumerate(open(p, encoding='utf-8', errors='replace'), 1):
        code = line.split('//')[0] if '"' not in line.split('//')[0][-1:] else line
        for m in lit.finditer(line):
            s = unescape(m.group(1))
            if not plausible(s): continue
            # 見える部分（## の前、### の前）
            vis = s.split('##')[0] if '##' in s else s
            if not vis.strip() or not re.search('[A-Za-z]', vis): continue
            if s.encode('utf-8') not in EXE: continue
            if (rel, s) in seen: continue
            seen.add((rel, s))
            out.append((rel, no, s, vis))
with open(os.path.join(ROOT, 'text', 'en_ui_src.tsv'), 'w', encoding='utf-8', newline='\n') as f:
    for rel, no, s, vis in out:
        f.write('%s:%d\t%s\n' % (rel, no, vis.replace('\n', '\\n').replace('\t', '\\t')))
print(len(out), '件')
