# 動いている nac.exe から cpuconstants を探し、その近くのコードを指すポインタを並べる（調査用）
import ctypes, ctypes.wintypes as W, struct, json, os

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
secs = []
for i in range(nsec):
    name, vsz, va, rsz, rptr, _, _, _, _, ch = struct.unpack_from('<8sIIIIIIHHI', hdr, so + i * 40)
    secs.append((name.rstrip(b'\0').decode(), va, vsz, ch))
text = [s for s in secs if s[0] == '.text'][0]
for name, va, vsz, ch in secs:
    if not (ch & 0x80000000): continue
    data = rd(base + va, vsz)
    u = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
    for j in range(len(u) - 17):
        if u[j] == 0x11600 and u[j + 3] == 0x421 and u[j + 4] == 0x420 and u[j + 2] == u[j + 1] + 2 and u[j + 12] == 5:
            a = base + va + j * 4
            print('cpuconstants', hex(a), [hex(x) for x in u[j:j + 17]])
            lo = (j * 4 - 128) & ~7
            for k in range(lo, j * 4 + 256, 8):
                v = struct.unpack_from('<Q', data, k)[0]
                if base + text[1] <= v < base + text[1] + text[2]:
                    code = rd(v, 48)
                    print('  +%4d %x -> %x  %s' % (k - j * 4, base + va + k, v, code.hex()))
                elif v and v < 0x100:
                    print('  +%4d %x = %d' % (k - j * 4, base + va + k, v))
