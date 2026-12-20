# ノックス・アーケイスト コンパニオン 日本語化 ソース

Nox Archaist Companion 3.0.6（`nac.exe`）用の `winmm.dll`（NAC のフォルダに置くと、ゲーム画面・会話ログ・NAC のメニューやウインドウを日本語にする）と、訳の表を作る道具です。

- `dll/` … winmm.dll（x64）の本体。本物の winmm.dll の関数をすべて中継します。
  - `nacjp.c` … ゲーム画面。エミュレータの Apple //e のメモリと画面の絵を探し、英文を読み取って東雲 12 ドットで日本語を描きます。会話ログにも同じ訳を送ります。
  - `nacui.c` … NAC の画面（Dear ImGui）。文字を描く・測る・折り返す関数を機械語の形で探して横取りし、訳の表 `NacJP/nacui.tsv` で置き換えます。日本語の字は `NacJP/shnm16jp.ttf` を NAC のフォントに足して描きます。
  - 先に `tools/gen_proxy.py` で中継の部分（`proxy.c`・`proxy_jmp.asm`・`winmm.def`）を、`tools/make_font.py` で字の表 `dll/font12.inc` を作ります。
  - `build.bat`（Visual Studio の x64 の cl と ml64）で `build/winmm.dll` を作ります。`build.bat test` は試験用の仕組み（`NACJP_TEST`、表の読み直しと記録）を入れた版を作ります（配布しません）。
- `tools/make_ttf.py` … 東雲 16 ドットの BDF から、ドットをそのまま形にした TTF を作る
- `tools/extract_ui.py` … NAC のソースから、画面に出る文字列を集める
- `tools/make_ui.py` … 英語と訳の一覧から NAC の画面用の表 `nacui.tsv` を作る（数字や `%s` などの入る文は型にします）
- `tools/sigfind.py` / `tools/scan_cpuconst.py` / `tools/scan_shadow.py` … 調査用。横取りする関数や表の場所を探す
- `tools/nac.py` … 試験用。NAC を起動し、そのウインドウだけを撮影・操作する

ゲーム画面の訳の表 `NacJP/nacjp.tsv` は、本編の日本語化MODの `NoxJP/noxjp.tsv` と同じものです（`src/nox/tools/make_data.py` で作ります）。

必要なもの: Python 3（pefile、Pillow、fontTools）、Visual Studio。
NAC 本体、ゲーム本体（GOG 版）、訳のファイル、東雲フォント（BDF、`font/` に置く）は各自で用意してください。
