#!/usr/bin/env python3
"""Composes a 1280x720 preview of a skin, so art can be checked on a PC.

Mirrors the in-game field math: scratch column + seven key columns starting at
the playfield margin, judge line at judge_y, notes falling with px-per-ms 0.42.

    python tools/preview_skin.py skins/default preview.png
    python tools/preview_skin.py skins/default preview.png --notes 12 --judge 1
"""
import argparse
import configparser
import pathlib
import sys

from PIL import Image, ImageDraw

SCREEN = (1280, 720)
PPM = 0.42  # pixels per millisecond, must match main.cpp


def load_ini(skin_dir):
    cfg = configparser.ConfigParser()
    # Keep case, allow ';' comments.
    cfg = configparser.ConfigParser(inline_comment_prefixes=(";", "#"))
    cfg.optionxform = str
    cfg.read(skin_dir / "skin.ini", encoding="utf-8")
    return cfg


def get(cfg, section, key, fallback):
    try:
        return cfg.get(section, key)
    except Exception:
        return fallback


def get_int(cfg, section, key, fallback):
    try:
        return cfg.getint(section, key)
    except Exception:
        return fallback


def open_png(path):
    try:
        return Image.open(path).convert("RGBA")
    except Exception:
        return None


def load_notes(skin_dir):
    """White keys (1,3,5,7) and black keys (2,4,6) reuse whatever art exists."""
    notes = [None] * 8
    notes[0] = open_png(skin_dir / "note_scratch.png") or open_png(skin_dir / "note.png")
    for lane in range(1, 8):
        notes[lane] = open_png(skin_dir / f"note_{lane}.png")
    generic = open_png(skin_dir / "note.png")
    white = next((notes[l] for l in (1, 3, 5, 7) if notes[l]), generic)
    black = next((notes[l] for l in (2, 4, 6) if notes[l]), generic)
    for lane in range(1, 8):
        if not notes[lane]:
            notes[lane] = white if lane % 2 == 1 else black
    for lane in range(8):
        if not notes[lane]:
            notes[lane] = generic
    return notes


