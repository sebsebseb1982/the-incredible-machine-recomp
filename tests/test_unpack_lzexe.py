from __future__ import annotations

import contextlib
import importlib.util
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
MODULE_PATH = ROOT / "tools" / "analysis" / "unpack_lzexe.py"
SPEC = importlib.util.spec_from_file_location("tim_unpack_lzexe", MODULE_PATH)
assert SPEC and SPEC.loader
lzexe = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = lzexe  # Needed by dataclasses.
SPEC.loader.exec_module(lzexe)

STUB_TABLE = 0x158


class StreamWriter:
    """Emit LZ91 tokens, placing each control word where the stub reads it."""

    def __init__(self) -> None:
        self.data = bytearray(2)
        self.slot = 0
        self.value = 0
        self.count = 0

    def bit(self, value: int) -> None:
        self.value |= value << self.count
        self.count += 1
        if self.count == 16:
            struct.pack_into("<H", self.data, self.slot, self.value)
            self.slot = len(self.data)
            self.data += b"\0\0"
            self.value = self.count = 0

    def literal(self, value: int) -> None:
        self.bit(1)
        self.data.append(value)

    def short_copy(self, distance: int, length: int) -> None:
        self.bit(0)
        self.bit(0)
        self.bit((length - 2) >> 1)
        self.bit((length - 2) & 1)
        self.data.append(0x100 - distance)

    def long_copy(self, distance: int, length: int) -> None:
        self.bit(0)
        self.bit(1)
        span = 0x2000 - distance
        short = length - 2 if 3 <= length <= 9 else 0
        self.data += bytes((span & 0xFF, (span >> 5) & 0xF8 | short))
        if not short:
            self.data.append(length - 1)

    def control(self, code: int) -> None:
        self.bit(0)
        self.bit(1)
        self.data += bytes((0, 0, code))

    def finish(self) -> bytes:
        self.control(0)
        struct.pack_into("<H", self.data, self.slot, self.value)
        return bytes(self.data)


def sample_stream() -> tuple[bytes, bytes]:
    writer = StreamWriter()
    expected = bytearray()
    for value in range(40):
        writer.literal(value)
        expected.append(value)
    for method, distance, length in (
        (writer.short_copy, 1, 5), (writer.short_copy, 45, 2), (writer.long_copy, 3, 9),
        (writer.long_copy, 50, 200), (writer.long_copy, 1, 256),
    ):
        method(distance, length)
        for _ in range(length):
            expected.append(expected[-distance])
    writer.control(1)
    writer.literal(0xEE)
    expected.append(0xEE)
    return writer.finish(), bytes(expected)


