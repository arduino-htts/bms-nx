#!/usr/bin/env python3
"""Converts old BGA videos to MPEG-1 next to the original, for the console.

The Switch build decodes MPEG-1 only. BMS footage from the early 2000s is
DivX/Xvid (MPEG-4 ASP), WMV8 or VC-1, none of which a hand written decoder is
going to handle, so convert once on a PC with ffmpeg.

The game looks for a same-stem .mpg when a #BMP points at an .avi/.wmv/.mp4, so
neither the .bms file nor the #BMP lines have to be edited.

    python tools/convert_bga.py "G:/BMS All-in/BMFive"
    python tools/convert_bga.py "I:/BMS/Castor" --quality 5
    python tools/convert_bga.py folder --dry-run
"""
import argparse
import pathlib
import shutil
import subprocess
import sys

VIDEO_EXT = {".avi", ".wmv", ".mp4", ".webm", ".mov", ".mkv"}
OUTPUT_EXT = ".mpg"


def find_ffmpeg() -> str | None:
    return shutil.which("ffmpeg")


def convert(ffmpeg: str, src: pathlib.Path, quality: int, dry_run: bool) -> bool:
    dest = src.with_suffix(OUTPUT_EXT)
    if dest.exists() and dest.stat().st_mtime >= src.stat().st_mtime:
        print(f"skip  {src.name}: {dest.name} already newer")
        return False
    # MPEG-1 wants 4:2:0 and a resolution multiple of 16; -q:v maps to 2..31.
    cmd = [
        ffmpeg, "-y", "-loglevel", "error",
        "-i", str(src),
        "-c:v", "mpeg1video",
        "-q:v", str(quality),
        "-pix_fmt", "yuv420p",
        "-vf", "scale=trunc(iw/16)*16:trunc(ih/16)*16",
        "-an",
        str(dest),
    ]
    print(("would " if dry_run else "") + f"convert {src.name} -> {dest.name}")
    if dry_run:
        return True
    result = subprocess.run(cmd)
    if result.returncode != 0:
        print(f"  failed ({result.returncode})")
        return False
    print(f"  wrote {dest.name} ({dest.stat().st_size // 1024} KB)")
    return True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("root", help="folder to scan recursively")
    ap.add_argument("--quality", type=int, default=4, help="mpeg1 qscale, 2 (best) .. 31")
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    root = pathlib.Path(args.root)
    if not root.exists():
        print(f"no such folder: {root}")
        return 2

    ffmpeg = find_ffmpeg()
    if not ffmpeg and not args.dry_run:
        print("ffmpeg not found on PATH; install it or use --dry-run")
        return 2

    targets = [p for p in root.rglob("*") if p.suffix.lower() in VIDEO_EXT]
    if not targets:
        print("no AVI/WMV/MP4 files found")
        return 0
    print(f"{len(targets)} candidate file(s) under {root}")

    done = 0
    for src in targets:
        if convert(ffmpeg or "ffmpeg", src, args.quality, args.dry_run):
            done += 1
    print(f"\n{done} conversion(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
