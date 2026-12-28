# Third-party notices

## SDL2

SDL2 is used for the window, input, rendering and audio. It is distributed under the zlib license; the text is copied in `licenses/SDL2.txt`. For PortMaster, the firmware provides SDL2 and the link stub is never distributed.

## Reused PortMaster tooling

The cross-build, ELF inspection and packaging scripts of `tools/portmaster/` are adapted from [3D Ultra Minigolf — RECOMP](https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp), by sebsebseb1982 and contributors, under the GNU GPL v3 or later. The exact source, the changes and the licenses of the runtime linked into the AArch64 binaries are listed in `tools/portmaster/THIRD_PARTY_NOTICES.md` and `tools/portmaster/licenses/`.

## Reused update code

`src/update/` and its tests are adapted from [3D Ultra Minigolf — RECOMP](https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp), which took them from [Crusader: No Remorse — DECOMP](https://github.com/sebsebseb1982/crusader-no-remorse-decomp), both by sebsebseb1982 under the GNU GPL v3 or later. On Linux, the libcurl of the system is loaded when the player agrees to look for updates; it is neither linked nor distributed.

## Reconstruction references

- **OpenTIM**, Danny Spencer and contributors, GPL-3.0, <https://github.com/mrfixit2001/OpenTIM>: reference for the resource and level structures. This project is a new C++ implementation; no OpenTIM source file is compiled here.
- **ModdingWiki / Shikadi**, contributors Malvineous, Knt47 and Nyerguds, <https://moddingwiki.shikadi.net/wiki/The_Incredible_Machine>: documentation of the resource, image and level formats.
- **unpacklzexe**, Copyright (c) 2015 Sam Russell, MIT license, <https://github.com/samrussell/unpacklzexe>: consulted while preparing the project. `tools/analysis/unpack_lzexe.py` is an independent implementation of the LZEXE 0.91 format and does not reuse its code; its notice is kept in `licenses/unpacklzexe-MIT.txt`.

## REA and Ghidra

[REA](https://github.com/morluto/rea) (MIT license) and Ghidra are static analysis tools used during development; they are not linked to the reconstructed game and are not included in its packages.

## Original game

*The Incredible Machine* remains the property of its respective owners. The original executable, images, sounds, music and levels are not redistributed by this project, apart from what is seen in the screenshots of the PortMaster cover (`tools/portmaster/`). Some constants needed to reproduce its behaviour were read from the DOS version: the properties, outlines and initial states of the parts (`src/game/part_table_data.inc`, `part_shapes.cpp`, `machine.cpp`) and the note and volume tables of its AdLib driver (`src/audio/fm_driver.cpp`).
