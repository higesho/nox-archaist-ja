# GAME $945E の展開（後ろ読み LZ）を Python に写したもの
def chunks(d):
    i = 0; out = []
    while i + 3 <= len(d):
        cid = d[i]; ln = d[i+1] | (d[i+2] << 8)
        out.append((cid, i, d[i+3:i+3+ln]))
        i += 3 + ln
    return out

def decompress(data, load=0x99F6, outbase=0x9A00):
    mem = bytearray(0x20000)
    mem[load:load+len(data)] = data
    ln = len(data)
    src = load + ln
    t = (load & 0xff) + (ln & 0xff); c = t >> 8
    t = (load >> 8) + (ln >> 8) + c; c = t >> 8
    t = mem[load] + c; d0 = t & 0xff; c = t >> 8
    t = mem[load+1] + (outbase >> 8) + c; d1 = t & 0xff
    dst = d0 | (d1 << 8)
    top = dst
    st = {'src': src, 'bits': 0}
    def rd():
        st['src'] -= 1
        return mem[st['src']]
    def bit():
        b = (st['bits'] << 1) & 0x1ff
        c = b >> 8; b &= 0xff
        if b == 0:
            a = rd()
            c = a >> 7
            b = ((a << 1) | 1) & 0xff
        st['bits'] = b
        return c
    mem_dst = dst
    # 最初は必ず生の 1 バイト
    mem_dst -= 1; mem[mem_dst] = rd()
    while True:
        if bit() == 0:
            mem_dst -= 1; mem[mem_dst] = rd(); continue
        n = 1
        while bit() == 0:
            n += 1
        L = 0; c = 1
        while True:
            L = (L << 1) | c
            if L > 0xffff:
                return bytes(mem[mem_dst:top]), mem_dst, top
            n -= 1
            if n == 0: break
            c = bit()
        L += 1
        b = rd()
        if b & 0x80:
            v = 0
            for _ in range(4):
                v = (v << 1) | bit()
            v += 1
            hi = v >> 1; lo = ((v & 1) << 7) | (b & 0x7f)
        else:
            hi = 0; lo = b & 0x7f
        s = mem_dst + ((hi << 8) | lo) + 1
        for _ in range(L):
            s -= 1; mem_dst -= 1; mem[mem_dst] = mem[s]

def decompress_tail(data, load=0x4000, outhi=0xA0):
    # 長さが末尾にある形（DATA.LOOK*）: 最後のバイト=下位、その前=上位+outhi
    mem = bytearray(0x20000)
    mem[load:load+len(data)] = data
    src = load + len(data) - 2
    d0 = data[-1]; d1 = (data[-2] + outhi) & 0xff
    top = d0 | (d1 << 8)
    st = {'src': src, 'bits': 0}
    def rd():
        st['src'] -= 1
        return mem[st['src']]
    def bit():
        b = (st['bits'] << 1) & 0x1ff
        c = b >> 8; b &= 0xff
        if b == 0:
            a = rd(); c = a >> 7; b = ((a << 1) | 1) & 0xff
        st['bits'] = b
        return c
    dst = top
    dst -= 1; mem[dst] = rd()
    while True:
        if bit() == 0:
            dst -= 1; mem[dst] = rd(); continue
        n = 1
        while bit() == 0: n += 1
        L = 0; c = 1
        while True:
            L = (L << 1) | c
            if L > 0xffff:
                return bytes(mem[dst:top]), dst, top
            n -= 1
            if n == 0: break
            c = bit()
        L += 1
        b = rd()
        if b & 0x80:
            v = 0
            for _ in range(4): v = (v << 1) | bit()
            v += 1
            hi = v >> 1; lo = ((v & 1) << 7) | (b & 0x7f)
        else:
            hi = 0; lo = b & 0x7f
        s = dst + ((hi << 8) | lo) + 1
        for _ in range(L):
            s -= 1; dst -= 1; mem[dst] = mem[s]
