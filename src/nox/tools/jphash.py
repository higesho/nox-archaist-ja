# 英文の照合キー: 空白と改行を除き、文字 (0x21..0x7E) だけを並べた ASCII の FNV-1a 64
def norm(s):
    return ''.join(ch for ch in s.replace('\\n', '') if 0x21 <= ord(ch) <= 0x7E)
def fnv(s):
    h = 1469598103934665603
    for b in s.encode('ascii', 'replace'):
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h
def key(s):
    return '%016X' % fnv(norm(s))
