# PortMaster tooling notices

## GPL reference and attribution

The PortMaster build, ELF-inspection, packaging, toolchain, artwork-generator,
test, and CI patterns in this directory were adapted from **3d-ultra-minigolf-recomp**,
commit `433b49110d847d6d967268e483ce8e215fcc881e`:

- Source: https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp
- Exact source: https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/tree/433b49110d847d6d967268e483ce8e215fcc881e
- Copyright: the 3d-ultra-minigolf-recomp contributors.
- License: GNU GPL version 3 or, at your option, any later version
  (`GPL-3.0-or-later`). The reference's license text is preserved in
  `licenses/GPL-3.0.txt`.

The adaptation replaces the project, executable, game-data, metadata, and launcher
assumptions with those for `tim-recomp` and *The Incredible Machine* DOS 1.0.
This notice applies to the adapted tooling, not to any original game material.
No 3D Ultra Minigolf code, data, or artwork is included here.

## Build and inspection tools

- **SDL2**, https://github.com/libsdl-org/SDL — zlib license. Pinned 2.0.12 headers
  are downloaded by `build.py` for compilation. The generated link-only stub is
  not packaged; the target firmware supplies `libSDL2-2.0.so.0`.
- **Zig**, https://ziglang.org/ — MIT; pinned Python package `ziglang==0.16.0`.
- **Ninja**, https://ninja-build.org/ — Apache-2.0; pinned `ninja==1.13.2`.
- **pyelftools**, https://github.com/eliben/pyelftools — public domain; pinned
  `pyelftools==0.33`.

## Static runtime

AArch64 Release binaries are intended to statically include libc++, libc++abi,
libunwind, and Zig compiler_rt from the pinned Zig distribution. Their license
texts are preserved under `licenses/`; see `licenses/RUNTIME-NOTICE.txt` for the
exact upstream source paths. SDL2 and glibc remain device-provided and are not
relicensed or bundled.

## Original game and artwork

*The Incredible Machine* and its data remain the property of their respective
rights holders. This tooling does not grant any rights to that game. The package
blacklist rejects original executables, resources, `*.TIM`, configuration, disk
images, and common archives. `cover.png`, `screenshot.png` and
`art/title.png` are screenshots of the port running with the original data: the
pictures in them belong to those rights holders.
