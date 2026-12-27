#!/usr/bin/env python3
"""Generate original geometric placeholder PNGs; no game assets are used.

SPDX-License-Identifier: GPL-3.0-or-later
Adapted from the reference PortMaster tooling; see THIRD_PARTY_NOTICES.md.
"""

from __future__ import annotations

import argparse
import binascii
from pathlib import Path
import struct
import zlib


def chunk(kind: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", binascii.crc32(kind + data) & 0xFFFFFFFF)


def write_png(path: Path, width: int, height: int) -> None:
    """Write a deterministic RGB PNG containing only simple geometric shapes."""
    if width < 16 or height < 16:
        raise ValueError("placeholder dimensions must be at least 16x16")
    rows: list[bytes] = []
    for y in range(height):
        row = bytearray([0])  # PNG filter: None
        for x in range(width):
            red = 12 + 20 * x // max(1, width - 1)
            green = 24 + 24 * y // max(1, height - 1)
            blue = 48 + 35 * (x + y) // max(1, width + height - 2)
            if x % 40 == 0 or y % 40 == 0:
                red, green, blue = red + 8, green + 10, blue + 12
            # Abstract circles, bars, and connectors; deliberately no game art.
            for cx, cy, radius, color in (
                (0.25, 0.30, 0.070, (70, 190, 210)),
                (0.72, 0.32, 0.095, (230, 170, 60)),
                (0.52, 0.74, 0.080, (170, 100, 210)),
            ):
                dx = x - int(width * cx)
                dy = y - int(height * cy)
                r = max(2, int(min(width, height) * radius))
                if dx * dx + dy * dy <= r * r:
                    red, green, blue = color
            if int(width * 0.12) <= x < int(width * 0.40) and int(height * 0.60) <= y < int(height * 0.66):
                red, green, blue = 70, 190, 210
            if int(width * 0.62) <= x < int(width * 0.86) and int(height * 0.62) <= y < int(height * 0.68):
                red, green, blue = 230, 170, 60
            if abs(y - int(height * (0.30 + 0.44 * x / max(1, width - 1)))) <= max(1, height // 180):
                red, green, blue = 190, 200, 215
            if x < 4 or y < 4 or x >= width - 4 or y >= height - 4:
                red, green, blue = 40, 90, 120
            row.extend((red, green, blue))
        rows.append(bytes(row))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    payload = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
        + chunk(b"IEND", b"")
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(payload)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    write_png(args.output / "screenshot.png", 640, 480)
    write_png(args.output / "cover.png", 400, 300)


if __name__ == "__main__":
    main()
