# UI の訳 (英語\t日本語) から、配布用の表を作る
#   ふつうの行: 英語の FNV-1a\t日本語
#   値の入る形: P長さ:ハッシュ,...\t日本語   （%s や {} の所に値が入る。数は # にした形で照合する）
# 使い方: python make_ui.py 入力.tsv... 出力.tsv
import re, sys

def fnv(b):
    h = 1469598103934665603
    for c in b:
        h ^= c
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h

def unesc(s):
    return s.replace('\\n', '\n').replace('\\t', '\t')

SPEC = re.compile(r'%[-+ 0#]*\d*(?:\.(\d+))?(?:ll|l|z|h|hh)?([diuxXsfc%])|\{\}')

def conv(s):
    """書式を # (数) と * (値) にし、書式の外の数も # にする"""
    out = []
    pos = 0
    for m in SPEC.finditer(s):
        out.append(('lit', s[pos:m.start()]))
        if m.group(0) == '{}':
            out.append(('tok', '*'))
        else:
            c = m.group(2)
            if c == '%': out.append(('lit', '%'))
            elif c in 'diu': out.append(('tok', '#'))
            elif c == 'f': out.append(('tok', '#.#' if m.group(1) and int(m.group(1)) > 0 else '#'))
            else: out.append(('tok', '*'))
        pos = m.end()
    out.append(('lit', s[pos:]))
    r = ''
    for kind, v in out:
        r += re.sub(r'[0-9]+', '#', v) if kind == 'lit' else v
    return r

def has_spec(s):
    return any(m.group(0) != '%%' for m in SPEC.finditer(s))

*ins, outp = sys.argv[1:]
plain, pats, warn = {}, {}, []
for p in ins:
    for line in open(p, encoding='utf-8'):
        line = line.rstrip('\r\n')
        if not line or line.startswith('#') or '\t' not in line: continue
        en, ja = line.split('\t', 1)
        en = unesc(en)
        if not ja: continue
        if not has_spec(en):
            plain[fnv(en.encode('utf-8'))] = ja
            continue
        te, tj = conv(en), conv(unesc(ja)).replace('\n', '\\n')
        if re.sub(r'[^#*]', '', te) != re.sub(r'[^#*]', '', tj):
            warn.append('値の並びが違う: %r → %r' % (en, ja)); continue
        if '*' not in te:
            plain[fnv(te.encode('utf-8'))] = tj
            continue
        segs = te.split('*')
        if any(not x for x in segs[1:-1]) or len(segs) > 8:
            warn.append('値が続いて照合できない: %r' % en); continue
        if not re.search('[A-Za-z#]', ''.join(segs)):
            continue   # 決まった部分に語がない
        key = 'P' + ','.join('%d:%016x' % (len(x.encode('utf-8')), fnv(x.encode('utf-8'))) for x in segs)
        pats[key] = tj
with open(outp, 'w', encoding='utf-8', newline='\n') as f:
    for h in sorted(plain):
        f.write('%016x\t%s\n' % (h, plain[h]))
    # 決まった部分の長いものから当てる
    for k in sorted(pats, key=lambda k: -sum(int(x.split(':')[0]) for x in k[1:].split(','))):
        f.write('%s\t%s\n' % (k, pats[k]))
for w in warn: print(w)
print(len(plain), '件、値の入る形', len(pats), '件 →', outp)
