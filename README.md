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
- 字体是 **Noto Sans CJK 的位图图集**(42675 字形,16×16,1.34 MB),
  覆盖 ASCII、Latin 扩展、希腊、西里尔、标点/符号、假名、CJK 基本区与扩展 A、谚文;
  图集之外的字符显示成空心方框;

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
| `src/encoding.cpp/.h` | 文本编码归一化:BOM 识别、UTF-16 解码、UTF-8 校验、CP932(Shift-JIS)转 UTF-8 |
| `src/cp932.inc` | 由 `tools/gen_cp932.py` 生成的 9667 条 Shift-JIS → Unicode 映射表 |
| `tests/parser_tests.cpp` | 41 项主机测试(时间轴、BPM 变化、变拍、轨道映射、BGM 不计分、RANDOM、WAV 表、编码转换、Shift-JIS 文件) |
| `src/font.cpp/.h` | 图集字体渲染:1bpp 图集 + 码点二分查表 + SDL 纹理 |
| `src/font_index.inc` | 生成的码点 → 图集槽位索引(42675 项) |
| `romfs/font16.bin` | 生成的位图图集(1.34 MB)与 `OFL.txt` |
| `tools/gen_font_atlas.py` | 从 Noto Sans CJK 生成图集与索引 |
| `src/main.cpp` | SDL 应用:扫描、列表、信息页 |
| `tools/stub/SDL2/SDL.h` | 只用于主机侧语法检查(`g++ -fsyntax-only -I tools/stub`) |

主机侧自检:

```bash
g++ -std=c++17 -O1 -Wall -Wextra -Werror src/bms.cpp src/encoding.cpp tests/parser_tests.cpp -o /tmp/pt && /tmp/pt
g++ -fsyntax-only -std=c++17 -Wall -Wextra -I tools/stub -I src src/main.cpp src/font.cpp
```

## 文本编码

BMS 文件编码很杂,现在统一在解析层归一化成 UTF-8:

| 输入 | 处理 |
|---|---|
| UTF-8(带/不带 BOM) | 直接使用,BOM 去掉 |
| UTF-16 LE / BE(带 BOM) | 解码成 UTF-8(含代理对) |
| Shift-JIS / CP932 | 用 `src/cp932.inc` 的 9667 条映射表转 UTF-8 |
| 无法识别的字节 | 替换成 U+FFFD |

## 已知限制(先记下来,别当 bug)

- 字体是 **Noto Sans CJK 的位图图集**(42675 字形,16×16,1.34 MB),
  覆盖 ASCII、Latin 扩展、希腊、西里尔、标点/符号、假名、CJK 基本区与扩展 A、谚文;
  图集之外的字符显示成空心方框;
- `#STOP`、BGA、`#LNTYPE`、`#BASE 62` 之外的扩展命令尚未实现;
- 2P / DP 不支持;
- 判定与音频在 M2/M3。

### 字体实现

BMS 标题里中日韩俄德混排,自绘字形追不上,所以用的是**离屏栅格化的位图图集**:

1. `tools/gen_font_atlas.py` 用 Pillow 读 `NotoSansCJK-Regular.ttc`,
   把 42675 个码点渲染成 16×16 的 1bpp 图集(`romfs/font16.bin`,1.34 MB)
   和一张码点索引表(`src/font_index.inc`);
2. 运行时把图集分带上传成一张 ARGB 纹理(峰值临时缓冲约 1 MB),
   按码点二分查表,用 `SDL_RenderCopy` 绘制;
3. 字体许可是 SIL OFL 1.1,原文随图集一起放在 `romfs/OFL.txt`;
4. 想换字体或字重,改 `--font` / `--face` 重新生成即可。