from __future__ import annotations

import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
from unittest import mock
import zipfile

ROOT = Path(__file__).resolve().parents[1]
MODULE_PATH = ROOT / "tools" / "portmaster" / "package.py"
SPEC = importlib.util.spec_from_file_location("tim_package", MODULE_PATH)
assert SPEC and SPEC.loader
package = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(package)


class ProprietaryBlacklistTests(unittest.TestCase):
    def test_original_dos_files_and_archives_are_rejected_case_insensitively(self) -> None:
        forbidden = (
            "TIM.EXE", "tim.exe", "INSTALL.COM", "TIM.CFG",
            "RESOURCE.MAP", "resource.001", "RESOURCE.002", "RESOURCE.003",
            "RESOURCE.004", "RESOURCE.CFG", "LEVEL.TIM", "nested/level.tIm",
            "disk.ISO", "disk.cue", "disk.bin", "disk.img", "original.7z",
            "L1.LEV", "TITLE.GKC", "TIM.SX", "VM.OVL", "TIM.PAL", "SIERRA.SCR",
            "MEMOFNT8.FNT", "PART0.BMP", "original.rar", "original.zip", "backup.ba1", "other.exe",
        )
        for name in forbidden:
            with self.subTest(name=name):
                self.assertTrue(package.is_proprietary_file(name))
                self.assertTrue(package.is_proprietary_path(name))

    def test_placeholder_and_packaging_files_are_allowed(self) -> None:
        allowed = (
            "data/PUT_GAME_DATA_HERE.txt",
            "tim-recomp/data/PUT_GAME_DATA_HERE.txt",
            "README.md", "port.json", "gameinfo.xml",
            "tim-recomp/tim-recomp.aarch64", "tim-recomp/tim-data.aarch64",
            "tim-recomp/conf/settings.ini",
        )
        for name in allowed:
            with self.subTest(name=name):
                self.assertFalse(package.is_proprietary_file(name))
                package.validate_package_relative_path(name)

    def test_unsafe_paths_are_rejected(self) -> None:
        for name in ("../TIM.EXE", "/tmp/TIM.EXE", "C:/tmp/TIM.EXE", "a//b", "./a"):
            with self.subTest(name=name), self.assertRaises(RuntimeError):
                package.validate_package_relative_path(name)


