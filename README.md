# bms-nx — Switch 上的 BMS 播放器(NRO)

目标:**在 Switch Lite 上能玩 BMS**,不做皮肤/LR2 兼容,不做 IR。曲库路径写死:

```
sdmc:/switch/bms-nx/BMS/          ← 图表放这里,支持子目录(最多 3 层)
```

桌面构建默认读 `./BMS`,也可以 `./bms-nx /path/to/BMS` 指定。

## 现在的状态

| 里程碑 | 内容 | 状态 |
|---|---|---|
| **M1** | 启动、扫描曲库、列表、图表信息页 | **实现完成**;解析器在主机上 33 项测试全过;NRO 由 CI 构建 |
| M2 | WAV keysound 播放 + 下落谱面渲染 | 未开始 |
| M3 | 判定 / 连击 / 分数 / 结算 | 未开始 |
| M4 | 选曲排序、难度表、暂停、成绩保存 | 未开始 |

技术栈(照 switch-hero 的已验证配方):

- **C++17 + SDL2**,devkitPro / CMake 交叉编译(`nx_create_nro`);
- 输入先用 SDL GameController;M2 换成 libnx 独立线程采样 + 时间戳(把 16.7 ms 的取整误差干掉);
- 音频 M2 用 SDL 音频回调(48 kHz / s16 / 立体声)+ 自己的工作线程混音,保持与 switch-hero 同样的结构;
- 字体是内置 5×7 位图,不依赖 SDL_ttf / romfs。

## 构建

### 1. CI(推荐,不需要装工具链)

推送到 GitHub → **Actions → build-bms-nx**,两个 job:

- `tests`:在 ubuntu runner 上编 BMS 解析器并跑测试;
- `nro`:在 `devkitpro/devkita64` 容器里编出 `bms-nx.nro`(Artifacts 下载)。

### 2. 本地 / Docker

```bash
# 有 devkitPro 的话
bash tools/build-switch.sh

# 或者直接用容器(和 CI 一样)
docker run --rm -v "$PWD:/work" -w /work devkitpro/devkita64:latest \
  bash -lc 'bash switch/bms-nx/tools/build-switch.sh'
```

产物:`switch/bms-nx/build-switch/bms-nx.nro`

> 注意:如果从仓库根目录跑,`build-switch.sh` 用的是它自己所在的项目根(`switch/bms-nx`)。

### 3. 桌面构建(调试 UI 用)

```bash
cmake -S . -B build-pc -DBMS_NX_DESKTOP=ON
cmake --build build-pc
./build-pc/bms-nx ./sample/BMS
```

## 安装到 SD 卡

```
sdmc:/switch/bms-nx/
  bms-nx.nro
  BMS/
    demo/
      demo.bms
      kick.wav
      snare.wav
      hat.wav
```

`sample/BMS/` 就是一个可直接拷进去的最小示例(自制的 3 个 keysound + 一段 4 小节的谱面)。

**用"覆盖游戏"的方式进 hbmenu(full-RAM)**,不要从相册进——M2 之后音频和纹理需要内存。

## 操作

| 按键 | 作用 |
|---|---|
| 十字键 上/下 | 移动选择 |
| A / Enter | 打开图表 |
| B / Esc | 返回 |
| Plus / Esc | 退出(列表页) |

## 代码结构

| 文件 | 内容 |
|---|---|
| `src/bms.cpp/.h` | BMS 解析(header、`#mmmcc` 数据、BPM 变化 `03`/`08`、变拍 `02`、`#RANDOM` 第一分支、WAV 表、Lane 映射),无 SDL 依赖 |
| `tests/parser_tests.cpp` | 33 项主机测试(时间轴、BPM 变化、变拍、轨道映射、BGM 不计分、RANDOM、WAV 表) |
| `src/font.cpp/.h` | 5×7 位图字体 |
| `src/main.cpp` | SDL 应用:扫描、列表、信息页 |
| `tools/stub/SDL2/SDL.h` | 只用于主机侧语法检查(`g++ -fsyntax-only -I tools/stub`) |

主机侧自检:

```bash
g++ -std=c++17 -O1 -Wall -Wextra src/bms.cpp tests/parser_tests.cpp -o /tmp/pt && /tmp/pt
g++ -fsyntax-only -std=c++17 -Wall -Wextra -I tools/stub -I src src/main.cpp src/font.cpp
```

## 已知限制(先记下来,别当 bug)

- 字体是内置 5×7 位图:ASCII 全支持,另外认得 BMS 标题里常见的符号(★☆♪♫♥♡・〜～→←×÷…);
  **汉字/假名仍然显示成 `?`** —— 要显示日文需要打包一套 CJK 位图字体,可以下一步做;
- 谱面文本按 UTF-8 读取;Shift-JIS 编码的旧谱面需要先转码,否则标题会是乱码;
- `#STOP`、BGA、`#LNTYPE`、`#BASE 62` 之外的扩展命令尚未实现;
- 2P / DP 不支持;
- 判定与音频在 M2/M3。
