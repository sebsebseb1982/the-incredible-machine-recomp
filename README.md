# The Incredible Machine — RECOMP

A reconstruction of the engine of *The Incredible Machine* (Sierra/Dynamix, 1993, DOS version 1.0) in **C++20/SDL2**, for Windows, Linux and PortMaster AArch64 handhelds.

> **Status: alpha.** The 87 puzzles, the freeform mode, the menus, the music, the sounds and the saved progress are reconstructed from `TIM.EXE`. The tests win 74 puzzles with the same moves as a player; no solution is known yet for the 13 others. **No one has played a complete game yet**, nothing has been compared with the original game running, and the PortMaster version has only been tried briefly, on one console.

## Playing

1. Download the latest version from the [Releases](https://github.com/sebsebseb1982/the-incredible-machine-recomp/releases) page, or [build it from source](#building):
   - Windows: `the-incredible-machine-X.Y.Z-windows-x64.zip` — SDL2 is built into the executable; requires the *Visual C++ Redistributable* 2015-2022 x64;
   - Linux: `the-incredible-machine-X.Y.Z-linux-x64.tar.gz` — requires SDL2 (`sudo apt install libsdl2-2.0-0`, or your distribution's equivalent);
   - AArch64 handhelds (PortMaster): `the-incredible-machine-X.Y.Z-portmaster-aarch64.zip` — see [its installation guide](tools/portmaster/port/README.md), which replaces the next steps.
2. Copy the files from your own copy of the game into `data/`: `RESOURCE.MAP` and `RESOURCE.001` to `RESOURCE.004`. File name case is ignored.
3. Run `tim-recomp --data data`.

Checksums are in `SHA256SUMS`.

| Action | Mouse | Keyboard | Gamepad |
| --- | --- | --- | --- |
| Move the cursor | move | arrow keys | left stick, D-pad |
| Choose, take, place, attach | left click | Space, Enter | A |
| Control panel | right click | Esc | Back |
| Next area | — | Tab | — |
| Flip a part | handles | X, Y | X, Y |
| Resize a part | handles | +, −, Shift + arrow keys | LB/RB, LT/RT |
| Scroll the parts bin | arrows of the bin | Page Up, Page Down | LB/RB, LT/RT |
| Put the part back in the bin | recycling handle | Backspace, Delete | B |
| Run, stop | picture at the top right | — | Start |
| Full screen | — | F11, Alt+Enter | — |
| Updates, on the control panel | — | U | — |

The V key wins the puzzle while the machine is running, as in the original.

### Saved progress

The `data/` directory is never modified. The progress (`TIM.CFG`) and the saved machines (`*.TIM`) go to the user's data directory, or to the one given with `--saves`. On the first launch, the progress of the `TIM.CFG` of your DOS copy is taken over.

### Updates

The game asks once whether it may look for a new version at each start. If you agree, it asks GitHub for the latest release, and offers to install a newer one and start again. It sends nothing about you, checks the SHA-256 of the file and never touches the `data/` directory. Press U on the control panel to change your answer or to look again; `--offline` never looks. On Linux, this needs libcurl, which most distributions have.

Version 0.2.0 and earlier cannot update themselves: download the next one by hand. Builds from source never look for updates.

On a handheld, updates need version 0.4.0 or later, Wi-Fi and the libcurl of the system. The progress in `conf/` is kept, and the launcher `The Incredible Machine.sh` is not replaced. Without a keyboard, delete `conf/tim-recomp.cfg` to be asked again.

### Differences from the original

- The copy protection page is not reproduced.
- The sound is that of an AdLib card with a Sound Blaster. Other cards are not imitated.
- The save window cannot change directory.
- The updates, the gamepad and the help shown below the picture are additions. This help, `--help` and the error messages are in French for now; the game itself is in English.

## Principle

Like the reference projects *Crusader: No Remorse — DECOMP* and *3D Ultra Minigolf — RECOMP*, this repository must not distribute the files of the commercial game. You need your own original copy. The DOS executable is **analyzed statically with REA/Ghidra and never run** by the project's tools; the port does not need it to play.

Only DOS version 1.0 is supported:

| File | SHA-256 |
| --- | --- |
| `TIM.EXE` | `1d8702c45106f4abd5af468c72c38d0588fc9e02a8928df988faaf57d5eb2303` |
| `RESOURCE.MAP` | `5ac303e00ce1e62222015bc6130b9cba802fa0f9e1c334b7a5ba336c327e47a4` |
| `RESOURCE.001` | `bdad526b53414c363d9f48120549da5504f4a03bba4d55258ebaff6f24a547eb` |
| `RESOURCE.002` | `8c8a2a33371b40945735443c878005d4361a6c08dd1ae32136d2c247b9408567` |
| `RESOURCE.003` | `102a484b8baacd1e92aed28650fed41fc7304b2b3466871d33a38ebf63e45327` |
| `RESOURCE.004` | `44f56fe3e3cc6931683b43dab072408a7f00db2a84ffe0e58ea51e29f3bc5ca8` |

## Platform status

| Platform | Status |
| --- | --- |
| Windows x64 | builds, 19 tests passed locally with the game data |
| Linux x64 | builds and tests run in CI only, without the game data; never played |
| PortMaster AArch64 | played briefly on an RG40XX H with muOS; other consoles and firmware not tried |

## Building

Requirements: CMake 3.21+ and a C++20 compiler (Visual Studio 2022, GCC 11+ or Clang 14+). Python 3 adds the tests of the tools. SDL2 is looked up on the system, then downloaded and built if missing.

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

On Linux:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Useful options:

| Option | Effect |
| --- | --- |
| `-DTIM_GAME_DATA=<absolute path>` | adds the tests that need your copy of the game |
| `-DTIM_BUILD_SDL=OFF` | builds only the core, `tim-data` and their tests, without SDL2 |
| `-DTIM_FETCH_SDL=OFF` | never downloads SDL2 |
| `-DTIM_SANITIZE=ON` | AddressSanitizer, plus UBSan outside MSVC |

## Useful commands

```powershell
# Identify the game files, then decode every resource
.\build\Release\tim-data.exe --data data check
.\build\Release\tim-data.exe --data data scan

# Open a puzzle directly
.\build\Release\tim-recomp.exe --data data --play 12

# Browse the images, or look at a level
.\build\Release\tim-recomp.exe --data data --viewer
.\build\Release\tim-recomp.exe --data data --level L1.LEV
```

On Linux, the executables are `build/tim-data` and `build/tim-recomp`. For PortMaster, see [`tools/portmaster/port/README.md`](tools/portmaster/port/README.md).

## Reverse engineering with REA

These scripts install Node.js, Ghidra 12.2 and JDK 25 into `.tools/`, without changing any global tool, then unpack the executable and check REA 7.2.0:

```powershell
powershell -ExecutionPolicy Bypass -File tools/setup_rea_node.ps1
powershell -ExecutionPolicy Bypass -File tools/setup_analysis_tools.ps1
powershell -ExecutionPolicy Bypass -File tools/rea.ps1 doctor --provider ghidra --json
python tools/analysis/unpack_lzexe.py data/TIM.EXE --output analysis/unpacked/TIM.UNPACKED.EXE
```

Analysis output contains decompiled code and is not published in this repository.

## Architecture

- `src/core`: resources, images, fonts, levels and compression, with bounds checking;
- `src/game`: parts, simulation, goals, puzzles, progress and sequence of screens;
- `src/audio`: sound bank, sequencer, AdLib driver and FM synthesis;
- `src/update`: search and installation of the releases of the port, without SDL;
- `src/platform`: SDL2 window, rendering, input and audio — the only place that knows about SDL;
- `tools/native`: the `tim-data` tool; `tools/analysis`: static analysis tools; `tools/portmaster`: AArch64 build and package.

## Versioning

Versions are calculated automatically from [Conventional Commits](https://www.conventionalcommits.org): `fix:` increments the patch version; `feat:` and breaking changes increment the minor version. Every release is built and tested on Windows and Linux. See [docs/RELEASING.md](docs/RELEASING.md) for details.

## Contributing and support

Contributions are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md) for the full guide. To report a bug or suggest an improvement, [open an issue](https://github.com/sebsebseb1982/the-incredible-machine-recomp/issues/new/choose). To support the project financially, see [SPONSORING.md](SPONSORING.md).

## License and rights

New code and documentation are released under the **GNU GPL v3 or later**; see `LICENSE` and `THIRD_PARTY_NOTICES.md`. *The Incredible Machine* and its data remain the property of their respective owners. This project provides no original executable, images, sounds, music or levels, apart from those seen in the screenshots of the PortMaster cover. The PortMaster tools adapted from the reference projects are subject to the same GPL obligations and are credited in the notices.