class BuildInfoTests(unittest.TestCase):
    def make_info(self, root: Path) -> dict[str, Path]:
        binaries = {"tim-recomp": root / "tim-recomp", "tim-data": root / "tim-data"}
        for name, binary in binaries.items():
            binary.write_bytes(("synthetic " + name).encode("ascii"))
        info = {
            "project": "tim-recomp",
            "version": "0.1.0",
            "target": "aarch64-linux-gnu.2.28",
            "stripped": True,
            "runtime_linkage": "static libc++/libc++abi/libunwind/compiler_rt; system SDL2 and glibc",
            "license_files": sorted(package.REQUIRED_LICENSES),
            "binaries": {
                name: {"sha256": package.sha256(binary)} for name, binary in binaries.items()
            },
        }
        (root / "build-info.json").write_text(json.dumps(info), encoding="utf-8", newline="\n")
        return binaries

    def test_valid_build_info(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-build-info-") as temporary:
            root = Path(temporary)
            binaries = self.make_info(root)
            package.validate_build_info(root, binaries)

    def test_missing_build_info_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-build-info-") as temporary:
            with self.assertRaisesRegex(RuntimeError, "Missing"):
                package.validate_build_info(Path(temporary), {})

    def test_stale_binary_hash_is_rejected(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-build-info-") as temporary:
            root = Path(temporary)
            binaries = self.make_info(root)
            binaries["tim-recomp"].write_bytes(b"changed")
            with self.assertRaisesRegex(RuntimeError, "hash mismatch"):
                package.validate_build_info(root, binaries)

    def test_non_object_build_info_is_rejected_cleanly(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-build-info-") as temporary:
            root = Path(temporary)
            (root / "build-info.json").write_text("[]", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "JSON object"):
                package.validate_build_info(root, {})


class PackagePathTests(unittest.TestCase):
    def test_accepts_binary_without_build_paths(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-path-") as temporary:
            binary = Path(temporary) / "binary"
            binary.write_bytes(b"\x7fELF+clean")
            package.validate_no_build_paths(binary, (Path(temporary),))

    def test_rejects_project_path(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-path-") as temporary:
            root = Path(temporary).resolve()
            binary = root / "binary"
            binary.write_bytes(b"prefix" + str(root).encode() + b"/src/main.cpp")
            with self.assertRaisesRegex(RuntimeError, "Build/source path"):
                package.validate_no_build_paths(binary, (root,))

    def test_rejects_foreign_cache_marker(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-path-") as temporary:
            binary = Path(temporary) / "binary"
            binary.write_bytes(b"C:/other/project/build-portmaster/_work/object")
            with self.assertRaisesRegex(RuntimeError, "build-portmaster"):
                package.validate_no_build_paths(binary, ())


class SyntheticPackageTests(unittest.TestCase):
    def make_build(self, root: Path) -> Path:
        build = root / "build-portmaster"
        build.mkdir(parents=True)
        for name in ("tim-recomp", "tim-data"):
            (build / name).write_bytes(("dummy " + name + "\n").encode("ascii"))
        # These files must never be copied merely because they are near binaries.
        (build / "TIM.EXE").write_bytes(b"proprietary dummy")
        (build / "RESOURCE.001").write_bytes(b"proprietary dummy")
        info = {
            "project": "tim-recomp",
            "version": "0.1.0",
            "target": "aarch64-linux-gnu.2.28",
            "stripped": True,
            "runtime_linkage": "static libc++/libc++abi/libunwind/compiler_rt; system SDL2 and glibc",
            "license_files": sorted(package.REQUIRED_LICENSES),
            "binaries": {
                name: {"sha256": package.sha256(build / name)} for name in ("tim-recomp", "tim-data")
            },
        }
        (build / "build-info.json").write_text(json.dumps(info, sort_keys=True), encoding="utf-8", newline="\n")
        return build

    def create_dummy_package(self, build: Path, output: Path) -> Path:
        # No real cross compiler or ELF file is needed for package behavior tests.
        with mock.patch.object(package, "validate_binary"), mock.patch.object(package, "validate_no_build_paths"):
            return package.create_package(build, output, allow_wip=True)

    def test_package_has_sorted_safe_entries_and_fixed_metadata(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-test-") as temporary:
            root = Path(temporary)
            build = self.make_build(root)
            archive = self.create_dummy_package(build, root / "dist")
            with zipfile.ZipFile(archive) as bundle:
                self.assertIsNone(bundle.testzip())
                names = bundle.namelist()
                self.assertEqual(names, sorted(names))
                self.assertIn("The Incredible Machine.sh", names)
                self.assertIn("tim-recomp/tim-recomp.aarch64", names)
                self.assertIn("tim-recomp/tim-data.aarch64", names)
                self.assertIn("tim-recomp/data/PUT_GAME_DATA_HERE.txt", names)
                self.assertIn("tim-recomp/licenses/SDL2.txt", names)
                self.assertFalse(any(package.is_proprietary_file(name) for name in names))
                for info in bundle.infolist():
                    self.assertEqual(info.date_time, (1980, 1, 1, 0, 0, 0))
                launcher = bundle.getinfo("The Incredible Machine.sh")
                self.assertEqual((launcher.external_attr >> 16) & 0o777, 0o755)
                binary = bundle.getinfo("tim-recomp/tim-recomp.aarch64")
                self.assertEqual((binary.external_attr >> 16) & 0o777, 0o755)

    def test_identical_inputs_produce_identical_zip_bytes(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-repro-") as temporary:
            root = Path(temporary)
            build = self.make_build(root)
            first = self.create_dummy_package(build, root / "one")
            second = self.create_dummy_package(build, root / "two")
            self.assertEqual(first.read_bytes(), second.read_bytes())
            self.assertEqual(
                first.with_name(first.name + ".sha256").read_bytes(),
                second.with_name(second.name + ".sha256").read_bytes(),
            )

    def test_allow_wip_is_mandatory(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-wip-") as temporary:
            root = Path(temporary)
            with self.assertRaisesRegex(RuntimeError, "allow-wip"):
                package.create_package(root / "missing", root / "dist", allow_wip=False)
            self.assertFalse((root / "dist").exists())

    def test_zip_writer_rejects_proprietary_dummy_file(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-blacklist-") as temporary:
            root = Path(temporary)
            staging = root / "staging"
            (staging / "data").mkdir(parents=True)
            (staging / "data" / "PUT_GAME_DATA_HERE.txt").write_text("instructions\n", encoding="utf-8")
            (staging / "TIM.EXE").write_bytes(b"dummy proprietary data")
            archive = root / "out.zip"
            with self.assertRaisesRegex(RuntimeError, "original game material"):
                package.write_reproducible_zip(staging, archive)
            self.assertFalse(archive.exists())

    def test_zip_writer_allows_data_placeholder(self) -> None:
        with tempfile.TemporaryDirectory(prefix="tim-package-placeholder-") as temporary:
            root = Path(temporary)
            staging = root / "staging"
            (staging / "data").mkdir(parents=True)
            (staging / "data" / "PUT_GAME_DATA_HERE.txt").write_text("instructions\n", encoding="utf-8")
            archive = root / "out.zip"
            package.write_reproducible_zip(staging, archive)
            with zipfile.ZipFile(archive) as bundle:
                self.assertEqual(bundle.namelist(), ["data/PUT_GAME_DATA_HERE.txt"])


if __name__ == "__main__":
    unittest.main()
