from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
PORTMASTER = ROOT / "tools" / "portmaster"
PORT = PORTMASTER / "port"
LAUNCHER = PORT / "The Incredible Machine.sh"
MODULE_PATH = PORTMASTER / "inspect_elf.py"
SPEC = importlib.util.spec_from_file_location("tim_inspect_elf", MODULE_PATH)
assert SPEC and SPEC.loader
inspect_elf = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(inspect_elf)


class PortMetadataTests(unittest.TestCase):
    def test_port_json_schema_and_flags(self) -> None:
        metadata = json.loads((PORT / "port.json").read_text(encoding="utf-8"))
        self.assertEqual(metadata["version"], 4)
        self.assertEqual(metadata["items"], ["The Incredible Machine.sh", "tim-recomp"])
        self.assertIs(metadata["attr"]["exp"], False)
        self.assertIs(metadata["attr"]["rtr"], False)
        self.assertEqual(metadata["attr"]["arch"], ["aarch64"])
        self.assertIn("DOS 1.0", metadata["attr"]["desc"])

    def test_gameinfo_matches_launcher_and_cover(self) -> None:
        root = ET.parse(PORT / "gameinfo.xml")
        self.assertEqual(root.findtext("./game/path"), "./The Incredible Machine.sh")
        self.assertEqual(root.findtext("./game/image"), "./tim-recomp/cover.png")
        self.assertIn("DOS 1.0", root.findtext("./game/desc") or "")

    def test_artwork_has_the_sizes_of_portmaster(self) -> None:
        for name, dimensions in (("cover.png", (400, 300)), ("screenshot.png", (640, 480))):
            with self.subTest(name=name):
                data = (PORT / name).read_bytes()
                self.assertTrue(data.startswith(b"\x89PNG\r\n\x1a\n"))
                self.assertEqual(struct.unpack(">II", data[16:24]), dimensions)
                self.assertIn(b"IDAT", data)

    def test_readme_names_the_tested_console(self) -> None:
        text = (PORT / "README.md").read_text(encoding="utf-8")
        self.assertIn("RG40XX H", text)
        self.assertIn("muOS", text)