def per_lane(skin_dir, base, lane):
    if lane == 0:
        img = open_png(skin_dir / f"{base}_scratch.png")
        if img:
            return img
    img = open_png(skin_dir / f"{base}_{lane}.png")
    if img:
        return img
    return open_png(skin_dir / f"{base}.png")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("skin", type=pathlib.Path)
    ap.add_argument("out", type=pathlib.Path)
    ap.add_argument("--notes", type=int, default=8, help="notes drawn per key lane")
    ap.add_argument("--judge", type=int, default=0, help="judge frame to draw (0-4 block)")
    ap.add_argument("--assist", action="store_true", help="draw the EZ2 assist line")
    args = ap.parse_args()

    cfg = load_ini(args.skin)
    lane_w = get_int(cfg, "layout", "lane_width", 44)
    scratch_w = get_int(cfg, "layout", "scratch_width", 72)
    lane_y = get_int(cfg, "layout", "lane_y", 0)
    lane_h = get_int(cfg, "layout", "lane_h", 550)
    judge_y = get_int(cfg, "layout", "judge_y", 550)
    judge_text_y = get_int(cfg, "layout", "judge_text_y", 300)
    combo_x = get_int(cfg, "layout", "combo_x", 24)
    combo_y = get_int(cfg, "layout", "combo_y", 600)
    judge_style = get(cfg, "layout", "judge_style", "iidx")
    ez2_combo_dy = get_int(cfg, "layout", "ez2_combo_dy", 80)
    iidx_combo_gap = get_int(cfg, "layout", "iidx_combo_gap", 0)
    panel_layer = get(cfg, "layout", "panel_layer", "back")
    lane_inset = get_int(cfg, "layout", "lane_inset", 0)
    lane_gap = get_int(cfg, "layout", "lane_gap", 2)

    def size_pair(key, dw, dh):
        try:
            parts = cfg.get("layout", key).replace(" ", "").split(",")
            return int(parts[0]), int(parts[1])
        except Exception:
            return dw, dh

    judge_w, judge_h = size_pair("judge_size", 240, 64)
    combo_w, combo_h = size_pair("combo_size", 36, 56)
    explosion_w, explosion_h = size_pair("explosion_size", 96, 96)
    playfield = get(cfg, "layout", "playfield", "center")

    field_w = scratch_w + 7 * lane_w
    margin = 20
    left = {"left": margin, "center": (SCREEN[0] - field_w) // 2,
            "right": SCREEN[0] - field_w - margin}.get(playfield, (SCREEN[0] - field_w) // 2)

    def lane_x(slot):
        return left if slot == 0 else left + scratch_w + (slot - 1) * lane_w

    def lane_width(slot):
        return scratch_w if slot == 0 else lane_w

    canvas = Image.new("RGBA", SCREEN, (8, 10, 18, 255))

    # HUD strip under the judge line
    d = ImageDraw.Draw(canvas)
    d.rectangle([0, judge_y + 8, SCREEN[0], SCREEN[1]], fill=(10, 12, 20, 255))

    panel = open_png(args.skin / "panel.png")
    panel_rect = None
    try:
        raw = cfg.get("layout", "panel_rect").replace(" ", "").split(",")
        if raw[0] == "field":
            panel_rect = (left, int(raw[1]), int(raw[2]), int(raw[3]))
        else:
            panel_rect = (int(raw[0]), int(raw[1]), int(raw[2]), int(raw[3]))
    except Exception:
        panel_rect = (left, lane_y, field_w, judge_y - lane_y)
    if panel:
        panel = panel.resize((panel_rect[2], panel_rect[3]), Image.LANCZOS)
        if panel_layer != "front":
            canvas.alpha_composite(panel, (panel_rect[0], panel_rect[1]))

    for slot in range(8):
        x = lane_x(slot)
        w = lane_width(slot)
        lane = per_lane(args.skin, "lane", slot)
        if lane:
            iw = max(1, w - lane_gap - 2 * lane_inset)
            lane = lane.resize((iw, lane_h), Image.LANCZOS)
            canvas.alpha_composite(lane, (x + lane_inset, lane_y))

    if panel and panel_layer == "front":
        canvas.alpha_composite(panel, (panel_rect[0], panel_rect[1]))

    # Judge line
    d.rectangle([left, judge_y - 2, left + field_w, judge_y + 2], fill=(255, 90, 120, 255))

    glow = open_png(args.skin / "note_glow.png")
    notes = load_notes(args.skin)
    for slot in range(8):
        note = notes[slot]
        if not note:
            continue
        x = lane_x(slot)
        w = lane_width(slot) - 8
        h = note.height
        nx = x + (lane_width(slot) - w) // 2
        for i in range(args.notes):
            y = judge_y - 40 - i * 62
            if y < lane_y:
                break
            if glow and args.assist:
                g = glow.resize((w * 2, h * 3), Image.LANCZOS)
                canvas.alpha_composite(g, (nx - w // 2, y - h))
            scaled = note.resize((w, h), Image.LANCZOS)
            canvas.alpha_composite(scaled, (nx, y))

    center_x = left + field_w // 2
    # --judge picks the judgement: 0 PGREAT, 1 GREAT, 2 GOOD, 3 BAD, 4 POOR.
    judge_names = ["pgreat", "great", "good", "bad", "poor"]
    idx = min(max(args.judge, 0), 4)
    single = open_png(args.skin / f"judge_{judge_names[idx]}.png") or open_png(
        args.skin / f"judge_{idx}.png")
    if single is None:
        # Fall back to the first individual image that exists, then to the sheet.
        for i, name in enumerate(judge_names):
            single = open_png(args.skin / f"judge_{name}.png") or open_png(
                args.skin / f"judge_{i}.png")
            if single:
                break
    if single is None:
        sheet = open_png(args.skin / "judge.png")
        if sheet:
            frames = get_int(cfg, "textures", "judge_frames", 5)
            fw = sheet.width // max(frames, 1)
            single = sheet.crop((idx * fw, 0, (idx + 1) * fw, sheet.height))
    judge = single
    if judge and args.judge >= 0:
        frame = judge.resize((judge_w, judge_h), Image.LANCZOS)
        jy = (judge_y - 96) if judge_style == "ez2" else judge_text_y
        canvas.alpha_composite(frame, (center_x - judge_w // 2, jy))

    digits_single = [open_png(args.skin / f"combo_{d}.png") for d in range(10)]
    combo = open_png(args.skin / "combo.png")
    if any(digits_single) or combo:
        frames = get_int(cfg, "textures", "combo_frames", 10)
        fw = (combo.width // frames) if combo else 0
        if judge_style == "ez2":
            # On the lanes near the top of the playfield, centred.
            cx = center_x - (combo_w * 3) // 2
            cy = lane_y + ez2_combo_dy
        else:
            # To the right of the judgement text.
            cx = center_x + judge_w // 2 + iidx_combo_gap
            cy = judge_text_y + 4
        x = cx
        for digit in [1, 2, 3]:
            cell = digits_single[digit]
            if cell is None and combo:
                cell = combo.crop((digit * fw, 0, (digit + 1) * fw, combo.height))
            if cell is None:
                continue
            cell = cell.resize((combo_w, combo_h), Image.LANCZOS)
            canvas.alpha_composite(cell, (x, cy))
            x += combo_w

    # BGA area reserves the space the playfield does not use.
    if left + field_w + 40 < SCREEN[0]:
        d.rectangle([left + field_w + 8, 0, SCREEN[0] - 8, SCREEN[1] - 1],
                    outline=(60, 70, 100, 255), width=2)
        d.text((left + field_w + 24, 24), "BGA / STAGEFILE", fill=(90, 110, 150, 255))

    # Info bar under the judge line, same anchors as the game.
    d.text((left + 8, judge_y + 8), "SONG TITLE", fill=(235, 240, 255, 255))
    d.text((left + 8, judge_y + 30), "SUBTITLE", fill=(170, 190, 220, 255))
    d.text((left + field_w - 90, judge_y + 10), "Artist", fill=(150, 175, 210, 255))
    d.text((left + field_w - 90, judge_y + 30), "SubArtist", fill=(130, 150, 190, 255))
    d.text((left + 8, judge_y + 72), "SCORE 123456", fill=(120, 200, 240, 255))
    d.text((left + 8, judge_y + 90), "ACCURACY 99.00%", fill=(120, 200, 240, 255))
    d.text((left + field_w - 130, judge_y + 72), "PG 999 GR 0 GD 0", fill=(130, 160, 200, 255))
    d.text((left + field_w - 90, judge_y + 90), "1:23 / 2:10", fill=(130, 160, 200, 255))

    d.text((24, SCREEN[1] - 18), "PREVIEW  " + str(args.skin) + "   style=" + judge_style,
           fill=(150, 200, 230, 255))
    canvas.convert("RGB").save(args.out)
    print("wrote", args.out, canvas.size)


if __name__ == "__main__":
    main()
