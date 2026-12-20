# 動いている nac.exe のデータ領域から AppleWin の memshadow / memwrite の表を探す（調査用）
import ctypes, ctypes.wintypes as W, struct, sys, json, os

k32 = ctypes.windll.kernel32
psapi = ctypes.windll.psapi
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
pid = json.load(open(os.path.join(ROOT, 'test', 'nac_ctl.json')))['pid']
h = k32.OpenProcess(0x0410, False, pid)

def rd(addr, n):
    buf = ctypes.create_string_buffer(n); got = ctypes.c_size_t()
    if not k32.ReadProcessMemory(h, ctypes.c_void_p(addr), buf, n, ctypes.byref(got)): return None
    return buf.raw[:got.value]

mods = (ctypes.c_void_p * 1024)(); need = W.DWORD()
psapi.EnumProcessModulesEx(h, mods, ctypes.sizeof(mods), ctypes.byref(need), 3)
base = mods[0]
hdr = rd(base, 0x1000)
pe = struct.unpack_from('<I', hdr, 0x3c)[0]
nsec = struct.unpack_from('<H', hdr, pe + 6)[0]
optsz = struct.unpack_from('<H', hdr, pe + 20)[0]
so = pe + 24 + optsz
for i in range(nsec):
    name, vsz, va, rsz, rptr, _, _, _, _, ch = struct.unpack_from('<8sIIIIIIHHI', hdr, so + i * 40)
    if not (ch & 0x80000000): continue
    data = rd(base + va, vsz)
    if not data: print('読めない', name); continue
    q = struct.unpack('<%dQ' % (len(data) // 8), data[:len(data) // 8 * 8])
    for j in range(len(q) - 512):
        vals = {}
        ok = True
        for p in range(2, 0xC0):
            v = q[j + p]
            if not v: ok = False; break
            b = v - p * 256
            vals[b] = vals.get(b, 0) + 1
            if len(vals) > 2: ok = False; break
        if not ok: continue
        best = max(vals, key=vals.get)
        if vals[best] < 100: continue
        print('%s off=%x 表=%x 値=%s' % (name, va + j * 8, base + va + j * 8, {hex(k): c for k, c in vals.items()}))
        w = q[j + 256: j + 512]
        wv = {}
        for p in range(2, 0xC0):
            if w[p]: wv[w[p] - p * 256] = wv.get(w[p] - p * 256, 0) + 1
        print('   次の表', {hex(k): c for k, c in wv.items()})
        print('   0,1,c0,d0,e0,ff:', [hex(q[j + p]) for p in (0, 1, 0xC0, 0xD0, 0xE0, 0xFF)])
