#!/usr/bin/env python3
"""Generates the bundled default skin (placeholder art, safe to overwrite).

Sizes follow the layout sketch:
  scratch 72 px, key column 44 px, 7 keys + scratch = 380 px wide,
  lanes 0..550, judge line at 550, HUD strip below.

    python tools/gen_default_skin.py skins/default
"""
import math
import pathlib
import sys

from PIL import Image, ImageDraw, ImageFont

W_FIELD = 72 + 7 * 44  # 380
H_LANE = 550


def font(size):
    for name in ("arialbd.ttf", "segoeuib.ttf", "DejaVuSans-Bold.ttf"):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            continue
    return ImageFont.load_default()


def vgrad(size, top, bottom):
    w, h = size
    img = Image.new("RGBA", size, (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    for y in range(h):
        t = y / max(h - 1, 1)
        d.line([(0, y), (w, y)],
               fill=(int(top[0] + (bottom[0] - top[0]) * t),
                     int(top[1] + (bottom[1] - top[1]) * t),
                     int(top[2] + (bottom[2] - top[2]) * t),
                     int(top[3] + (bottom[3] - top[3]) * t)))
    return img


def rounded(size, fill, outline=None, radius=6, width=2):
    img = Image.new("RGBA", size, (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, size[0] - 1, size[1] - 1], radius=radius, fill=fill,
                        outline=outline, width=width)
    return img


def main():
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "skins/default")
    out.mkdir(parents=True, exist_ok=True)

    # --- panel: the whole field, very dark so notes pop ---------------------
    panel = vgrad((W_FIELD, H_LANE), (18, 20, 30, 255), (10, 12, 18, 255))
    d = ImageDraw.Draw(panel)
    d.rectangle([0, 0, W_FIELD - 1, H_LANE - 1], outline=(46, 56, 86, 255), width=2)
    panel.save(out / "panel.png")

    # --- key lane: 44 px column, subtle gradient + edge highlight ----------
    lane = vgrad((44, H_LANE), (26, 30, 44, 255), (18, 21, 32, 255))
    d = ImageDraw.Draw(lane)
    d.line([(0, 0), (0, H_LANE)], fill=(52, 64, 100, 255), width=1)
    d.line([(43, 0), (43, H_LANE)], fill=(40, 48, 76, 255), width=1)
    lane.save(out / "lane.png")

    # --- scratch lane: wider, warmer --------------------------------------
    scratch = vgrad((72, H_LANE), (44, 26, 30, 255), (28, 18, 22, 255))
    d = ImageDraw.Draw(scratch)
    d.line([(0, 0), (0, H_LANE)], fill=(120, 60, 60, 255), width=2)
    d.line([(71, 0), (71, H_LANE)], fill=(90, 46, 46, 255), width=2)
    scratch.save(out / "lane_scratch.png")

    # --- notes -------------------------------------------------------------
    for name, size, color, edge in (("note.png", (36, 20), (90, 210, 255, 255), (200, 240, 255, 255)),
                                    ("note_scratch.png", (64, 20), (255, 150, 130, 255), (255, 220, 200, 255))):
        img = rounded(size, color, edge, radius=6, width=2)
        img.save(out / name)

    # --- note glow: soft radial -------------------------------------------
    gw, gh = 96, 64
    glow = Image.new("RGBA", (gw, gh), (0, 0, 0, 0))
    px = glow.load()
    for y in range(gh):
        for x in range(gw):
            dx = (x - gw / 2) / (gw / 2)
            dy = (y - gh / 2) / (gh / 2)
            r = math.sqrt(dx * dx + dy * dy)
            a = max(0.0, 1.0 - r)
            px[x, y] = (120, 200, 255, int(150 * a * a))
    glow.save(out / "note_glow.png")

    # --- lane beam: vertical glow, bright at the judge line ---------------
    beam = Image.new("RGBA", (72, H_LANE), (0, 0, 0, 0))
    px = beam.load()
    for y in range(H_LANE):
        t = y / (H_LANE - 1)
        a = int(120 * (t ** 2))
        for x in range(72):
            dx = abs(x - 35.5) / 36.0
            px[x, y] = (120, 200, 255, int(a * max(0.0, 1.0 - dx)))
    beam.save(out / "beam.png")

    # --- explosion: 8 frames of a ring burst ------------------------------
    frames, size = 8, 96
    sheet = Image.new("RGBA", (frames * size, size), (0, 0, 0, 0))
    for f in range(frames):
        img = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        t = f / (frames - 1)
        radius = 8 + 34 * t
        alpha = int(230 * (1.0 - t) ** 1.5)
        d.ellipse([size / 2 - radius, size / 2 - radius, size / 2 + radius, size / 2 + radius],
                  outline=(180, 235, 255, alpha), width=max(1, int(6 * (1 - t))))
        d.ellipse([size / 2 - radius * 0.45, size / 2 - radius * 0.45,
                   size / 2 + radius * 0.45, size / 2 + radius * 0.45],
                  fill=(255, 255, 255, int(alpha * 0.5)))
        sheet.paste(img, (f * size, 0), img)
    sheet.save(out / "explosion.png")

    # --- judge text: PGREAT GREAT GOOD BAD POOR ---------------------------
    labels = [("PGREAT", (120, 220, 255)), ("GREAT", (150, 255, 170)),
              ("GOOD", (255, 230, 140)), ("BAD", (255, 160, 120)), ("POOR", (255, 120, 120))]
    fw, fh = 240, 64
    sheet = Image.new("RGBA", (fw * len(labels), fh), (0, 0, 0, 0))
    d = ImageDraw.Draw(sheet)
    f = font(38)
    for i, (text, color) in enumerate(labels):
        w = d.textlength(text, font=f)
        d.text((i * fw + (fw - w) / 2, 10), text, font=f, fill=color + (255,))
    sheet.save(out / "judge.png")

    # --- combo digits ------------------------------------------------------
    cw, ch = 36, 56
    sheet = Image.new("RGBA", (cw * 10, ch), (0, 0, 0, 0))
    d = ImageDraw.Draw(sheet)
    f = font(46)
    for digit in range(10):
        text = str(digit)
        w = d.textlength(text, font=f)
        d.text((digit * cw + (cw - w) / 2, 2), text, font=f, fill=(255, 240, 170, 255))
    sheet.save(out / "combo.png")

    print("wrote", out)


if __name__ == "__main__":
    main()
