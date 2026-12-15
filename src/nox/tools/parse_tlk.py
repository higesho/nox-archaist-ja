# 展開した会話の塊を項目に分ける
# 項目 = 頭（$I / $!KEY / 条件 $N $Y $W $K $A / 引数付き $S2 $P2 $P1 $S1 $T $H）+ '.' + 本文 + $00
# 塊の終わりは '|'(0xFC)
PARAMS = {'S2': 2, 'P2': 2, 'P1': 2, 'S1': 2, 'T': 1, 'H': 4}

def parse(raw):
    items = []
    i = 0; n = len(raw)
    def isp(x): return not (0xA0 <= x <= 0xFE)
    while i < n:
        if raw[i] == 0xFC: break
        if raw[i] != 0xA4:
            # 頭のない塊（使われていないもの）は丸ごと一項目にする
            j = raw.find(b'\xfc', i)
            if j < 0: j = n
            items.append((i, b'', raw[i:j].rstrip(b'\x00')))
            break
        hs = i
        body_start = None
        while True:
            if i >= n: raise ValueError('頭が終わらない @%x' % hs)
            x = raw[i]
            if x == 0xA4:
                i += 1
                c = chr(raw[i] & 0x7f)
                if c == '!':
                    i += 1
                    while i < n and raw[i] not in (0xBA, 0xAE, 0x00): i += 1
                    if raw[i] == 0x00:
                        body_start = i; break
                    if raw[i] == 0xBA:
                        i += 1
                        if raw[i] not in (0xA4, 0xAE):
                            body_start = i; break   # 「$!JOB:He jumps」のような崩れ
                    continue
                two = c + chr(raw[i+1] & 0x7f)
                if two in PARAMS: i += 2 + PARAMS[two]
                elif c in PARAMS: i += 1 + PARAMS[c]
                else: i += 1; continue
                while i < n and raw[i] < 0xA0 and raw[i] != 0x8D: i += 1   # 余分な 00 など
                if raw[i] not in (0xA4, 0xBA, 0xAE):
                    body_start = i; break   # '.' の抜け
                continue
            if x == 0xBA: i += 1; continue
            if x == 0xAE: i += 1; body_start = i; break
            raise ValueError('頭の読み違い @%x: %s' % (i, raw[hs:i+8].hex()))
        head = raw[hs:body_start]
        i = body_start
        while i < n and raw[i] != 0x00: i += 1
        items.append((hs, head, raw[body_start:i]))
        i += 1
    return items

def htext(head):
    s = []; i = 0
    while i < len(head):
        x = head[i]
        if x >= 0xA0 and x != 0xFF: s.append(chr(x & 0x7f))
        else: s.append('[%02X]' % x)
        i += 1
    return ''.join(s)

def btext(body):
    s = []
    for x in body:
        if x == 0x8D: s.append('\\n')
        elif 0xA0 <= x < 0xFF: s.append(chr(x & 0x7f))
        else: s.append('[%02X]' % x)
    return ''.join(s)
