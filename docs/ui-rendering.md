# 画面の描画

4タブ共通の `ui::small()` と `ui::large()` は12px・16pxの8ビット階調VLWを使う。文字の幅はM5GFXで測る。VLWの索引は初回だけ作り、未収録の文字や索引の確保に失敗した場合は同じサイズのefontJAで補う。VLWに含まれない文字の表示範囲はefontJAに依存する。

通常のビルドには変換済みの `assets/ui12.vlw` と `assets/ui16.vlw` を使用する。両ファイルは [Noto Sans CJK JP Medium](https://github.com/notofonts/noto-cjk/tree/main/Sans/OTF/Japanese) から作成した。[著作権表示・SIL OFL 1.1](../licenses/NotoSansCJK.txt) を参照。

## 表示文字を増やす場合

フォントを再生成するときだけ、FreeTypeの開発用ファイル、pkg-config、C++14コンパイラと元のOTFが必要。環境変数 `UI_FONT_OTF` に元のOTFの場所を指定し、リポジトリのルートで実行する。変換対象は印字可能なASCIIと、ツールで指定した画面用ソース5ファイルの非ASCII文字。設定ファイルは読み込まない。

```sh
c++ -std=c++14 tools/ui_fonts.cpp $(pkg-config --cflags --libs freetype2) -o .venv/bin/ui-fonts
.venv/bin/ui-fonts "$UI_FONT_OTF"
.venv/bin/python tests/ui_assets_test.py
.venv/bin/pio run -t clean
.venv/bin/pio run
```

VLWはアセンブリで直接埋め込むため、再生成後はクリーンビルドする。ブラウザー版はPCのフォントを使い、実機と字幅が異なる。

## 図形

- 角丸や円はM5GFXの滑らかな塗りつぶしを使用。グラフでは履歴の処理と破線の条件を保ち、接続する線分にだけ平滑描画を使う。水平線、目盛り、観測区間の帯はピクセルに合わせる。
- `include/ui_masks.h` は1画素1バイトの不透明度。MDIの4点は元のSVGを22px、ベルは16pxに描画し、透明度を二値化せずに格納した。Wi-Fiとスキップも同じ方式で描画する。
- 実機ではタブ名、グラフの上下端、時刻設定、リモコンの100%とキャリブレーションの2行、Museの文字とアイコンの間隔を確認する。