def make_executable(stream: bytes, relocations: bytes = b"\x02\x05\x00\x01\x00") -> bytes:
    stream = stream.ljust((len(stream) + 15) // 16 * 16, b"\0")
    packed = len(stream) // 16
    stub_size = STUB_TABLE + len(relocations)
    info = struct.pack("<8H", 4, 1, 0x80, 0x20, packed, 3, stub_size, 0)
    stub = info.ljust(STUB_TABLE, b"\x90") + relocations
    body = stream + stub
    size = 32 + len(body)
    minimum = 0x100 + 3 + (stub_size + 15) // 16 + 9
    header = struct.pack("<14H", 0x5A4D, size % 512, (size + 511) // 512, 0, 2, minimum, 0xFFFF,
                         0x30, 0x80, 0, 0x0E, packed, 0x1C, 0)
    return header + b"LZ91" + body


class DecompressTests(unittest.TestCase):
    def test_all_tokens_and_overlapping_copies(self) -> None:
        stream, expected = sample_stream()
        image, end = lzexe.decompress(stream, 0, len(stream))
        self.assertEqual(image, expected)
        self.assertEqual(end, len(stream))

    def test_every_truncation_is_rejected(self) -> None:
        stream, _ = sample_stream()
        for length in range(len(stream)):
            with self.subTest(length=length), self.assertRaises(lzexe.LzexeError):
                lzexe.decompress(stream, 0, length)

    def test_reference_before_the_start_is_rejected(self) -> None:
        writer = StreamWriter()
        writer.literal(1)
        writer.short_copy(2, 2)
        stream = writer.finish()
        with self.assertRaisesRegex(lzexe.LzexeError, "back-reference"):
            lzexe.decompress(stream, 0, len(stream))

    def test_output_limit(self) -> None:
        stream, expected = sample_stream()
        lzexe.decompress(stream, 0, len(stream), len(expected))
        with self.assertRaisesRegex(lzexe.LzexeError, "limit"):
            lzexe.decompress(stream, 0, len(stream), len(expected) - 1)


class RelocationTests(unittest.TestCase):
    def test_deltas_words_and_segment_skips(self) -> None:
        table = b"\x02" + b"\x00\x34\x12" + b"\x00\x00\x00" + b"\x01" + b"\x00\x01\x00"
        entries, end = lzexe.read_relocations(table, 0, len(table))
        linear = [segment * 16 + offset for offset, segment in entries]
        self.assertEqual(linear, [2, 0x1236, 0x1236 + 0xFFF0 + 1])
        self.assertTrue(all(offset < 16 for offset, _ in entries))
        self.assertEqual(end, len(table))

    def test_truncated_and_unbounded_tables_are_rejected(self) -> None:
        for table in (b"", b"\x05", b"\x00", b"\x00\x34", b"\x00\x00\x00" * 17):
            with self.subTest(table=table[:4]), self.assertRaises(lzexe.LzexeError):
                lzexe.read_relocations(table, 0, len(table))


class UnpackTests(unittest.TestCase):
    def test_rebuilds_header_and_relocations(self) -> None:
        stream, expected = sample_stream()
        result = lzexe.unpack(make_executable(stream, b"\x02\x05\x00\x01\x00"))
        header = struct.unpack_from("<14H", result.data)
        self.assertEqual(result.image, expected)
        self.assertEqual(result.relocations, [(2, 0), (7, 0)])
        self.assertEqual(header[3], 2)
        self.assertEqual(header[4] * 16, 512)
        self.assertEqual(header[5], 0x100)
        self.assertEqual((header[6], header[7], header[8]), (0xFFFF, 0x20, 0x80))
        self.assertEqual((header[10], header[11]), (4, 1))
        self.assertEqual(struct.unpack_from("<4H", result.data, header[12]), (2, 0, 7, 0))
        self.assertEqual((header[2] - 1) * 512 + header[1], len(result.data))
        self.assertEqual(result.data[512:], expected)

    def test_malformed_executables_are_rejected(self) -> None:
        stream, expected = sample_stream()
        valid = make_executable(stream)

        def patched(offset: int, value: bytes) -> bytes:
            return valid[:offset] + value + valid[offset + len(value):]

        base = struct.unpack_from("<H", valid, 22)[0] * 16 + 32
        cases = {
            "empty": b"",
            "not MZ": patched(0, b"ZM"),
            "signature": patched(0x1C, b"LZ09"),
            "truncated file": valid[:-1],
            "zero pages": patched(4, b"\0\0"),
            "entry segment": patched(22, b"\xff\xff"),
            "entry offset": patched(20, b"\0\0"),
            "minalloc": patched(10, b"\0\0"),
            "packed size": patched(base + 8, b"\xff\xff"),
            "packed size zero": patched(base + 8, b"\0\0"),
            "stub size": patched(base + 12, b"\xff\xff"),
            "entry outside image": patched(base + 2, b"\xff\x0f"),
            "relocation outside image": make_executable(
                stream, b"\x00" + struct.pack("<H", len(expected) - 1) + b"\x00\x01\x00"),
            "early end": make_executable(stream + bytes(32)),
        }
        lzexe.unpack(valid)
        for name, data in cases.items():
            with self.subTest(name=name), self.assertRaises(lzexe.LzexeError):
                lzexe.unpack(data)

    def test_command_line_never_overwrites_silently(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-lzexe-") as temporary:
            root = Path(temporary)
            source, output, report = root / "in.exe", root / "sub/out.exe", root / "report.json"
            source.write_bytes(make_executable(sample_stream()[0]))
            original = source.read_bytes()
            arguments = [str(source), "--output", str(output), "--report", str(report)]
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                codes = [
                    lzexe.main(arguments),
                    lzexe.main(arguments),
                    lzexe.main([*arguments, "--force"]),
                    lzexe.main([str(source), "--output", str(source), "--force"]),
                ]
            self.assertEqual(codes, [0, 1, 0, 1])
            self.assertEqual(json.loads(report.read_text("utf-8"))["output"]["relocations"], 2)
            self.assertEqual(source.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