class LauncherTests(unittest.TestCase):
    def test_launcher_is_utf8_lf_without_bom(self) -> None:
        data = LAUNCHER.read_bytes()
        self.assertFalse(data.startswith(b"\xef\xbb\xbf"))
        self.assertNotIn(b"\r", data)
        self.assertTrue(data.endswith(b"\n"))
        data.decode("utf-8")

    def test_launcher_syntax_with_bash_when_available(self) -> None:
        bash = shutil.which("bash")
        if not bash:
            self.skipTest("bash is not installed")
        probe = subprocess.run([bash, "-c", "exit 0"], capture_output=True, check=False)
        if probe.returncode != 0:
            self.skipTest("bash is present but is not a functional Unix shell")
        result = subprocess.run(
            [bash, "-n"],
            input=LAUNCHER.read_text(encoding="utf-8"),
            text=True,
            capture_output=True,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_launcher_checks_data_and_propagates_status(self) -> None:
        text = LAUNCHER.read_text(encoding="utf-8")
        for required in (
            "control.txt", "RESOURCE.MAP", "RESOURCE.001",
            "RESOURCE.002", "RESOURCE.003", "RESOURCE.004",
            '"$gamedir/data"', '"$gamedir/conf"', "log.txt",
        ):
            with self.subTest(required=required):
                self.assertIn(required, text)
        # Only what the port really reads may block the launch.
        self.assertIn(
            "for required in RESOURCE.MAP RESOURCE.001 RESOURCE.002 RESOURCE.003 RESOURCE.004; do",
            text,
        )
        self.assertIn('--data "$gamedir/data" --saves "$gamedir/conf" --fullscreen', text)
        self.assertIn("status=$?", text)
        self.assertIn('exit "$status"', text)
        self.assertIn("tim-recomp.aarch64", text)
        self.assertIn("tim-data.aarch64", text)

    def test_launcher_gives_the_exit_hotkey(self) -> None:
        # Started before the game. With -c, gptokeyb would type keys too.
        text = LAUNCHER.read_text(encoding="utf-8")
        hotkey = '$GPTOKEYB "tim-recomp.aarch64" &\n'
        self.assertIn(hotkey, text)
        self.assertLess(text.index(hotkey), text.index('"$gamedir/tim-recomp.aarch64" --data'))


class ElfPolicyTests(unittest.TestCase):
    def report(self, **changes: object) -> dict[str, object]:
        report: dict[str, object] = {
            "class": "ELF64",
            "endianness": "little",
            "machine": inspect_elf.EM_AARCH64,
            "machine_name": "AArch64",
            "elf_type": "ET_EXEC",
            "linkage": "dynamic",
            "executable": True,
            "needed": ["libSDL2-2.0.so.0", "libc.so.6"],
            "rpath": [],
            "runpath": [],
            "interpreter": "/lib/ld-linux-aarch64.so.1",
            "load_segments": 4,
            "dynamic_segments": 1,
            "versions_inspected": True,
            "version_requirements": [{"library": "libc.so.6", "version": "GLIBC_2.17"}],
            "version_definitions": [],
            "version_names": ["GLIBC_2.17"],
            "glibc_versions": ["2.17"],
            "maximum_glibc_version": "2.17",
            "glibc_private": False,
            "inspection_errors": [],
            "section_headers_present": True,
            "sections_inspected": True,
            "debug_sections": [],
            "has_symbol_table": False,
        }
        report.update(changes)
        return report

    def test_valid_aarch64_report(self) -> None:
        self.assertEqual(inspect_elf.validate(self.report(), True, require_stripped=True), [])

    def test_rejects_wrong_machine_missing_sdl_and_libstdcxx(self) -> None:
        report = self.report(machine=62, machine_name="x86-64", needed=["libstdc++.so.6", "libc.so.6"])
        errors = inspect_elf.validate(report, True)
        self.assertTrue(any("AArch64" in error for error in errors))
        self.assertTrue(any("SDL2" in error for error in errors))
        self.assertTrue(any("libstdc++" in error for error in errors))

    def test_rejects_rpath_high_glibc_and_symbols(self) -> None:
        report = self.report(
            runpath=["/tmp/build"],
            version_requirements=[{"library": "libc.so.6", "version": "GLIBC_2.35"}],
            version_names=["GLIBC_2.35"],
            glibc_versions=["2.35"],
            maximum_glibc_version="2.35",
            debug_sections=[".debug_info"],
            has_symbol_table=True,
        )
        errors = inspect_elf.validate(report, False, require_stripped=True)
        self.assertTrue(any("RPATH/RUNPATH" in error for error in errors))
        self.assertTrue(any("glibc 2.35" in error for error in errors))
        self.assertTrue(any("strip" in error for error in errors))

    def test_rejects_dynamic_cxx_runtime(self) -> None:
        report = self.report(needed=["libc++.so.1", "libc.so.6"])
        self.assertTrue(any("static C++ runtime" in error for error in inspect_elf.validate(report, False)))

    def test_dummy_non_elf_is_rejected_without_cross_build(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-elf-dummy-") as temporary:
            path = Path(temporary) / "dummy"
            path.write_bytes(b"not an ELF")
            with self.assertRaises(ValueError):
                inspect_elf.inspect_elf(path)


class BuildInterfaceTests(unittest.TestCase):
    def test_build_script_uses_the_tim_cmake_cache_interface(self) -> None:
        text = (PORTMASTER / "build.py").read_text(encoding="utf-8")
        for option in ("TIM_BUILD_SDL", "TIM_BUILD_TESTS", "TIM_VERSION", "TIM_SDL2_STUB_LIB", "TIM_SDL2_HEADERS"):
            with self.subTest(option=option):
                self.assertIn(option, text)
        self.assertIn("aarch64-linux-gnu.2.28", text)
        self.assertIn('"tim-recomp", "tim-data"', text)


if __name__ == "__main__":
    unittest.main()
