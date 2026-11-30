# 皮肤规范（bms-nx）

一套皮肤 = 一个目录：

```
sdmc:/switch/bms-nx/skins/<皮肤名>/
  skin.ini
  *.png
```

游戏启动时读 `sdmc:/switch/bms-nx/skin.txt`（内容为皮肤名）决定用哪套；没有就用内置程序化绘制。
所有贴图**可缺省**：缺哪张，那个元素就退回程序化绘制，不会崩。

坐标系统一为 **1280×720**（Switch 掌机原生分辨率），可以按 2 倍画再缩半。

---

## skin.ini

```ini
[meta]
name = My Skin
author = your name

[layout]
; 游玩面板位置：left / center / right
playfield = center
; 单轨宽度与轨道间距（像素）
lane_width = 78
lane_gap = 0
; 面板矩形（不写则按轨道自动计算）
panel_x = 0
panel_y = 72
panel_w = 624
panel_h = 568
; 轨道区域的 y 与高度，判定线 y
lane_y = 72
lane_h = 568
judge_y = 640

[textures]
; 以下全部相对于皮肤目录
panel = panel.png
lane = lane.png
lane_scratch = lane_scratch.png
note = note.png
note_scratch = note_scratch.png
note_glow = note_glow.png
beam = beam.png
explosion = explosion.png
judge = judge.png
combo = combo.png
```

---

## 各元素要求

### 1. 面板 `panel.png`
整块游玩背景（含装饰）。尺寸建议 = `panel_w × panel_h`，会被拉伸到该矩形。
若你的面板是**整屏**背景，就把 `panel_x/y/w/h` 写成 `0,0,1280,720`，轨道会叠在上面。

### 2. 轨道 `lane.png`
**单条轨道**的纵向贴图，宽度 = `lane_width`，高度 = `lane_h`，游戏会**纵向平铺**绘制 7 条 + 皿。
- 想每条轨道不同，可用 `lane_1.png` … `lane_7.png`（同名规则见下）。
- 皿用 `lane_scratch.png`（单独一张，宽度同样 `lane_width`）。

### 3. Note `note.png`
**单个 note**，宽度建议 `lane_width - 14`，高度 18–24。会被横向居中放到轨道里。
- 皿的 note 用 `note_scratch.png`。
- 想按轨道区分颜色，提供 `note_1.png` … `note_7.png`；找不到就用 `note.png` 调色。

### 4. EZ2 辅助线 `note_glow.png`
这**不是** note 的辉光，而是 **EZ2 风格的辅助线**：画在 note 下层、横跨轨道的细线。

- 默认**关闭**，在**选歌界面按 Y** 开启（`ASSIST LINE (EZ2): ON/OFF`）；
- 只在开关打开时绘制，所以没画这张图也不影响；
- 尺寸建议横向撑满轨道宽、高度小（它会按 note 尺寸的 2×3 倍拉伸并中心对齐，画成细线即可）。

### 5. 轨道光柱 `beam*.png`
note 命中瞬间该轨道亮起的光柱，宽 = 轨道宽，高 = `lane_h`，按透明度渐隐（约 180 ms）。

**命名规则**（与 note 相同，白键 / 黑键复用）：

| 文件 | 用于 |
|---|---|
| `beam_0.png` | **皿**（专用，优先级最高） |
| `beam_1/3/5/7.png` | 白键 |
| `beam_2/4/6.png` | 黑键 |
| `beam.png` | 通用回退 |

缺哪个轨道就用**同奇偶**里第一个存在的贴图；只画 `beam_1.png`（白）和
`beam_2.png`（黑）加 `beam_0.png`（皿）就能覆盖全部 8 轨。

### 6. 爆炸光效 `explosion.png`
命中特效**逐帧横向排列**的一行（sprite sheet）：

```
[ 帧0 ][ 帧1 ][ 帧2 ] … [ 帧n ]
```

在 `skin.ini` 里写：

```ini
explosion_frames = 16
explosion_frame_ms = 28
explosion_size = 128,136
```

实际默认皮肤就是这么做的：**16 帧横排，每帧 128×136**，整张 2048×136。
导出的序列图通常是**黑底不透明**的，游戏不会替你抠黑——生成 alpha 时按亮度处理
（黑→透明、亮的中心保留白色高光），否则命中特效会带一个黑方块。

本版这两项写死在 `[layout]`？不——放在 `[textures]` 之外的 `[play]` 段也行，两种都能读。
帧尺寸 = 图片宽 / 帧数。

### 7. 判定字体：5 张单图（推荐）或整张 `judge.png`

**方式 A —— 单图（推荐，好画好改）**

```
judge_pgreat.png
judge_great.png
judge_good.png
judge_bad.png
judge_poor.png
```

