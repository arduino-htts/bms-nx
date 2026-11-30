#!/usr/bin/env python3
"""One-click BGA video converter for bms-nx.

Converts the video formats the console cannot decode (AVI/WMV/MP4/...) into
MPEG-1 .mpg files next to the originals. bms-nx picks a same-stem .mpg up
automatically, so no .bms file needs editing.

No installation needed: if ffmpeg is missing it is downloaded once into the user
profile and reused afterwards.

    python tools/convert_bga.py "G:/BMS All-in"
    python tools/convert_bga.py "I:/BMS/Castor" --dry-run
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import zipfile

VIDEO_EXT = {".avi", ".wmv", ".mp4", ".webm", ".mov", ".mkv", ".divx"}
OUTPUT_EXT = ".mpg"

# A portable static build. Downloaded once, unpacked into the user profile.
FFMPEG_URL = (
    "https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/"
    "ffmpeg-master-latest-win64-gpl.zip"
)


def cache_dir() -> pathlib.Path:
    base = os.environ.get("LOCALAPPDATA") or os.environ.get("XDG_CACHE_HOME")
    root = pathlib.Path(base) if base else pathlib.Path.home() / ".cache"
    return root / "bms-nx" / "ffmpeg"


def find_local_ffmpeg() -> pathlib.Path | None:
    here = pathlib.Path(__file__).resolve().parent
    for candidate in (here / "bin" / "ffmpeg.exe", here / "bin" / "ffmpeg"):
        if candidate.exists():
            return candidate
    cached = cache_dir()
    if cached.exists():
        for found in cached.rglob("ffmpeg.exe" if os.name == "nt" else "ffmpeg"):
            return found
    return None


def download_ffmpeg() -> pathlib.Path | None:
    if os.name != "nt":
        print("ffmpeg not found. Install it with your package manager, then rerun.")
        return None
    target = cache_dir()
    target.mkdir(parents=True, exist_ok=True)
    archive = target / "ffmpeg.zip"
    if not archive.exists():
        print("Downloading ffmpeg once (about 80 MB) ...")
        try:
            import urllib.request

            with urllib.request.urlopen(FFMPEG_URL, timeout=120) as response, archive.open(
                "wb"
            ) as out:
                shutil.copyfileobj(response, out)
        except Exception as error:  # network is best effort
            print(f"download failed: {error}")
            print("Download ffmpeg manually and put ffmpeg.exe in tools/bin/.")
            return None
    print("Unpacking ffmpeg ...")
    try:
        with zipfile.ZipFile(archive) as zf:
            zf.extractall(target)
    except Exception as error:
        print(f"unpack failed: {error}")
        return None
    for found in target.rglob("ffmpeg.exe"):
        return found
    return None


def ensure_ffmpeg(allow_download: bool) -> pathlib.Path | None:
    found = find_local_ffmpeg()
    if found:
        return found
    on_path = shutil.which("ffmpeg")
    if on_path:
        return pathlib.Path(on_path)
    if not allow_download:
        return None
    return download_ffmpeg()


def convert(ffmpeg: pathlib.Path, src: pathlib.Path, quality: int, dry_run: bool,
            in_place: bool = False) -> bool:
    dest = src.with_suffix(OUTPUT_EXT)
    if dest.exists() and dest != src and dest.stat().st_mtime >= src.stat().st_mtime:
        print(f"skip   {src.name}: {dest.name} already up to date")
        return False
    print(f"{'would ' if dry_run else ''}convert {src.name} -> {dest.name}")
    if dry_run:
        return True
    # A .mpg input is re-encoded through a temporary file so the source survives
    # until the new encode is complete.
    out_path = dest.with_suffix(".tmp.mpg") if in_place else dest
    cmd = [
        str(ffmpeg), "-y", "-loglevel", "error",
        "-i", str(src),
        "-c:v", "mpeg1video",
        "-q:v", str(quality),
        "-pix_fmt", "yuv420p",
        "-vf", "scale=trunc(iw/16)*16:trunc(ih/16)*16",
        "-an",
        # Raw MPEG-1 elementary stream: the console's decoder reads this without
        # needing to demux a program stream.
        "-f", "mpeg1video",
        str(out_path),
    ]
    result = subprocess.run(cmd)
    if result.returncode != 0:
        print(f"  failed with code {result.returncode}")
        if out_path != dest and out_path.exists():
            out_path.unlink()
        return dest.exists()
    if out_path != dest:
        out_path.replace(dest)
    print(f"  wrote {dest.name} ({dest.stat().st_size // 1024} KB)")
    return True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("root", nargs="?", default=".", help="folder to scan (recursive)")
    ap.add_argument("--quality", type=int, default=4, help="mpeg1 qscale, 2 best .. 31")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--no-download", action="store_true", help="never fetch ffmpeg")
    ap.add_argument("--reencode", action="store_true",
                    help="also re-encode existing .mpg files (for MPEG-2 clips)")
    args = ap.parse_args()

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")

    root = pathlib.Path(args.root)
    if not root.exists():
        print(f"no such folder: {root}")
        return 2

    exts = set(VIDEO_EXT)
    if args.reencode:
        exts |= {".mpg", ".mpeg"}
    targets = [p for p in root.rglob("*") if p.suffix.lower() in exts]
    if not targets:
        print(f"no AVI/WMV/MP4 files under {root}")
        return 0
    print(f"found {len(targets)} video file(s)")

    ffmpeg = ensure_ffmpeg(not args.no_download and not args.dry_run)
    if ffmpeg is None and not args.dry_run:
        print("ffmpeg unavailable; nothing converted")
        return 2
    if ffmpeg:
        print(f"using ffmpeg: {ffmpeg}")

    converted = 0
    for src in targets:
        in_place = src.suffix.lower() in {".mpg", ".mpeg"}
        if convert(ffmpeg or pathlib.Path("ffmpeg"), src, args.quality, args.dry_run, in_place):
            converted += 1
    print(f"\n{converted} file(s) handled")
    return 0


if __name__ == "__main__":
    sys.exit(main())
