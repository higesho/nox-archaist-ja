# ImGui を手元でコンパイルした .obj から関数の機械語を取り出し、nac.exe の中で同じ形の所を探す（調査用）
# 使い方: python sigfind.py 関数名の一部 [...]
import struct, sys, os, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OBJS = [os.path.join(ROOT, 'work', 'sig', n) for n in ('imgui_draw.obj', 'imgui.obj', 'imgui_widgets.obj')]
EXE = os.path.join(os.path.dirname(ROOT), 'app', 'nac.exe')

def coff(path):
    d = open(path, 'rb').read()
    mach, nsec, _, psym, nsym, optsz, _ = struct.unpack_from('<HHIIIHH', d, 0)
    secs = []
    for i in range(nsec):
        name, vsz, va, rsz, rptr, preloc, _, nreloc, _, ch = struct.unpack_from('<8sIIIIIIHHI', d, 20 + optsz + i * 40)
        relocs = []
        for r in range(nreloc):
            rva, si, ty = struct.unpack_from('<IIH', d, preloc + r * 10)
            relocs.append((rva, si, ty))
        secs.append((name, d[rptr:rptr + rsz], relocs, ch))
    strtab = psym + nsym * 18
    syms = []
    i = 0
    while i < nsym:
        raw = d[psym + i * 18: psym + i * 18 + 18]
        name, val, sec, ty, cls, naux = struct.unpack('<8sIhHBB', raw)
        if name[:4] == b'\0\0\0\0':
            off = struct.unpack_from('<I', name, 4)[0]
            e = d.index(b'\0', strtab + off)
            nm = d[strtab + off:e].decode('latin-1')
        else:
            nm = name.rstrip(b'\0').decode('latin-1')
        syms.append((nm, val, sec, ty, cls))
        for _ in range(naux): syms.append(None)
        i += 1 + naux
    return secs, syms

def funcs(sub):
    out = []
    for p in OBJS:
        secs, syms = coff(p)
        for s in syms:
            if not s: continue
            nm, val, sec, ty, cls = s
            if sec <= 0 or (ty >> 4) != 2 or cls != 2: continue   # 関数で外部
            if not all(x in nm for x in sub): continue
            name, data, relocs, ch = secs[sec - 1]
            # 同じ節の次の関数まで（/Gy なので節ごとに一つ）
            code = data[val:]
            mask = bytearray(len(code))
            for rva, si, ty2 in relocs:
                o = rva - val
                if 0 <= o < len(code):
                    for k in range(4): mask[o + k] = 1
            out.append((nm, bytes(code), bytes(mask), os.path.basename(p)))
    return out

def exe_text():
    d = open(EXE, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    optsz = struct.unpack_from('<H', d, pe + 20)[0]
    for i in range(nsec):
        name, vsz, va, rsz, rptr, _, _, _, _, ch = struct.unpack_from('<8sIIIIIIHHI', d, pe + 24 + optsz + i * 40)
        if name.rstrip(b'\0') == b'.text':
            return d[rptr:rptr + rsz], va
    raise SystemExit('no .text')

def pattern(code, mask, n):
    pat = b''
    for i in range(min(n, len(code))):
        pat += b'.' if mask[i] else re.escape(code[i:i + 1])
    return re.compile(pat, re.S)

if __name__ == '__main__':
    text, tva = exe_text()
    for nm, code, mask, obj in funcs(sys.argv[1:]):
        print('==', nm, obj, len(code), 'bytes')
        for n in (len(code), 96, 48, 32, 24):
            hits = [m.start() for m in pattern(code, mask, n).finditer(text)]
            print('   先頭 %4d バイト: %d 件 %s' % (n, len(hits), ' '.join('%x' % (tva + h) for h in hits[:6])))
            if len(hits) == 1 and n == len(code): break
