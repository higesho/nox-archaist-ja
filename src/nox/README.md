# ノックス・アーケイスト 日本語化 ソース

GOG 版 Nox Archaist 用の `winmm.dll`（ゲームのフォルダに置くと、画面の英文を読み取って日本語を重ねて描く）と、訳の表を作る道具です。

- `dll/` … winmm.dll（x64）の本体。本物の winmm.dll の関数をすべて中継します。
  - 先に `tools/gen_proxy.py` で中継の部分（`proxy.c`・`proxy_jmp.asm`・`winmm.def`）を、`tools/make_font.py` で字の表 `dll/font12.inc` を作ります。
  - `build.bat`（Visual Studio の x64 の cl と ml64）で `build/winmm.dll` を作ります。`build.bat test` は試験用の仕組み（`NOXJP_TEST`、表の読み直しと記録）を入れた版を作ります（配布しません）。
- `tools/prodos.py` … HDV（ProDOS のディスク像）からファイルを取り出す
- `tools/nxlz.py` / `tools/dumpall.py` / `tools/parse_tlk.py` … 圧縮された会話・説明のデータを展開して分ける
- `tools/make_en_tlk.py` / `tools/make_en_ui.py` … 英文の一覧を作る
- `tools/merge_ui.py` / `tools/make_data.py` … 訳をまとめ、英文のハッシュと訳の表 `NoxJP/noxjp.tsv` を作る
- `tools/check_terms.py` … 用語のそろい方を調べる
- `tools/nox.py` … 試験用。ゲームを起動し、そのウインドウだけを撮影・操作する

必要なもの: Python 3（pefile、Pillow）、Visual Studio。
ゲーム本体（GOG 版）、訳のファイル、東雲フォント（BDF、`font/` に置く）は各自で用意してください。
