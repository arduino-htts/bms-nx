# bms-nx

[中文](README.zh-CN.md) | **English** | [日本語](README.ja.md) | [한국어](README.ko.md)

A BMS player for the Nintendo Switch, written from scratch in C++17 with SDL2.
No emulator, no Android layer, no GameMaker: a native NRO that boots straight into
a song list and plays 5K / 7K / 9K charts with keysounds, BGA, a skin system and a
scored result screen.

![Song select](docs/screenshots/select_music.jpg)

## What it does

| | |
|---|---|
| **Charts** | BMS / BME / BML, 5 key, 7 key and 9 key (pop'n style). Double play is filtered out — ten lanes cannot be played on a handheld. |
| **Keysounds** | Decoded to 48 kHz stereo and mixed in software with 128 voices. Every key press sounds its key, hit or miss; retriggering the same `#WAV` cuts the previous instance. |
| **Timing** | BPM changes, `#STOP` freezes, and `SCROLL` / `SPEED` scroll changes, all applied to the real chart clock. |
| **BGA** | Still images, `#SWAP`, and raw MPEG-1 elementary streams through `pl_mpeg`, full screen behind the lanes. Charts with no BGA loop the bundled clip. |
| **Skin** | Everything on screen comes from a folder of PNGs plus a `skin.ini`: lanes, notes, beams, judge text, combo, explosion, judge line, fade/fog masks, panel, menus, result art, shutters and the sound cues. |
| **Library** | A folder is one song; the charts inside it are its difficulties. Scanned once, cached in `library.dat`, re-scanned only when files change. |
| **Scoring** | EX score, running accuracy, max combo, per-judgement counts, AAA–F rank, and a best score per chart kept in `scores.dat`. |

![Mode select](docs/screenshots/mode_select.jpg)

## Playing

| Button | Song list | Difficulty | In game |
|---|---|---|---|
| D-pad up / down | move selection | pick chart | — |
| D-pad left / right | — | scroll speed | — |
| A | open the song | start | — |
| B | — | back | — |
| X | — | cycle EFFECT | — |
| Y | — | cycle AUTO | — |
| L / R | — | gauge / effect | — |
| + | skin settings | — | quit the song |
| − | key settings | — | — |

The five boxes along the bottom of the difficulty screen are its options:

* **SPEED** – 1.0× to 3.0× scroll
* **AUTO** – `OFF`, `AUTO` (everything plays itself, nothing scores), `A-SCR`
  (only the scratch plays itself, its notes hidden behind the word AUTO written
  down that lane), `7to5` (a seven key chart on the five key interface, the sixth
  and seventh keys played for you) and `5ONLY` (the same, with the scratch playing
  itself too)
* **EFFECT** – `OFF`, `MIR`, `RAN`, `SRAN`, `FAD1/2/E` and `FOG1/2/3`
* **GAUGE** – `NM`, `EZ`, `HD`, `OFF` (never fails, never scores)
* **difficulty name and level**, the digits tinted by `#DIFFICULTY`

![Play](docs/screenshots/play.jpg)

## Installing

1. Copy `bms-nx.nro` to `sdmc:/switch/bms-nx/bms-nx.nro`.
2. Put your songs under `sdmc:/switch/bms-nx/BMS/` — one folder per song, with
   that song's charts inside it.
3. Launch it from the homebrew menu. Holding R while starting an installed title
   gives a full-memory applet, which the font atlas wants.

The first launch scans the folder and writes `library.dat` next to the NRO; later
launches read the cache and only re-read the files whose size or timestamp
changed.

## Skin

The default skin is bundled, copied to `sdmc:/switch/bms-nx/skins/default/` on
first run and refreshed whenever the bundled version changes. A skin is a folder
with a `skin.ini`, the PNGs it names and optional WAVs. See
[`skins/default/skin.ini`](skins/default/skin.ini) for the full key list — every
texture has a fallback drawn in code, so a partial skin still runs.

Sound cues a skin may define (all optional, relative to the skin folder):

```ini
[sounds]
cursor = cursor.wav        ; moving the selection
clear = clear.wav          ; stage clear
clear_loop = 0
fail = fail.wav            ; gauge emptied
fail_loop = 0
gameover = gameover.wav    ; also played when quitting a song
```

## Optimising a library

Songs straight from the internet are usually enormous: BMP wallpaper at
1280×720, 44 kHz stereo WAV keysounds, BGA in DivX or WMV. A small GUI tool ships
with each release:

**[`dist/BmsOptimizer.exe`](dist/BmsOptimizer.exe)** — pick your `BMS` folder and it

* converts BGA video (AVI / WMV / MP4 / MOV / MKV / WEBM) to MPEG-1 at the bitrate
  and width you choose, the only video format this player decodes;
* re-encodes BMP/TGA art to PNG and shrinks oversized images;
* converts WAV keysounds to OGG, which the player prefers over WAV and which cuts
  both loading time and card usage.

FFmpeg is required for video and audio; the tool looks for `ffmpeg.exe` on `PATH`
or next to itself.

## Building

```
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build
```

CI builds the NRO on every push (`.github/workflows/build-nro.yml`).

Host checks that need no console:

```
g++ -std=c++17 -O1 -Wall -Wextra -Werror -o tests/run \
    src/bms.cpp src/encoding.cpp src/wav.cpp src/keymap.cpp src/songdb.cpp \
    tests/parser_tests.cpp
./tests/run          # 113 checks
```

Two helpers that run on a PC and use the same code as the console:

`
# decode one frame exactly the way the player does (program streams included)
g++ -std=c++17 -O2 -I vendor -o mpgframe tools/mpgframe.cpp vendor/pl_mpeg_impl.c
./mpgframe bga.mpg frame.ppm 60

# print the timing the parser derives from a chart (measures, first note, first BGA)
g++ -std=c++17 -O2 -I src -o chartdump tools/chartdump.cpp src/bms.cpp src/encoding.cpp
./chartdump chart.bms

# simulate the automatic lane pass over a chart and report how many notes it fires
g++ -std=c++17 -O2 -I src -o autosim tools/autosim.cpp src/bms.cpp src/encoding.cpp
./autosim chart.bms

# decode a keysound the way the player does and report its length
g++ -std=c++17 -O2 -I src -I vendor -o oggdump tools/oggdump.cpp src/wav.cpp vendor/stb_vorbis.c
./oggdump kick.ogg
`

## Result screen

![Result](docs/screenshots/result.jpg)

## Third party

* [SDL2](https://libsdl.org) — windowing, input and the audio device
* [stb_image / stb_vorbis](https://github.com/nothings/stb) — PNG/JPEG/BMP/TGA and OGG
* [pl_mpeg](https://github.com/phoboslab/pl_mpeg) — MPEG-1 video
* Noto Sans CJK is rasterised offline into `romfs/font16.bin`; the font file
  itself is not redistributed. The atlas is generated by
  `tools/gen_font_atlas.py`, and the font is under the SIL Open Font License
  (`romfs/OFL.txt`).

## Licence

Source is provided as-is for personal use. Bundled artwork belongs to its author;
the third party libraries keep their own licences.
