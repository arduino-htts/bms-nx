#!/usr/bin/env python3
"""Rasterises Noto Sans CJK into a 1bpp bitmap atlas for the NRO.

Outputs (into --out-dir):
  font16.bin     packed atlas, C16 cells, row-major, 1 bit per pixel
  font_index.inc C++ table: sorted (codepoint << 16 | slot) u32 values
  font_meta.txt  cell size / columns / rows / glyph count, for the runtime

Why an atlas instead of shipping the font: Noto Sans CJK is an OpenType/CFF
collection (~100 MB). stb_truetype cannot read CFF outlines, and even if it
could, a 100 MB font in an NRO is absurd. Rasterising here turns it into ~1 MB.

    python tools/gen_font_atlas.py --font NotoSansCJK-Regular.ttc --face 0
"""
import argparse
import pathlib

from PIL import Image, ImageDraw, ImageFont

# Ranges that BMS titles actually use: Latin, Cyrillic, Greek, punctuation,
# kana, CJK unified ideographs, CJK compatibility, Hangul, fullwidth forms.
RANGES = [
    (0x0020, 0x007E),  # ASCII
    (0x00A0, 0x00FF),  # Latin-1
    (0x0100, 0x017F),  # Latin Extended-A
    (0x0180, 0x024F),  # Latin Extended-B
    (0x0370, 0x03FF),  # Greek
    (0x0400, 0x04FF),  # Cyrillic
    (0x2000, 0x206F),  # General punctuation
    (0x20A0, 0x20BF),  # Currency
    (0x2100, 0x214F),  # Letterlike
    (0x2190, 0x21FF),  # Arrows
    (0x2200, 0x22FF),  # Math
    (0x2460, 0x24FF),  # Enclosed alphanumerics
    (0x2500, 0x257F),  # Box drawing
    (0x25A0, 0x25FF),  # Geometric shapes
    (0x2600, 0x26FF),  # Miscellaneous symbols
    (0x2700, 0x27BF),  # Dingbats
    (0x3000, 0x303F),  # CJK punctuation
    (0x3040, 0x309F),  # Hiragana
    (0x30A0, 0x30FF),  # Katakana
    (0x31F0, 0x31FF),  # Katakana phonetic extensions
    (0x3200, 0x33FF),  # Enclosed CJK, compatibility
    (0x3400, 0x4DBF),  # CJK Extension A
    (0x4E00, 0x9FFF),  # CJK Unified Ideographs
    (0xAC00, 0xD7A3),  # Hangul syllables
    (0xF900, 0xFAFF),  # CJK compatibility ideographs
    (0xFE30, 0xFE4F),  # CJK compatibility forms
    (0xFF00, 0xFFEF),  # Fullwidth forms + halfwidth katakana
]


