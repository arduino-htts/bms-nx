# bms-nx

**中文** | [English](README.md) | [日本語](README.ja.md) | [한국어](README.ko.md)

在 Nintendo Switch 上原生运行的 BMS 播放器，用 C++17 + SDL2 从零编写。
不是模拟器、不是安卓层：一个 NRO，直接进歌单，播放 5K / 7K / 9K 谱面，
支持键音、BGA、皮肤系统与带评级的结算页。

![选曲界面](docs/screenshots/select_music.jpg)

## 功能

| | |
|---|---|
| **谱面** | BMS / BME / BML，5 键、7 键、9 键（pop'n 风格）。DP 谱面会被过滤——掌机上十条轨道没法玩。 |
| **键音** | 统一解码为 48 kHz 立体声，软件混音 128 声道。按下即发声，打歪也发声；同一 `#WAV` 重复触发会截断上一次。 |
| **时间轴** | BPM 变化、`#STOP` 停顿、`SCROLL`/`SPEED` 流速变化，全部作用在真实谱面时钟上。 |
| **BGA** | 静态图、`#SWAP`，以及经 `pl_mpeg` 解码的裸 MPEG-1 流，全屏铺在轨道后面。没有 BGA 的谱面循环内置短片。 |
| **皮肤** | 屏幕上的所有元素都来自一个 PNG 文件夹 + `skin.ini`：轨道、note、光柱、判定字、combo、爆炸、判定线、fade/fog 遮罩、面板、菜单、结算、遮板以及音效。 |
| **曲库** | 一个文件夹 = 一首歌，里面的谱面就是它的难度。首次扫描后缓存到 `library.dat`，之后只在文件变化时重扫。 |
| **计分** | EX 分、实时准确率、最大连击、五项判定数、AAA–F 评级，以及每张谱的最高分（`scores.dat`）。 |

![难度选择](docs/screenshots/mode_select.jpg)

## 操作

| 按键 | 选曲 | 难度选择 | 游玩中 |
|---|---|---|---|
| 十字键 上/下 | 选歌 | 选难度 | — |
| 十字键 左/右 | — | 调速 | — |
| A | 进入 | 开始 | — |
| B | — | 返回 | — |
| X | — | 切换 EFFECT | — |
| Y | — | 切换 AUTO | — |
| L / R | — | 血条 / 效果 | — |
| + | 皮肤设置 | — | 退出歌曲 |
| − | 键位设置 | — | — |

难度页下方五个方框就是全部选项：

* **SPEED** – 1.0× 到 3.0× 流速
* **AUTO** – `OFF`、`AUTO`（全自动，不计分）、`A-SCR`（只自动碟子，碟子 note
  隐藏并在轨道上竖写 AUTO）、`7to5`（7 键谱用 5 键界面，第 6/7 键自动演奏）、`5ONLY`（在 7to5 基础上碟子也自动）
* **EFFECT** – `OFF`、`MIR`、`RAN`、`SRAN`、`FAD1/2/E`、`FOG1/2/3`
* **GAUGE** – `NM`、`EZ`、`HD`、`OFF`（不死也不计分）
* **难度名与等级**，数字按 `#DIFFICULTY` 上色

![游玩界面](docs/screenshots/play.jpg)

## 安装

1. 把 `bms-nx.nro` 放到 `sdmc:/switch/bms-nx/bms-nx.nro`。
2. 歌曲放 `sdmc:/switch/bms-nx/BMS/` —— **一首歌一个文件夹**，谱面放在文件夹里。
3. 从 homebrew menu 启动（按住 R 启动已安装的标题可获得全内存 applet，字体图集需要）。

首次启动会扫描目录并在 NRO 旁写入 `library.dat`；以后启动读缓存，只重读大小或
时间戳有变化的文件。

## 皮肤

内置皮肤会自动复制到 `sdmc:/switch/bms-nx/skins/default/`，版本号变化时自动刷新。
一个皮肤就是一个含 `skin.ini` 的文件夹。完整键名见
[`skins/default/skin.ini`](skins/default/skin.ini)——每个贴图都有代码兜底，缺图也能跑。

可选音效（相对路径）：

```ini
[sounds]
cursor = cursor.wav        ; 移动光标
clear = clear.wav          ; 通关
clear_loop = 0
fail = fail.wav            ; 血条耗尽
fail_loop = 0
gameover = gameover.wav    ; 手动退出也播
```

## 优化曲库

网上下载的谱面通常巨大：1280×720 的 BMP 曲绘、44 kHz 立体声 WAV 键音、DivX/WMV 的 BGA。
每次 release 都附一个图形化小工具：

**[`dist/BmsOptimizer.exe`](dist/BmsOptimizer.exe)** —— 选择你的 `BMS` 目录，它会

* 把 BGA 视频（AVI / WMV / MP4 / MOV / MKV / WEBM）转成 MPEG-1，码率与宽度可调，
  这是本播放器唯一能解码的视频格式；
* 把 BMP/TGA 转成 PNG，并缩小过大的图片；
* 把 WAV 键音转成 OGG，播放器优先读取 OGG，加载更快、占卡更小。

视频与音频需要 FFmpeg：工具会在 `PATH` 或自身所在目录查找 `ffmpeg.exe`。

## 构建

```
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build
```

CI 会在每次推送时构建 NRO（`.github/workflows/build-nro.yml`）。

无需主机的自检：

```
g++ -std=c++17 -O1 -Wall -Wextra -Werror -o tests/run \
    src/bms.cpp src/encoding.cpp src/wav.cpp src/keymap.cpp src/songdb.cpp \
    tests/parser_tests.cpp
./tests/run          # 113 项检查
```

## 结算页面

![结算](docs/screenshots/result.jpg)

## 第三方

* [SDL2](https://libsdl.org) —— 窗口、输入、音频设备
* [stb_image / stb_vorbis](https://github.com/nothings/stb) —— PNG/JPEG/BMP/TGA 与 OGG
* [pl_mpeg](https://github.com/phoboslab/pl_mpeg) —— MPEG-1 视频
* Noto Sans CJK 离线栅格化为 `romfs/font16.bin`，不随包分发字体本身。
  图集由 `tools/gen_font_atlas.py` 生成，字体遵循 SIL Open Font License（`romfs/OFL.txt`）。

## 许可

源码按原样提供，供个人使用。内置美术素材版权归其作者；第三方库遵循各自许可。
