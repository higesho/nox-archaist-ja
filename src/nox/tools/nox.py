# Nox Archaist（microM8）を起動し、自分が起動した PID のウインドウだけを撮影・操作する
# 使い方:
#   python nox.py start            起動して PID を test/nox_ctl.json に記録
#   python nox.py shot NAME        capture/NAME.png に撮る（PrintWindow、前面に出さない）
#   python nox.py keys "abc{RET}"  PostMessage でキーを送る（{RET}{ESC}{SP}{UP}{DN}{LT}{RT}{WAIT:ms}）
#   python nox.py stop             記録した PID だけを止める
#   python nox.py list             ウインドウ一覧
import ctypes, ctypes.wintypes as W, json, os, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = os.path.dirname(ROOT)
STATE = os.path.join(ROOT, 'test', 'nox_ctl.json')
u32 = ctypes.windll.user32
g32 = ctypes.windll.gdi32

def load():
    try: return json.load(open(STATE))
    except Exception: return {}

def save(s):
    os.makedirs(os.path.dirname(STATE), exist_ok=True)
    json.dump(s, open(STATE, 'w'))

def windows():
    res = []
    @ctypes.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def cb(h, l):
        pid = W.DWORD(); u32.GetWindowThreadProcessId(h, ctypes.byref(pid))
        n = u32.GetWindowTextLengthW(h); b = ctypes.create_unicode_buffer(n + 1)
        u32.GetWindowTextW(h, b, n + 1)
        if u32.IsWindowVisible(h): res.append((h, pid.value, b.value))
        return True
    u32.EnumWindows(cb, 0)
    return res

def hwnd():
    s = load(); pid = s.get('pid')
    if not pid: sys.exit('起動していない')
    for h, p, t in windows():
        if p == pid and t: return h, t
    sys.exit('PID %d のウインドウがない' % pid)

def start(exe='noxarchaist.exe'):
    env = dict(os.environ)
    p = subprocess.Popen([os.path.join(GAME, exe)], cwd=GAME, env=env)
    save({'pid': p.pid})
    for i in range(60):
        time.sleep(0.5)
        for h, pid, t in windows():
            if pid == p.pid and t:
                print('pid', p.pid, 'hwnd', h, 'title', repr(t)); return
    print('pid', p.pid, '（ウインドウ未検出）')

def shot(name):
    from PIL import Image
    h, t = hwnd()
    r = W.RECT(); u32.GetClientRect(h, ctypes.byref(r))
    w, hh = r.right, r.bottom
    hdc = u32.GetDC(h); mdc = g32.CreateCompatibleDC(hdc)
    bmp = g32.CreateCompatibleBitmap(hdc, w, hh); g32.SelectObject(mdc, bmp)
    u32.PrintWindow(h, mdc, 3)  # PW_CLIENTONLY|PW_RENDERFULLCONTENT
    class BI(ctypes.Structure):
        _fields_ = [('biSize', W.DWORD), ('biWidth', W.LONG), ('biHeight', W.LONG), ('biPlanes', W.WORD),
                    ('biBitCount', W.WORD), ('biCompression', W.DWORD), ('biSizeImage', W.DWORD),
                    ('a', W.LONG), ('b', W.LONG), ('c', W.DWORD), ('d', W.DWORD)]
    bi = BI(); bi.biSize = 40; bi.biWidth = w; bi.biHeight = -hh; bi.biPlanes = 1; bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * hh * 4)
    g32.GetDIBits(mdc, bmp, 0, hh, buf, ctypes.byref(bi), 0)
    g32.DeleteObject(bmp); g32.DeleteDC(mdc); u32.ReleaseDC(h, hdc)
    im = Image.frombuffer('RGBA', (w, hh), buf.raw, 'raw', 'BGRA', 0, 1).convert('RGB')
    os.makedirs(os.path.join(ROOT, 'capture'), exist_ok=True)
    p = os.path.join(ROOT, 'capture', name + '.png'); im.save(p); print(p, w, hh, repr(t))

VK = {'RET': 0x0d, 'ESC': 0x1b, 'SP': 0x20, 'UP': 0x26, 'DN': 0x28, 'LT': 0x25, 'RT': 0x27, 'BS': 0x08, 'TAB': 0x09}

EXT = (0x25, 0x26, 0x27, 0x28)

def post(h, vk, ch=None):
    sc = u32.MapVirtualKeyW(vk, 0)
    lp = 1 | (sc << 16) | ((1 << 24) if vk in EXT else 0)
    u32.PostMessageW(h, 0x100, vk, lp)
    if ch is not None: u32.PostMessageW(h, 0x102, ch, lp)
    time.sleep(0.05)
    u32.PostMessageW(h, 0x101, vk, lp | 0xC0000000)

def keys(seq, delay=0.12):
    h, t = hwnd()
    i = 0
    while i < len(seq):
        c = seq[i]
        if c == '{':
            j = seq.index('}', i); tok = seq[i + 1:j]; i = j + 1
            if tok.startswith('WAIT:'): time.sleep(int(tok[5:]) / 1000); continue
            vk = VK[tok]
            post(h, vk, vk if vk in (0x0d, 0x1b, 0x20, 0x08, 0x09) else None)
        else:
            i += 1
            vk = u32.VkKeyScanW(ord(c)) & 0xff
            post(h, vk, ord(c))
        time.sleep(delay)

def stop():
    s = load(); pid = s.get('pid')
    if pid: subprocess.call(['taskkill', '/PID', str(pid), '/F'])
    save({})

if __name__ == '__main__':
    a = sys.argv[1:]
    if a[0] == 'start': start(*a[1:])
    elif a[0] == 'shot': shot(a[1] if len(a) > 1 else 'shot')
    elif a[0] == 'keys': keys(a[1])
    elif a[0] == 'stop': stop()
    elif a[0] == 'list':
        for w in windows(): print(w)