def codepoints():
    for lo, hi in RANGES:
        for cp in range(lo, hi + 1):
            yield cp


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--font", required=True)
    ap.add_argument("--face", type=int, default=0)
    ap.add_argument("--cell", type=int, default=16)
    ap.add_argument("--bits", type=int, default=4, choices=(1, 4),
                    help="1 keeps the old bilevel atlas, 4 stores 16 levels of coverage")
    ap.add_argument("--out-dir", default="romfs")
    args = ap.parse_args()

    cell = args.cell
    columns = 256
    bits = args.bits
    # Rendering at 4x and downscaling with a good filter is what removes the
    # stair-stepped edges a 1bpp atlas shows once it is scaled up on screen.
    supersample = 4 if bits > 1 else 1
    # One pixel of padding on every side: without it, linear filtering samples the
    # neighbouring cell and CJK glyphs show a sliver of the next character.
    pad = 1
    font = ImageFont.truetype(args.font, size=(cell - 1 - pad * 2) * supersample, index=args.face)
    # Ascender line offset, measured on the 1x font and then scaled, so a glyph
    # sits at exactly the same height in its cell as it always did.
    ref = ImageFont.truetype(args.font, size=cell - 1 - pad * 2, index=args.face)
    ref_ascent, _ = ref.getmetrics()
    baseline1 = min(ref_ascent, cell - 1 - pad * 2)
    ascent, descent = font.getmetrics()
    baseline = min(ascent, (cell - 1) * supersample)
    draw_offset = baseline1 * supersample - ascent

    glyphs = []
    for cp in codepoints():
        # Noto CJK returns a notdef box for missing glyphs; skip those so the
        # runtime can fall back to '?' deliberately.
        mask = font.getmask(chr(cp))
        if mask.size[0] == 0 and mask.size[1] == 0:
            continue
        glyphs.append(cp)

    rows = (len(glyphs) + columns - 1) // columns
    mode = "1" if bits == 1 else "L"
    atlas = Image.new(mode, (columns * cell, rows * cell), 0)
    draw = ImageDraw.Draw(atlas)
    big = None
    if supersample > 1:
        big = Image.new("L", (columns * cell * supersample, rows * cell * supersample), 0)
        big_draw = ImageDraw.Draw(big)
        for slot, cp in enumerate(glyphs):
            x = ((slot % columns) * cell + pad) * supersample
            y = (slot // columns) * cell * supersample
            big_draw.text((x, y + draw_offset), chr(cp), font=font, fill=255)
        atlas = big.resize((columns * cell, rows * cell), Image.LANCZOS)
        draw = ImageDraw.Draw(atlas)
    else:
        for slot, cp in enumerate(glyphs):
            x = (slot % columns) * cell + pad
            y = (slot // columns) * cell
            draw.text((x, y + draw_offset), chr(cp), font=font, fill=1)

    out = pathlib.Path(args.out_dir)
    out.mkdir(parents=True, exist_ok=True)
    atlas.save(out / "font16.bin", "PNG")  # placeholder, replaced below

    # Packed rows, MSB first, which is what the runtime uploads.
    data = bytearray()
    px = atlas.load()
    if bits == 1:
        for y in range(atlas.height):
            acc = 0
            nbits = 0
            for x in range(atlas.width):
                acc = (acc << 1) | (1 if px[x, y] else 0)
                nbits += 1
                if nbits == 8:
                    data.append(acc)
                    acc = 0
                    nbits = 0
            if nbits:
                data.append(acc << (8 - nbits))
    else:
        for y in range(atlas.height):
            row = bytearray()
            hi = 0
            for x in range(atlas.width):
                level = (px[x, y] * 15 + 127) // 255  # 0..15 coverage
                if x % 2 == 0:
                    hi = level << 4
                else:
                    row.append(hi | level)
            if atlas.width % 2:
                row.append(hi)
            data.extend(row)
    (out / "font16.bin").write_bytes(bytes(data))

    entries = sorted((cp << 16) | slot for slot, cp in enumerate(glyphs))
    lines = ["// Generated by tools/gen_font_atlas.py - do not edit by hand.",
             "#pragma once", "#include <cstdint>", "",
             f"constexpr int kFontCell = {cell};",
             f"constexpr int kFontColumns = {columns};",
             f"constexpr int kFontRows = {rows};",
             f"constexpr int kFontGlyphCount = {len(glyphs)};",
             f"constexpr int kFontBpp = {bits};",
             f"constexpr int kFontAtlasBytes = {len(data)};",
             f"constexpr uint32_t kFontIndex[{len(entries)}] = {{"]
    row = "   "
    for i, e in enumerate(entries):
        row += f" 0x{e:08X}u,"
        if (i + 1) % 6 == 0:
            lines.append(row)
            row = "   "
    if row.strip():
        lines.append(row)
    lines.append("};")
    lines.append("")
    (out / "font_index.inc").write_text("\n".join(lines), encoding="utf-8", newline="\n")
    (out / "font_meta.txt").write_text(
        f"cell={cell}\ncolumns={columns}\nrows={rows}\nglyphs={len(glyphs)}\nbytes={len(data)}\nfont={args.font}\nface={args.face}\n",
        encoding="utf-8", newline="\n")
    print(f"atlas {columns * cell}x{rows * cell}, {len(glyphs)} glyphs, {len(data)} bytes")


if __name__ == "__main__":
    main()
