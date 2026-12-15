# 高位ビット付き ASCII の文字列をモジュールから拾う: python strs.py FILE [minlen]
import sys
def strs(d, minlen=4):
    out = []; cur = []; start = 0
    for i, x in enumerate(d):
        c = x & 0x7f
        if x >= 0xa0 and c < 0x7f or x == 0x8d:
            if not cur: start = i
            cur.append('\n' if x == 0x8d else chr(c))
        else:
            if len(cur) >= minlen:
                s = ''.join(cur)
                if sum(ch.isalpha() for ch in s) >= max(3, len(s) // 3):
                    out.append((start, s, x))
            cur = []
    return out
if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    m = int(sys.argv[2]) if len(sys.argv) > 2 else 4
    for o, s, t in strs(d, m):
        print('%05X %02X %r' % (o, t, s))
