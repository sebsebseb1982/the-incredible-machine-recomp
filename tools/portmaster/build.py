#!/usr/bin/env python3
"""Cross-build tim-recomp and tim-data for PortMaster AArch64 Linux.

SPDX-License-Identifier: GPL-3.0-or-later
Adapted from 3d-ultra-minigolf-recomp commit
433b49110d847d6d967268e483ce8e215fcc881e; see THIRD_PARTY_NOTICES.md.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
PROJECT_VERSION = "0.1.0"
DEFAULT_TARGET = "aarch64-linux-gnu.2.28"
SDL_SONAME = "libSDL2-2.0.so.0"
SDL_VERSION = "2.0.12"
SDL_SHA256 = "349268f695c02efbc9b9148a70b85e58cefbbf704abd3e91be654db7f1e2c863"
SDL_URL = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL_VERSION}/SDL2-{SDL_VERSION}.tar.gz"
BINARY_NAMES = ("tim-recomp", "tim-data")
RUNTIME_LICENSES = (
    "ZIG-LICENSE.txt",
    "LIBCXX-LICENSE.txt",
    "LIBCXXABI-LICENSE.txt",
    "LIBUNWIND-LICENSE.txt",
    "RUNTIME-NOTICE.txt",
)


def run(command: list[object], **kwargs: object) -> None:
    printable = [str(item) for item in command]
    print("+", subprocess.list2cmdline(printable), flush=True)
    subprocess.run(printable, check=True, **kwargs)


def find_zig(explicit: str | None) -> Path:
    if explicit:
        return Path(explicit).resolve()
    if os.environ.get("ZIG_EXE"):
        return Path(os.environ["ZIG_EXE"]).resolve()
    found = shutil.which("zig")
    if found:
        return Path(found)
    try:
        import ziglang
    except ImportError as error:
        raise RuntimeError("Zig not found; install tools/requirements-portmaster.txt or pass --zig") from error
    return Path(ziglang.__file__).parent / ("zig.exe" if os.name == "nt" else "zig")


def find_ninja() -> str | None:
    found = shutil.which("ninja")
    if found:
        return found
    try:
        import ninja
    except ImportError:
        return None
    return str(Path(ninja.BIN_DIR) / ("ninja.exe" if os.name == "nt" else "ninja"))


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def sdl_headers(work: Path) -> Path:
    """Return verified SDL headers, downloading the pinned archive if needed."""
    destination = work / "sdl2-headers"
    if (destination / "SDL.h").is_file():
        return destination
    archive = work / f"SDL2-{SDL_VERSION}.tar.gz"
    if not archive.is_file() or sha256(archive) != SDL_SHA256:
        partial = archive.with_name(archive.name + ".part")
        print(f"Downloading {SDL_URL}")
        with urllib.request.urlopen(SDL_URL, timeout=90) as response, partial.open("wb") as output:
            shutil.copyfileobj(response, output)
        if sha256(partial) != SDL_SHA256:
            partial.unlink(missing_ok=True)
            raise RuntimeError("SDL2 archive SHA-256 mismatch")
        os.replace(partial, archive)
    destination.mkdir(parents=True, exist_ok=True)
    prefix = f"SDL2-{SDL_VERSION}/include/"
    with tarfile.open(archive, "r:gz") as bundle:
        for member in bundle.getmembers():
            if not member.isfile() or not member.name.startswith(prefix):
                continue
            relative = Path(member.name[len(prefix) :])
            if relative.is_absolute() or ".." in relative.parts:
                raise RuntimeError(f"Unsafe path in SDL2 archive: {member.name}")
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            source = bundle.extractfile(member)
            if source is None:
                raise RuntimeError(f"Cannot read SDL2 header: {member.name}")
            with source, target.open("wb") as output:
                shutil.copyfileobj(source, output)
    if not (destination / "SDL.h").is_file():
        raise RuntimeError("SDL.h was not found in the downloaded archive")
    return destination


def make_stub(zig: Path, headers: Path, work: Path, target: str, env: dict[str, str]) -> Path:
    """Generate a link-only SDL2 shared library with the device SONAME."""
    names: set[str] = set()
    patterns = (
        re.compile(r"extern\s+DECLSPEC\s+[^;]*?\bSDLCALL\s+(SDL_\w+)\s*\(", re.DOTALL),
        re.compile(r"\bDECLSPEC\s+[^;]*?\bSDLCALL\s+(SDL_\w+)\s*\(", re.DOTALL),
    )
    for header in headers.glob("SDL*.h"):
        text = header.read_text(encoding="utf-8", errors="ignore")
        for pattern in patterns:
            names.update(pattern.findall(text))
    if not names:
        raise RuntimeError("No SDL functions found in headers")
    source = work / "sdl2_stub.c"
    source.write_text(
        "/* Link-only SDL2 stub; never shipped or loaded on the device. */\n"
        + "".join(f"void {name}(void) {{}}\n" for name in sorted(names)),
        encoding="utf-8",
        newline="\n",
    )
    library = work / SDL_SONAME
    run([
        zig,
        "cc",
        "-target",
        target,
        "-shared",
        f"-Wl,-soname,{SDL_SONAME}",
        "-Wl,--build-id=none",
        "-o",
        library,
        source,
    ], env=env)
    print(f"Generated link-only stub with {len(names)} SDL symbols")
    return library


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zig")
    parser.add_argument("--out", type=Path, default=ROOT / "build-portmaster")
    parser.add_argument("--target", default=DEFAULT_TARGET)
    parser.add_argument("--build-type", default="Release")
    parser.add_argument("--version", default=PROJECT_VERSION, help="Version reported by tim-recomp (default: 0.1.0)")
    parser.add_argument("--keep-symbols", action="store_true", help="Do not strip the linked executables (debug only)")
    args = parser.parse_args(argv)
    try:
        zig = find_zig(args.zig)
        ninja = find_ninja()
        out = args.out.resolve()
        work = out / "_work"
        work.mkdir(parents=True, exist_ok=True)
        local_cache = work / "zig-local-cache"
        global_cache = ROOT / ".tools" / "zig-global-cache"
        local_cache.mkdir(exist_ok=True)
        global_cache.mkdir(parents=True, exist_ok=True)
        env = dict(
            os.environ,
            ZIG_EXE=str(zig),
            ZIG_TARGET=args.target,
            ZIG_LOCAL_CACHE_DIR=str(local_cache),
            ZIG_GLOBAL_CACHE_DIR=str(global_cache),
        )
        headers = sdl_headers(work)
        stub = make_stub(zig, headers, work, args.target, env)
        version = args.version or PROJECT_VERSION
        configure = [
            "cmake",
            "-S",
            ROOT,
            "-B",
            out,
            "-G",
            "Ninja",
            f"-DCMAKE_BUILD_TYPE={args.build_type}",
            f"-DCMAKE_TOOLCHAIN_FILE={HERE / 'zig-aarch64.cmake'}",
            f"-DCMAKE_RUNTIME_OUTPUT_DIRECTORY={out}",
            "-DCMAKE_SKIP_RPATH=ON",
            f"-DZIG_TARGET={args.target}",
            f"-DTIM_VERSION={version}",
            f"-DTIM_SDL2_STUB_LIB={stub}",
            f"-DTIM_SDL2_HEADERS={headers}",
            "-DTIM_BUILD_TESTS=OFF",
            "-DTIM_BUILD_SDL=ON",
        ]
        # Zig's C++ driver uses its static libc++/libc++abi/unwind/compiler-rt.
        # Keep glibc and the device SDL2 dynamic; never link a host libstdc++.
        linker_flags = "-static-libstdc++ -Wl,--build-id=none"
        if not args.keep_symbols:
            linker_flags += " -Wl,--strip-all"
        configure.append(f"-DCMAKE_EXE_LINKER_FLAGS={linker_flags}")
        if ninja:
            configure.append(f"-DCMAKE_MAKE_PROGRAM={ninja}")
        run(configure, env=env)
        run(["cmake", "--build", out, "--target", *BINARY_NAMES], env=env)
        zig_version = subprocess.check_output([str(zig), "version"], text=True).strip()
        build_info = {
            "schema_version": 1,
            "project": "tim-recomp",
            "version": version,
            "target": args.target,
            "build_type": args.build_type,
            "zig_version": zig_version,
            "sdl_headers_version": SDL_VERSION,
            "sdl2_soname": SDL_SONAME,
            "glibc_symbol_ceiling": "2.28",
            "stripped": not args.keep_symbols,
            "rpath": "",
            "runtime_linkage": "static libc++/libc++abi/libunwind/compiler_rt; system SDL2 and glibc",
            "cache_scope": "global cache limited to this project; local cache unique to this build",
            "binaries": {
                name: {"sha256": sha256(out / name), "size": (out / name).stat().st_size}
                for name in BINARY_NAMES
            },
            "license_files": list(RUNTIME_LICENSES),
        }
        (out / "build-info.json").write_text(
            json.dumps(build_info, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
            newline="\n",
        )
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"Built {out / 'tim-recomp'}")
    print(f"Built {out / 'tim-data'}")
    print(f"Build info: {out / 'build-info.json'}")
    print("Next: statically inspect both ELF files with tools/portmaster/inspect_elf.py")
    print("The cross binaries were not executed by this script.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
