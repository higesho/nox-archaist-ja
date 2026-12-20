@echo off
rem 引数なし: 配布版を ..\build\winmm.dll に作る
rem build.bat test: 試験版（/DNACJP_TEST）を ..\build\test\winmm.dll に作る（配布しない）
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cd /d "%~dp0"
set O=..\build\obj
set OUT=..\build\winmm.dll
set DEF=
if "%1"=="test" (
  set O=..\build\test\obj
  set OUT=..\build\test\winmm.dll
  set DEF=/DNACJP_TEST
)
if not exist %O% mkdir %O%
rc /nologo /fo %O%\nacjp.res nacjp.rc || exit /b 1
ml64 /nologo /c /Fo%O%\proxy_jmp.obj proxy_jmp.asm || exit /b 1
cl /nologo /O2 /MT /W3 /utf-8 /LD /D_CRT_SECURE_NO_WARNINGS %DEF% /Fo%O%\ proxy.c nacjp.c nacui.c %O%\proxy_jmp.obj %O%\nacjp.res /Fe%OUT% /link /DEF:winmm.def kernel32.lib user32.lib gdi32.lib opengl32.lib || exit /b 1
