#!/usr/bin/env python3
"""Unpack an LZEXE 0.91 ("LZ91") DOS executable without running it.

SPDX-License-Identifier: GPL-3.0-or-later

Independent implementation of the documented LZEXE 0.91 layout. The result is
meant for static analysis: relocations and the MZ header are rebuilt, but the
file has not been executed and is not claimed to run. It derives from the
original program, so it must stay local (analysis/unpacked/ is git-ignored).
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import hashlib
import json
from pathlib import Path
import struct
import sys

SIGNATURE = b"LZ91"
MZ_HEADER = struct.Struct("<14H")
RELOCATION_OFFSET = 0x1C
# Offset of the packed relocation table inside the 0.91 decompressor segment.
PACKED_RELOCATIONS = 0x158
MAX_IMAGE = 1024 * 1024  # Real-mode address space.
MAX_RELOCATIONS = 0xFFFF


class LzexeError(ValueError):
    """The input is not a well-formed LZ91 executable."""


@dataclass
class Unpacked:
    data: bytes
    image: bytes
    relocations: list[tuple[int, int]]  # (offset, segment)
    report: dict[str, object] = field(default_factory=dict)


def _header(data: bytes) -> tuple[int, ...]:
    if len(data) < 0x20 or data[:2] != b"MZ":
        raise LzexeError("not a DOS MZ executable")
    if data[0x1C:0x20] != SIGNATURE:
        raise LzexeError("missing LZ91 signature")
    return MZ_HEADER.unpack_from(data)


def decompress(data: bytes, start: int, end: int, limit: int = MAX_IMAGE) -> tuple[bytes, int]:
    """Decode the LZ stream in data[start:end]; return (image, end position)."""
    position = start
    output = bytearray()

    def byte() -> int:
        nonlocal position
        if position >= end:
            raise LzexeError("truncated LZ91 stream")
        value = data[position]
        position += 1
        return value

    def word() -> int:
        low = byte()
        return low | byte() << 8

    bits = word()
    remaining = 16

    def bit() -> int:
        # The next control word is fetched as soon as the last bit is taken,
        # before any literal or length byte that follows it.
        nonlocal bits, remaining
        value = bits & 1
        bits >>= 1
        remaining -= 1
        if remaining == 0:
            bits = word()
            remaining = 16
        return value

    while True:
        if bit():
            if len(output) >= limit:
                raise LzexeError("output exceeds the size limit")
            output.append(byte())
            continue
        if bit():
            low, high = byte(), byte()
            distance = 0x2000 - (low | (high & 0xF8) << 5)
            length = (high & 7) + 2
            if length == 2:
                extra = byte()
                if extra == 0:
                    return bytes(output), position
                if extra == 1:
                    continue  # Segment adjustment for the real-mode stub.
                length = extra + 1
        else:
            length = bit() << 1
            length = (length | bit()) + 2
            distance = 0x100 - byte()
        if distance > len(output):
            raise LzexeError("back-reference before the start of the image")
        if length > limit - len(output):
            raise LzexeError("output exceeds the size limit")
        for _ in range(length):  # Source and destination may overlap.
            output.append(output[-distance])


def read_relocations(data: bytes, start: int, end: int) -> tuple[list[tuple[int, int]], int]:
    """Decode the delta-coded relocation table; return (entries, end position)."""
    position = start
    linear = 0
    result: list[tuple[int, int]] = []

    def take(count: int) -> int:
        nonlocal position
        if count > end - position:
            raise LzexeError("truncated relocation table")
        value = int.from_bytes(data[position : position + count], "little")
        position += count
        return value

    while True:
        span = take(1)
        if span == 0:
            span = take(2)
            if span == 0:
                linear += 0x0FFF * 16
                continue
            if span == 1:
                return result, position
        linear += span
        if linear >= MAX_IMAGE:
            raise LzexeError("relocation outside the real-mode address space")
        if len(result) >= MAX_RELOCATIONS:
            raise LzexeError("too many relocations")
        result.append((linear & 0xF, linear >> 4))


def unpack(data: bytes) -> Unpacked:
    header = _header(data)
    (_, last_page, pages, relocation_count, header_paragraphs, min_alloc, max_alloc,
     _, _, checksum, entry_ip, entry_cs, _, overlay) = header
    if pages == 0 or last_page >= 512:
        raise LzexeError("invalid MZ page count")
    file_size = pages * 512 - (512 - last_page if last_page else 0)
    if file_size > len(data):
        raise LzexeError("file is shorter than its MZ header declares")
    if relocation_count != 0 or overlay != 0:
        raise LzexeError("unexpected relocations or overlay number in a packed file")

    base = (header_paragraphs + entry_cs) * 16
    if entry_ip != 0x0E or base + PACKED_RELOCATIONS >= file_size:
        raise LzexeError("entry point does not match the LZ91 decompressor")
    ip, cs, sp, ss, packed_paragraphs, extra_paragraphs, stub_size, info_word = (
        struct.unpack_from("<8H", data, base))
    stream_start = base - packed_paragraphs * 16
    if packed_paragraphs == 0 or stream_start < header_paragraphs * 16:
        raise LzexeError("compressed size does not fit in the file")
    if base + stub_size > file_size or stub_size <= PACKED_RELOCATIONS:
        raise LzexeError("decompressor size does not fit in the file")

    image, stream_end = decompress(data, stream_start, base)
    if base - stream_end >= 16:
        raise LzexeError("compressed data ends before its declared size")
    relocations, relocations_end = read_relocations(
        data, base + PACKED_RELOCATIONS, base + stub_size)

    for offset, segment in relocations:
        if segment * 16 + offset + 2 > len(image):
            raise LzexeError("relocation outside the unpacked image")
    if cs * 16 + ip >= len(image):
        raise LzexeError("entry point outside the unpacked image")

    # Paragraph-aligned header. Program memory = image + minalloc, and LZEXE
    # raised minalloc by exactly what its stub and the expansion needed.
    table = b"".join(struct.pack("<2H", *entry) for entry in relocations)
    new_header_size = (RELOCATION_OFFSET + len(table) + 511) // 512 * 512
    if new_header_size // 16 > 0xFFFF:
        raise LzexeError("relocation table is too large")
    new_min, new_max = min_alloc, max_alloc
    if max_alloc != 0:
        reserved = extra_paragraphs + (stub_size + 15) // 16 + 9
        if reserved > min_alloc:
            raise LzexeError("minalloc is smaller than the decompressor needs")
        new_min = min_alloc - reserved
        if max_alloc != 0xFFFF:
            new_max = max(0, max_alloc - reserved)
    total = new_header_size + len(image)
    new_header = MZ_HEADER.pack(
        0x5A4D, total % 512, (total + 511) // 512, len(relocations), new_header_size // 16,
        new_min, new_max, ss, sp, 0, ip, cs, RELOCATION_OFFSET, 0)
    prefix = (new_header + table).ljust(new_header_size, b"\0")
    output = prefix + image + data[file_size:]

    report = {
        "schema_version": 1,
        "tool": "tools/analysis/unpack_lzexe.py",
        "format": "LZEXE 0.91 (LZ91)",
        "input": {
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "mz_header": [f"0x{value:04x}" for value in header],
            "loader_file_offset": base,
            "stream_file_range": [stream_start, stream_end],
            "relocation_table_file_range": [base + PACKED_RELOCATIONS, relocations_end],
            "info_words": {
                "ip": ip, "cs": cs, "sp": sp, "ss": ss,
                "packed_paragraphs": packed_paragraphs,
                "extra_paragraphs": extra_paragraphs,
                "stub_size": stub_size,
                "uninterpreted": info_word,
            },
            "bytes_after_mz_image": len(data) - file_size,
        },
        "output": {
            "size": len(output),
            "sha256": hashlib.sha256(output).hexdigest(),
            "mz_header": [f"0x{value:04x}" for value in MZ_HEADER.unpack_from(output)],
            "image_file_offset": new_header_size,
            "image_size": len(image),
            "image_sha256": hashlib.sha256(image).hexdigest(),
            "relocations": len(relocations),
        },
        "checks": {
            "stream_padding_bytes": base - stream_end,
            "relocation_table_unused_bytes": base + stub_size - relocations_end,
            "relocations_strictly_increasing": all(
                a[1] * 16 + a[0] < b[1] * 16 + b[0]
                for a, b in zip(relocations, relocations[1:])),
            "relocated_segments_inside_image": all(
                struct.unpack_from("<H", image, segment * 16 + offset)[0] * 16 < len(image)
                for offset, segment in relocations),
            # The stub grows the image in place, so both sizes are related.
            "expansion_paragraphs": (len(image) + 15) // 16 - packed_paragraphs,
        },
        "limits": [
            "The unpacked file has never been executed and is not claimed to run.",
            "The original checksum, header padding and relocation order are not recoverable.",
            "File offsets and memory addresses differ by image_file_offset.",
        ],
    }
    return Unpacked(output, image, relocations, report)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("input", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--force", action="store_true", help="replace existing outputs")
    args = parser.parse_args(argv)
    try:
        outputs = [path for path in (args.output, args.report) if path is not None]
        for path in outputs:
            if path.resolve() == args.input.resolve():
                raise LzexeError("refusing to overwrite the input")
            if path.exists() and not args.force:
                raise LzexeError(f"{path} exists; pass --force to replace it")
        result = unpack(args.input.read_bytes())
        for path in outputs:
            path.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(result.data)
        if args.report is not None:
            args.report.write_text(
                json.dumps(result.report, indent=2) + "\n", encoding="utf-8", newline="\n")
    except (OSError, LzexeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(json.dumps({"output": result.report["output"], "checks": result.report["checks"]}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
