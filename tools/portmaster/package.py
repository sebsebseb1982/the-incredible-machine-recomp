#!/usr/bin/env python3
"""Create a reproducible WIP PortMaster ZIP without original game data.

SPDX-License-Identifier: GPL-3.0-or-later
Adapted from 3d-ultra-minigolf-recomp commit
433b49110d847d6d967268e483ce8e215fcc881e; see THIRD_PARTY_NOTICES.md.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import struct
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

from inspect_elf import inspect_elf, validate

PORT_DIRECTORY = "tim-recomp"
LAUNCHER = "The Incredible Machine.sh"
ARCHIVE_NAME = "tim-recomp-wip.zip"
DEFAULT_TARGET = "aarch64-linux-gnu.2.28"
SDL_SONAME = "libSDL2-2.0.so.0"
BINARY_NAMES = ("tim-recomp", "tim-data")
REQUIRED_LICENSES = frozenset({
    "ZIG-LICENSE.txt",
    "LIBCXX-LICENSE.txt",
    "LIBCXXABI-LICENSE.txt",
    "LIBUNWIND-LICENSE.txt",
    "RUNTIME-NOTICE.txt",
})

# This is a denylist in addition to the explicit, non-recursive staging list
# below. Matching is case-insensitive and applies at every directory level.
PROPRIETARY_NAMES = frozenset({"tim.exe", "install.com", "tim.cfg"})
PROPRIETARY_SUFFIXES = frozenset({
    ".tim", ".exe", ".com",
    # Resources extracted from the archives, and viewer screenshots.
    ".lev", ".gkc", ".sx", ".ovl", ".pal", ".scr", ".fnt", ".bmp",
    ".iso", ".cue", ".bin", ".img", ".ima", ".imz", ".dsk", ".adf", ".adl",
    ".zip", ".7z", ".rar", ".arj", ".lzh", ".zoo", ".ace", ".ba1", ".bak",
})
DATA_PLACEHOLDER = "data/PUT_GAME_DATA_HERE.txt"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def copy(source: Path, destination: Path) -> None:
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)


def is_proprietary_file(relative: str | Path) -> bool:
    """Return whether a relative package path is original/proprietary material.

    The instruction placeholder is explicitly allowed. All other matching is
    deliberately conservative: original DOS disk images and archives are never
    needed in a PortMaster package.
    """
    value = str(relative).replace("\\", "/")
    while value.startswith("./"):
        value = value[2:]
    normalized = value.strip("/").casefold()
    if normalized == DATA_PLACEHOLDER.casefold() or normalized.endswith("/" + DATA_PLACEHOLDER.casefold()):
        return False
    name = normalized.rsplit("/", 1)[-1]
    if name in PROPRIETARY_NAMES or name.startswith("resource."):
        return True
    return PurePosixPath(name).suffix.casefold() in PROPRIETARY_SUFFIXES


def is_proprietary_path(relative: str | Path) -> bool:
    """Alias with path-oriented naming for callers and tests."""
    return is_proprietary_file(relative)


def validate_package_relative_path(relative: str | Path) -> None:
    """Reject unsafe paths and proprietary files before they enter a ZIP."""
    value = str(relative).replace("\\", "/")
    if (not value or value.startswith("/") or re.match(r"^[A-Za-z]:", value)
            or any(part in ("", ".", "..") for part in value.split("/"))):
        raise RuntimeError(f"Unsafe package path: {relative}")
    if is_proprietary_file(value):
        raise RuntimeError(f"Refusing to package original game material: {value}")


def validate_binary(binary: Path, require_sdl: bool, require_stripped: bool) -> None:
    report = inspect_elf(binary)
    errors = validate(
        report,
        require_sdl,
        max_glibc="2.28",
        require_stripped=require_stripped,
    )
    if errors:
        raise RuntimeError(f"ELF validation failed for {binary}: {'; '.join(errors)}")


def validate_build_info(build: Path, binaries: dict[str, Path]) -> dict[str, object]:
    """Verify the build inventory and every binary hash before packaging."""
    path = build / "build-info.json"
    if not path.is_file():
        raise RuntimeError(f"Missing {path}; rerun tools/portmaster/build.py")
    info = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(info, dict):
        raise RuntimeError("build-info.json must contain a JSON object")
    if "static libc++" not in str(info.get("runtime_linkage", "")):
        raise RuntimeError("build-info.json does not identify the static C++ runtime")
    license_files = info.get("license_files")
    if not isinstance(license_files, list) or not all(isinstance(item, str) for item in license_files):
        raise RuntimeError("build-info.json has an invalid license inventory")
    if not REQUIRED_LICENSES.issubset(set(license_files)):
        raise RuntimeError("build-info.json has an incomplete runtime license inventory")
    records = info.get("binaries")
    if not isinstance(records, dict):
        raise RuntimeError("build-info.json has no valid binary inventory")
    for name, binary in binaries.items():
        record = records.get(name)
        if not isinstance(record, dict):
            raise RuntimeError(f"build-info.json has no valid record for {name}")
        expected = record.get("sha256")
        if not isinstance(expected, str) or expected != sha256(binary):
            raise RuntimeError(f"build-info.json hash mismatch for {name}; rebuild before packaging")
    return info


def validate_no_build_paths(binary: Path, roots: tuple[Path, ...]) -> None:
    data = binary.read_bytes()
    needles: set[bytes] = {
        b"build-portmaster",
        b"_work/sdl2-headers",
        b"_work\\sdl2-headers",
    }
    for root in roots:
        resolved = root.resolve()
        for value in (str(resolved), resolved.as_posix()):
            for variant in (value, value.replace("/", "\\"), value.replace("\\", "/")):
                if len(variant) >= 4:
                    needles.add(variant.encode("utf-8"))
    for needle in needles:
        if needle in data:
            raise RuntimeError(f"Build/source path embedded in {binary}: {needle!r}")


def write_reproducible_zip(staging: Path, archive: Path) -> None:
    """Write sorted entries with fixed timestamps and Unix permissions."""
    entries: list[tuple[str, Path]] = []
    for path in staging.rglob("*"):
        if path.is_symlink():
            raise RuntimeError(f"Symbolic links are not allowed in the package: {path}")
        if path.is_file():
            relative = path.relative_to(staging)
            validate_package_relative_path(relative)
            entries.append((relative.as_posix(), path))
        elif not path.is_dir():
            raise RuntimeError(f"Unsupported package entry: {path}")
    entries.sort(key=lambda item: item[0])
    archive.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as bundle:
        for archive_name, path in entries:
            info = zipfile.ZipInfo(archive_name, date_time=(1980, 1, 1, 0, 0, 0))
            info.create_system = 3
            executable = archive_name == LAUNCHER or archive_name.endswith(".aarch64")
            info.external_attr = (0o100755 if executable else 0o100644) << 16
            bundle.writestr(
                info,
                path.read_bytes(),
                compress_type=zipfile.ZIP_DEFLATED,
                compresslevel=9,
            )


def _validate_port_metadata() -> None:
    launcher_bytes = (HERE / "port" / LAUNCHER).read_bytes()
    if launcher_bytes.startswith(b"\xef\xbb\xbf") or b"\r" in launcher_bytes:
        raise RuntimeError("PortMaster launcher must be UTF-8 without BOM and use LF endings")
    if not launcher_bytes.endswith(b"\n"):
        raise RuntimeError("PortMaster launcher must end with an LF")
    launcher_bytes.decode("utf-8")
    metadata = json.loads((HERE / "port" / "port.json").read_text(encoding="utf-8"))
    if not isinstance(metadata, dict) or metadata.get("version") != 4:
        raise RuntimeError("port.json must use PortMaster schema version 4")
    if metadata.get("items") != [LAUNCHER, PORT_DIRECTORY]:
        raise RuntimeError("port.json items do not match the package layout")
    attr = metadata.get("attr")
    if not isinstance(attr, dict) or attr.get("exp") is not True or attr.get("rtr") is not False:
        raise RuntimeError("port.json must keep exp=true and rtr=false")
    if attr.get("arch") != ["aarch64"]:
        raise RuntimeError("port.json must target AArch64 only")
    gameinfo = ET.parse(HERE / "port" / "gameinfo.xml")
    path = gameinfo.findtext("./game/path")
    image = gameinfo.findtext("./game/image")
    if path != f"./{LAUNCHER}" or image != f"./{PORT_DIRECTORY}/cover.png":
        raise RuntimeError("gameinfo.xml does not match the package layout")


def create_package(
    build: Path,
    output: Path,
    *,
    allow_wip: bool,
    allow_symbols: bool = False,
    overwrite: bool = False,
) -> Path:
    """Build a package from existing outputs; never executes either binary.

    ``allow_wip`` is intentional and mandatory. Tests can patch the two binary
    validators to exercise packaging with synthetic dummy files; production
    callers always use the real ELF inspectors.
    """
    if not allow_wip:
        raise RuntimeError("the port is WIP and untested on hardware; pass --allow-wip")
    build = build.resolve()
    output = output.resolve()
    archive = output / ARCHIVE_NAME
    if archive.exists() and not overwrite:
        raise RuntimeError(f"{archive} exists; pass --overwrite to replace it")
    output.mkdir(parents=True, exist_ok=True)
    partial = archive.with_name(archive.name + ".part")
    try:
        _validate_port_metadata()
        game_binary = build / "tim-recomp"
        data_binary = build / "tim-data"
        binaries = {"tim-recomp": game_binary, "tim-data": data_binary}
        info = validate_build_info(build, binaries)
        if info.get("project") not in (None, "tim-recomp"):
            raise RuntimeError("build-info.json is for a different project")
        if info.get("target") not in (None, DEFAULT_TARGET):
            raise RuntimeError(f"build-info.json target must be {DEFAULT_TARGET}")
        if not allow_symbols and info.get("stripped") is False:
            raise RuntimeError("build-info.json records unstripped binaries; rebuild or use --allow-symbols")
        for binary, require_sdl in ((game_binary, True), (data_binary, False)):
            validate_binary(binary, require_sdl, not allow_symbols)
            validate_no_build_paths(binary, (ROOT, build))
        with tempfile.TemporaryDirectory(prefix="tim-recomp-package-", dir=output) as temporary:
            staging = Path(temporary)
            port = staging / PORT_DIRECTORY
            copy(game_binary, port / "tim-recomp.aarch64")
            copy(data_binary, port / "tim-data.aarch64")
            copy(HERE / "port" / "data" / "PUT_GAME_DATA_HERE.txt", port / DATA_PLACEHOLDER)
            copy(HERE / "port" / LAUNCHER, staging / LAUNCHER)
            for name in ("port.json", "gameinfo.xml", "README.md", "cover.png", "screenshot.png"):
                copy(HERE / "port" / name, staging / name)
            for name in ("cover.png", "screenshot.png"):
                copy(HERE / "port" / name, port / name)
            license_directory = HERE / "licenses"
            for license_file in sorted(license_directory.iterdir(), key=lambda item: item.name):
                if license_file.is_file():
                    copy(license_file, port / "licenses" / license_file.name)
            copy(HERE / "THIRD_PARTY_NOTICES.md", port / "licenses" / "THIRD_PARTY_NOTICES.md")
            # Include the main project's notices when the integrator provides
            # them, without ever copying the repository's data directory.
            if (ROOT / "LICENSE").is_file():
                copy(ROOT / "LICENSE", port / "licenses" / "LICENSE")
            if (ROOT / "THIRD_PARTY_NOTICES.md").is_file():
                copy(ROOT / "THIRD_PARTY_NOTICES.md", port / "licenses" / "PROJECT-THIRD-PARTY-NOTICES.md")
            # The binaries are compiled against the SDL2 headers.
            copy(ROOT / "licenses" / "SDL2.txt", port / "licenses" / "SDL2.txt")
            copy(build / "build-info.json", port / "licenses" / "BUILD-INFO.json")
            (port / "conf").mkdir(parents=True, exist_ok=True)
            sums = "".join(
                f"{sha256(path)}  {path.name}\n"
                for path in sorted((port / "tim-recomp.aarch64", port / "tim-data.aarch64"), key=lambda item: item.name)
            )
            (port / "SHA256SUMS").write_text(sums, encoding="ascii", newline="\n")
            write_reproducible_zip(staging, partial)
        with zipfile.ZipFile(partial) as bundle:
            damaged = bundle.testzip()
            if damaged:
                raise RuntimeError(f"ZIP integrity check failed: {damaged}")
            names = bundle.namelist()
            if names != sorted(names):
                raise RuntimeError("ZIP entries are not sorted")
            for name in names:
                validate_package_relative_path(name)
        os.replace(partial, archive)
        digest = sha256(archive)
        archive.with_name(archive.name + ".sha256").write_text(
            f"{digest}  {archive.name}\n", encoding="ascii", newline="\n"
        )
    except Exception:
        partial.unlink(missing_ok=True)
        raise
    return archive


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build-portmaster")
    parser.add_argument("--allow-symbols", action="store_true", help="Allow unstripped debug binaries (not for release)")
    parser.add_argument("--output", type=Path, default=ROOT / "dist")
    parser.add_argument("--allow-wip", action="store_true", help="Required: the port has not been tested on a console")
    parser.add_argument("--overwrite", action="store_true")
    args = parser.parse_args(argv)
    if not args.allow_wip:
        parser.error("the port has not been tested on a console; use --allow-wip to package it anyway")
    try:
        archive = create_package(
            args.build_dir,
            args.output,
            allow_wip=args.allow_wip,
            allow_symbols=args.allow_symbols,
            overwrite=args.overwrite,
        )
        digest = sha256(archive)
    except (OSError, RuntimeError, ValueError, TypeError, struct.error, zipfile.BadZipFile, ET.ParseError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"WIP package: {archive}")
    print(f"SHA-256: {digest}")
    print("No original game data is included. Cross binaries were not executed; hardware testing is still required.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
