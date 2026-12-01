# bms-nx

[中文](README.zh-CN.md) | [English](README.md) | **日本語** | [한국어](README.ko.md)

Nintendo Switch 上でネイティブに動く BMS プレイヤー。C++17 + SDL2 で一から書いた NRO です。
エミュレータでも Android レイヤーでもなく、起動するとそのまま曲リストが開き、
5K / 7K / 9K の譜面をキー音・BGA・スキン・ランク付きリザルトで遊べます。

![曲選択](docs/screenshots/select_music.jpg)

## できること

| | |
|---|---|
| **譜面** | BMS / BME / BML、5 鍵・7 鍵・9 鍵（pop'n 形式）。DP 譜面は除外されます（携帯機で 10 レーンは遊べないため）。 |
| **キー音** | 48 kHz ステレオに揃えてソフトウェアミックス（128 音）。押せば鳴り、外しても鳴ります。同じ `#WAV` の再発音は前の音を切ります。 |
| **時間軸** | BPM 変化、`#STOP` の停止、`SCROLL` / `SPEED` の流速変化を実時間に反映します。 |
| **BGA** | 静止画、`#SWAP`、`pl_mpeg` による生 MPEG-1 ストリームをレーン裏に全画面表示。BGA の無い譜面は同梱クリップをループします。 |
| **スキン** | 画面上の要素はすべて PNG フォルダ + `skin.ini` で定義：レーン、ノーツ、ビーム、判定文字、コンボ、爆発、判定ライン、fade/fog マスク、パネル、メニュー、リザルト、シャッター、効果音。 |
| **ライブラリ** | フォルダ 1 つ = 曲 1 つ、中の譜面が難易度。初回スキャン後 `library.dat` にキャッシュし、変更があったファイルだけ再読み込みします。 |
| **スコア** | EX スコア、実行精度、最大コンボ、判定内訳、AAA–F ランク、譜面ごとのベスト（`scores.dat`）。 |

![モード選択](docs/screenshots/mode_select.jpg)

## 操作

| ボタン | 曲選択 | 難易度選択 | プレイ中 |
|---|---|---|---|
| 十字キー 上下 | 曲を選ぶ | 譜面を選ぶ | — |
| 十字キー 左右 | — | 流速 | — |
| A | 決定 | 開始 | — |
| B | — | 戻る | — |
| X | — | EFFECT 切替 | — |
| Y | — | AUTO 切替 | — |
| L / R | — | ゲージ / エフェクト | — |
| + | スキン設定 | — | 曲を抜ける |
| − | キー設定 | — | — |

難易度画面の下にある 5 つの枠がオプションです。

* **SPEED** – 1.0× 〜 3.0×
* **AUTO** – `OFF`、`AUTO`（全自動・採点なし）、`A-SCR`（スクラッチのみ自動、
  そのノーツは描画されずレーンに AUTO の縦書き）、`7to5`（7 鍵譜面を 5 鍵 UI で、6・7 鍵は自動演奏）、
  `5ONLY`（7to5 に加えてスクラッチも自動）
* **EFFECT** – `OFF`、`MIR`、`RAN`、`SRAN`、`FAD1/2/E`、`FOG1/2/3`
* **GAUGE** – `NM`、`EZ`、`HD`、`OFF`（落ちない・採点なし）
* **難易度名とレベル**、数字は `#DIFFICULTY` で色分け

![プレイ画面](docs/screenshots/play.jpg)

## インストール

1. `bms-nx.nro` を `sdmc:/switch/bms-nx/bms-nx.nro` に置きます。
2. 曲は `sdmc:/switch/bms-nx/BMS/` に、**1 曲 = 1 フォルダ**で配置します。
3. homebrew menu から起動します（インストール済みタイトルで R を押しながら起動すると
   フルメモリの applet になり、フォントアトラスに必要です）。

初回起動でフォルダを走査し、NRO の隣に `library.dat` を書き出します。以降はキャッシュを
読み、サイズかタイムスタンプが変わったファイルだけを読み直します。

## スキン

同梱スキンは `sdmc:/switch/bms-nx/skins/default/` にコピーされ、バンドル版の番号が
変わると更新されます。スキンは `skin.ini` を含むフォルダです。キー一覧は
[`skins/default/skin.ini`](skins/default/skin.ini) を参照してください。画像が無い場合は
コード側の描画で代替されるため、部分的なスキンでも動作します。

定義できる効果音（相対パス、すべて任意）：

```ini
[sounds]
cursor = cursor.wav        ; 選択移動
clear = clear.wav          ; クリア
clear_loop = 0
fail = fail.wav            ; ゲージ切れ
fail_loop = 0
gameover = gameover.wav    ; 途中退出でも再生
```

## ライブラリの最適化

配布されている譜面は巨大なことがほとんどです（1280×720 の BMP、44 kHz ステレオ WAV、
DivX/WMV の BGA）。リリースには GUI ツールを同梱しています。

**[`dist/BmsOptimizer.exe`](dist/BmsOptimizer.exe)** — `BMS` フォルダを選ぶだけで

* BGA 動画（AVI / WMV / MP4 / MOV / MKV / WEBM）を MPEG-1 に変換（ビットレート・幅は指定可）。
  本プレイヤーがデコードできる唯一の動画形式です。
* BMP/TGA を PNG に変換し、大きすぎる画像を縮小します。
* WAV キー音を OGG に変換します。プレイヤーは OGG を優先して読むため、
  読み込みが速く容量も減ります。

動画と音声には FFmpeg が必要です。`PATH` か exe と同じフォルダの `ffmpeg.exe` を探します。

## ビルド

```
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build
```

NRO は push のたびに CI がビルドします（`.github/workflows/build-nro.yml`）。

実機不要のチェック：

```
g++ -std=c++17 -O1 -Wall -Wextra -Werror -o tests/run \
    src/bms.cpp src/encoding.cpp src/wav.cpp src/keymap.cpp src/songdb.cpp \
    tests/parser_tests.cpp
./tests/run          # 113 項目
```

## リザルト画面

![リザルト](docs/screenshots/result.jpg)

## サードパーティ

* [SDL2](https://libsdl.org) — ウィンドウ、入力、オーディオデバイス
* [stb_image / stb_vorbis](https://github.com/nothings/stb) — PNG/JPEG/BMP/TGA と OGG
* [pl_mpeg](https://github.com/phoboslab/pl_mpeg) — MPEG-1 動画
* Noto Sans CJK はオフラインで `romfs/font16.bin` にラスタライズしており、フォント本体は
  同梱していません。アトラスは `tools/gen_font_atlas.py` が生成し、フォントは
  SIL Open Font License（`romfs/OFL.txt`）に従います。

## ライセンス

ソースは個人利用向けに現状のまま提供されます。同梱のアートワークは作者に帰属し、
サードパーティライブラリはそれぞれのライセンスに従います。