也接受 `judge_0.png` … `judge_4.png` 的数字命名。**有这个就不读整张图**。
尺寸随意，实际绘制由 `judge_size = 宽,高` 决定（默认 240,64）。

**方式 B —— 整张 sprite sheet**

```
[ PGREAT ][ GREAT ][ GOOD ][ BAD ][ POOR ]
```

```ini
judge_frames = 5
```

单图优先；单图缺失时才回退到 `judge.png` 的对应帧。

显示位置：以判定线为中心，`judge_y - 260` 附近，居中或按 `[layout]` 的 `judge_text_y` 覆盖。

### 判定风格 `judge_style`

```ini
[layout]
judge_style = iidx   ; 或 ez2
```

**`ez2`**（EZ2DJ / EZ2AC 风格）

- 判定字画在**轨道上、判定线上方一点**（`judge_y - 96`）；
- combo 画在**轨道内靠近顶部**（`lane_y + 24`），居中；
- 两者每次判定都会**缩放跳动**（约 260 ms 内从 1.3 倍回落到 1.0）。

**`iidx`**（beatmania IIDX 风格）

- 判定字**固定位置**（`judge_text_y`），不跳动；
- combo 固定在**判定字右侧**；
- 每次判定**颜色闪白**（160 ms 内从白色回落到本色）；
- 打出 PGREAT 时判定字**彩虹循环**（约 900 ms）。

### 5key 遮挡板 `lane_cover.png`

`layout = 5` 时只画皿 + 5 键，剩下的宽度用这张图盖住（可选）：

```ini
[textures]
lane_cover = lane_cover.png
```

不提供就留空。画的时候宽度按 **2 条键轨（88px）**、高度 `lane_h` 来。

### 尺寸与层序的其它键

```ini
[layout]
judge_size = 240,64      ; 判定字绘制尺寸
combo_size = 36,56       ; combo 单个数字尺寸
explosion_size = 96,96   ; 爆炸单帧尺寸
lane_gap = 2             ; 轨道之间的缝
lane_inset = 0           ; 轨道左右内缩（露出背后的 panel）
panel_layer = back       ; back = 面板在轨道下，front = 盖在轨道上
```

### 8. Combo 数字：10 张单图（推荐）或整张 `combo.png`

**方式 A —— 单图（推荐）**

```
combo_0.png  combo_1.png  …  combo_9.png
```

有单图就不读整张图；尺寸由 `combo_size = 宽,高` 决定（默认 36,56）。

**方式 B —— 整张 sprite sheet**

10 个数字横向排列（0–9）：

```ini
combo_frames = 10
```

单图优先，缺失的数字才回退到 sheet 的对应格。
**10 个数字横向排列**（0–9），每个宽度 = 图片宽 / 10。

```ini
combo_frames = 10
```

显示位置左上角，默认 `(24, 150)`，可用 `combo_x` / `combo_y` 覆盖。

---

## 备用贴图命名规则

同一元素想按轨道细分时，按这个顺序查找，先找到先用：

```
note_<lane>.png → note.png
lane_<lane>.png → lane.png
```

`<lane>` 取 `0`（皿）…`7`。

---

## 还需要你决定的两件事

1. **比例示意**：你说会画图说明三档面板位置的比例，我先把 `playfield = left|center|right` 做成：
   - `left`：面板左对齐，右侧留出 HUD 区；
   - `center`：居中；
   - `right`：右对齐。
   具体左右留白等你图出来我再调 `panel_x` 预设。
2. **判定字体是图片还是字体文件**：我用"图片 sprite sheet"（你画一张 5 连的），
   比 TTF 更好控制美术效果；如果你更想用 ttf + 描边，我可以改成那种。

---

## 尚未接入的界面（下一步）

你列的里面，这些还没做，先列出来让你知道进度：

| 界面 | 状态 |
|---|---|
| 游玩（面板/轨道/note/光效/爆炸/光柱/判定/combo） | **本版接入** |
| 皮肤选择界面 | 本版（列表 + 切换） |
| 键位设置界面 | 程序化绘制（后续可换皮） |
| 选歌界面 | 未接入 |
| 标题画面 | 未接入 |
| 结算界面 | 未接入 |

选歌/标题/结算的皮肤键名我会沿用同一套 `[textures]` 风格，等前三屏稳定后加。

---

## BGA 视频格式

机内解码器是 **MPEG-1**（pl_mpeg）。要求：

- **MPEG-1 视频**，推荐 **裸基本流**（文件以 `00 00 01 B3` 开头）——`tools/convert_bga.py` 现在就是这种输出；
- **MPEG-2** 会被检测并拒绝（日志 `is MPEG-2; only MPEG-1 is supported`），不会花屏；
- 旧格式（AVI/WMV/MP4）先用转换工具转成 `.mpg`，游戏会同名自动取用。
