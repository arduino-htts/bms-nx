# bms-nx

[中文](README.zh-CN.md) | [English](README.md) | [日本語](README.ja.md) | **한국어**

Nintendo Switch에서 네이티브로 동작하는 BMS 플레이어입니다. C++17 + SDL2로 처음부터
작성한 NRO이며, 에뮬레이터도 안드로이드 레이어도 아닙니다. 실행하면 곧바로 곡 목록이 열리고
5K / 7K / 9K 채보를 키음, BGA, 스킨, 랭크가 있는 리절트 화면으로 즐길 수 있습니다.

![곡 선택](docs/screenshots/select_music.jpg)

## 기능

| | |
|---|---|
| **채보** | BMS / BME / BML, 5키·7키·9키(pop'n 방식). DP 채보는 제외됩니다 — 휴대기에서 10레인은 플레이할 수 없습니다. |
| **키음** | 48 kHz 스테레오로 맞춰 소프트웨어 믹싱(128 보이스). 누르면 소리가 나고, 판정이 틀려도 납니다. 같은 `#WAV`를 다시 치면 이전 소리가 끊깁니다. |
| **시간축** | BPM 변화, `#STOP` 정지, `SCROLL` / `SPEED` 속도 변화가 실제 채보 시계에 반영됩니다. |
| **BGA** | 정지 이미지, `#SWAP`, `pl_mpeg`로 디코딩한 생 MPEG-1 스트림을 레인 뒤에 전체 화면으로 표시합니다. BGA가 없는 채보는 내장 클립을 반복합니다. |
| **스킨** | 화면의 모든 요소가 PNG 폴더 + `skin.ini`로 정의됩니다: 레인, 노트, 빔, 판정 문자, 콤보, 폭발, 판정선, fade/fog 마스크, 패널, 메뉴, 리절트, 셔터, 효과음. |
| **라이브러리** | 폴더 하나 = 곡 하나, 안의 채보가 난이도입니다. 첫 스캔 후 `library.dat`에 캐시하고, 바뀐 파일만 다시 읽습니다. |
| **점수** | EX 스코어, 실시간 정확도, 최대 콤보, 판정 내역, AAA–F 랭크, 채보별 최고 기록(`scores.dat`). |

![모드 선택](docs/screenshots/mode_select.jpg)

## 조작

| 버튼 | 곡 선택 | 난이도 선택 | 플레이 중 |
|---|---|---|---|
| 십자키 위/아래 | 곡 이동 | 채보 이동 | — |
| 십자키 좌/우 | — | 속도 | — |
| A | 결정 | 시작 | — |
| B | — | 뒤로 | — |
| X | — | EFFECT 변경 | — |
| Y | — | AUTO 변경 | — |
| L / R | — | 게이지 / 이펙트 | — |
| + | 스킨 설정 | — | 곡 나가기 |
| − | 키 설정 | — | — |

난이도 화면 아래 다섯 칸이 옵션입니다.

* **SPEED** – 1.0× ~ 3.0×
* **AUTO** – `OFF`, `AUTO`(전부 자동, 채점 없음), `A-SCR`(스크래치만 자동, 그 노트는
  그려지지 않고 레인에 AUTO 세로쓰기), `7to5`(7키 채보를 5키 UI로, 6·7번 키 자동 연주),
  `5ONLY`(7to5에 스크래치까지 자동)
* **EFFECT** – `OFF`, `MIR`, `RAN`, `SRAN`, `FAD1/2/E`, `FOG1/2/3`
* **GAUGE** – `NM`, `EZ`, `HD`, `OFF`(죽지 않고 채점도 없음)
* **난이도 이름과 레벨**, 숫자는 `#DIFFICULTY`에 따라 색이 바뀝니다

![플레이 화면](docs/screenshots/play.jpg)

## 설치

1. `bms-nx.nro`를 `sdmc:/switch/bms-nx/bms-nx.nro`에 복사합니다.
2. 곡은 `sdmc:/switch/bms-nx/BMS/`에 **한 곡당 폴더 하나**로 넣습니다.
3. homebrew menu에서 실행합니다. 설치된 타이틀에서 R을 누른 채 실행하면 전체 메모리
   applet이 되어 폰트 아틀라스에 필요합니다.

첫 실행에서 폴더를 스캔하고 NRO 옆에 `library.dat`를 씁니다. 이후에는 캐시를 읽고
크기나 수정 시각이 바뀐 파일만 다시 읽습니다.

## 스킨

기본 스킨은 `sdmc:/switch/bms-nx/skins/default/`로 복사되고, 내장 버전이 바뀌면 갱신됩니다.
스킨은 `skin.ini`가 있는 폴더입니다. 전체 키 목록은
[`skins/default/skin.ini`](skins/default/skin.ini)를 참고하세요. 이미지가 없으면 코드가
그려 주므로 일부만 있어도 동작합니다.

정의할 수 있는 효과음(상대 경로, 모두 선택):

```ini
[sounds]
cursor = cursor.wav        ; 선택 이동
clear = clear.wav          ; 클리어
clear_loop = 0
fail = fail.wav            ; 게이지 소진
fail_loop = 0
gameover = gameover.wav    ; 중도 포기 시에도 재생
```

## 라이브러리 최적화

배포되는 채보는 대개 거대합니다(1280×720 BMP, 44 kHz 스테레오 WAV, DivX/WMV BGA).
릴리스마다 GUI 도구를 함께 넣어 두었습니다.

**[`dist/BmsOptimizer.exe`](dist/BmsOptimizer.exe)** — `BMS` 폴더를 고르면

* BGA 영상(AVI / WMV / MP4 / MOV / MKV / WEBM)을 MPEG-1로 변환합니다(비트레이트·폭 지정).
  이 플레이어가 디코딩할 수 있는 유일한 영상 형식입니다.
* BMP/TGA를 PNG로 바꾸고 너무 큰 이미지를 줄입니다.
* WAV 키음을 OGG로 변환합니다. 플레이어가 OGG를 우선 읽으므로 로딩이 빨라지고
  저장 공간도 줄어듭니다.

영상과 음성에는 FFmpeg가 필요합니다. `PATH` 또는 exe 옆의 `ffmpeg.exe`를 찾습니다.

## 빌드

```
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build build
```

NRO는 push마다 CI가 빌드합니다(`.github/workflows/build-nro.yml`).

실기 없이 돌리는 검사:

```
g++ -std=c++17 -O1 -Wall -Wextra -Werror -o tests/run \
    src/bms.cpp src/encoding.cpp src/wav.cpp src/keymap.cpp src/songdb.cpp \
    tests/parser_tests.cpp
./tests/run          # 113 항목
```

## 리절트 화면

![리절트](docs/screenshots/result.jpg)

## 서드파티

* [SDL2](https://libsdl.org) — 창, 입력, 오디오 장치
* [stb_image / stb_vorbis](https://github.com/nothings/stb) — PNG/JPEG/BMP/TGA 와 OGG
* [pl_mpeg](https://github.com/phoboslab/pl_mpeg) — MPEG-1 영상
* Noto Sans CJK는 오프라인에서 `romfs/font16.bin`으로 래스터화하며 폰트 파일 자체는
  배포하지 않습니다. 아틀라스는 `tools/gen_font_atlas.py`가 만들고 폰트는
  SIL Open Font License(`romfs/OFL.txt`)를 따릅니다.

## 라이선스

소스는 개인 사용을 위해 있는 그대로 제공됩니다. 동봉된 아트워크의 권리는 그 작성자에게
있으며, 서드파티 라이브러리는 각자의 라이선스를 따릅니다.
