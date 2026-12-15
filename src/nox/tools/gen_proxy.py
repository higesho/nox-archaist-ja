# winmm.dll の代理（x64）を作る：本物の winmm.dll の全部の書き出し関数を、同じ序数で中継する
import pefile, os
here = os.path.dirname(os.path.abspath(__file__))
dll = os.path.join(here, '..', 'src')
p = pefile.PE(r'C:\Windows\System32\winmm.dll', fast_load=True)
p.parse_data_directories([0])
syms = sorted(p.DIRECTORY_ENTRY_EXPORT.symbols, key=lambda s: s.ordinal)
n = len(syms)
c = ['/* winmm.dll の代理：本物の winmm.dll へ全部の関数を渡す（自動生成：tools/gen_proxy.py） */',
     '#include <windows.h>', '',
     '/* 飛び先の表（データ）。中継のコードは proxy_jmp.asm（読み取りと実行だけ） */',
     'void *g_real[%d];' % n]
c.append('static const char *names[%d] = {' % n)
c.append(',\n'.join('    %s' % ('"%s"' % s.name.decode() if s.name else 'NULL') for s in syms) + '};')
c.append('static const WORD ords[%d] = {%s};' % (n, ', '.join(str(s.ordinal) for s in syms)))
c.append('''
static __int64 WINAPI none(void) { return 0; }

void proxy_init(void)
{
    char path[MAX_PATH];
    UINT k = GetSystemDirectoryA(path, MAX_PATH);
    lstrcpyA(path + k, "\\\\winmm.dll");
    HMODULE real = LoadLibraryA(path);
    for (int i = 0; i < %d; i++) {
        void *f = real ? (void *)GetProcAddress(real, names[i] ? names[i] : (LPCSTR)(UINT_PTR)ords[i]) : NULL;
        if (!f) f = (void *)none;
        g_real[i] = f;
    }
}''' % n)
open(os.path.join(dll, 'proxy.c'), 'w', encoding='utf-8', newline='\r\n').write('\n'.join(c) + '\n')
d = ['LIBRARY winmm', 'EXPORTS']
for i, s in enumerate(syms):
    d.append('    %s=t%d @%d%s' % (s.name.decode() if s.name else 'ord%d' % s.ordinal, i, s.ordinal, '' if s.name else ' NONAME'))
open(os.path.join(dll, 'winmm.def'), 'w', encoding='utf-8', newline='\r\n').write('\n'.join(d) + '\n')
a = ['; winmm.dll の代理の中継（自動生成：tools/gen_proxy.py）', 'EXTERN g_real:QWORD', '.code']
for i in range(n):
    a += ['PUBLIC t%d' % i, 't%d PROC' % i, '    jmp QWORD PTR [g_real + %d]' % (i * 8), 't%d ENDP' % i]
a.append('END')
open(os.path.join(dll, 'proxy_jmp.asm'), 'w', encoding='utf-8', newline='\r\n').write('\n'.join(a) + '\n')
print(n, 'exports')
