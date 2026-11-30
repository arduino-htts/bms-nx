#!/usr/bin/env python3
"""EXPERIMENTAL - pl_mpeg does not accept its output yet.

Wraps a raw MPEG-1 video elementary stream into an MPEG program stream.

BMS BGA files are often bare elementary streams (they start with the sequence
header 00 00 01 B3). pl_mpeg, the decoder used in game, demuxes program streams
only, so those files need a container. This adds pack and PES headers around the
existing data without re-encoding anything, so quality is untouched.

    python tools/remux_bga.py in.mpg out.mpg

For now use ffmpeg for a reliable remux (no re-encode, quality untouched):

    ffmpeg -i bga.mpg -c copy -f vob bga_ps.mpg

The remaining gap is the system header/PES layout pl_mpeg expects.
"""
import argparse
import pathlib
import struct
import sys

PACK = bytes.fromhex("000001ba4400040004010000 03f8")
CHUNK = 2000  # payload bytes per PES packet


def is_raw_es(data: bytes) -> bool:
    return data[:4] == b"\x00\x00\x01\xb3"


def is_program_stream(data: bytes) -> bool:
    return b"\x00\x00\x01\xba" in data[:4096]


def pts_bytes(pts: int) -> bytes:
    """MPEG-2 style PTS field (33 bits across five bytes)."""
    pts &= (1 << 33) - 1
    return bytes(
        [
            0x21 | ((pts >> 29) & 0x0E),
            (pts >> 22) & 0xFF,
            0x01 | ((pts >> 14) & 0xFE),
            (pts >> 7) & 0xFF,
            0x01 | ((pts << 1) & 0xFE),
        ]
    )


def wrap(data: bytes) -> bytes:
    out = bytearray()
    # pl_mpeg reads the system header to learn the stream layout, so emit one
    # before the first pack: marker, rate bound, one video stream.
    out += PACK
    out += bytes.fromhex('000001bb000c80b9e0e0e0e0e0e0e0e0e0e0')
    for offset in range(0, len(data), CHUNK):
        chunk = data[offset : offset + CHUNK]
        out += PACK
        # PES header: stream 0xE0, length, then '10' + PTS only.
        payload_len = len(chunk) + 8
        out += b"\x00\x00\x01\xe0" + struct.pack(">H", payload_len)
        # PTS in 90 kHz units; the decoder derives timing from the stream anyway.
        pts = (offset // CHUNK) * 3000
        out += b"\x80\x80\x05" + pts_bytes(pts)
        out += chunk
    out += b"\x00\x00\x01\xb9"  # end of sequence
    return bytes(out)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("source")
    ap.add_argument("dest", nargs="?")
    ap.add_argument("--in-place", action="store_true")
    ap.add_argument("--suffix", default="_ps")
    args = ap.parse_args()

    src = pathlib.Path(args.source)
    if src.is_dir():
        targets = sorted(src.rglob("*.mpg"))
    else:
        targets = [src]

    converted = 0
    for path in targets:
        data = path.read_bytes()
        if is_program_stream(data):
            print(f"skip {path.name}: already a program stream")
            continue
        if not is_raw_es(data):
            print(f"skip {path.name}: not an MPEG-1 elementary stream")
            continue
        if args.in_place:
            dest = path
        elif args.dest and len(targets) == 1:
            dest = pathlib.Path(args.dest)
        else:
            dest = path.with_name(path.stem + args.suffix + path.suffix)
        dest.write_bytes(wrap(data))
        print(f"wrote {dest.name} ({dest.stat().st_size // 1024} KB)")
        converted += 1
    print(f"converted {converted} file(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
