# The Incredible Machine — PortMaster

A C++20 reconstruction of the engine of *The Incredible Machine* DOS 1.0. It has
been played briefly on an Anbernic RG40XX H with muOS (SDL 2.28.5, 640x480): one
puzzle solved, progress saved, about 10 ms of work per picture. Other consoles and
firmware, and long sessions, have not been tried yet.

Apart from the screenshots of its cover, no original code, artwork, sound, levels,
or other proprietary game data are included.

## Required original data

You must legally obtain your own *The Incredible Machine* DOS 1.0 files and copy
them to `ports/tim-recomp/data/`:

- `RESOURCE.MAP`
- `RESOURCE.001`, `RESOURCE.002`, `RESOURCE.003`, and `RESOURCE.004`

`TIM.EXE` is not used at run time. Two kinds of files are optional: `TIM.CFG`, whose
progress is taken over the first time, and your saved `*.TIM` machines, which the file
dialog also lists.

The launcher checks these inputs case-insensitively, creates `data/` and `conf/`,
and writes `log.txt`: version, controller, display, sound, and the time spent on
each picture once the game is quit from its control panel. It then runs:

```sh
tim-recomp.aarch64 --data "$gamedir/data" --saves "$gamedir/conf" --fullscreen
```

The game's exit status is returned after `pm_finish`.

The 87 puzzles, the freeform mode, the menus, music, sound effects and saved progress
are implemented. Progress and new machines are written to `conf/`, never to `data/`.
Controls:

| Button | Action |
|---|---|
| Stick, D-pad | Move the cursor |
| A | Click: choose, take, place, attach |
| B | Return the part to the bin; go back in menus |
| X, Y | Flip the part |
| L1, R1 | Width of the part; otherwise scroll the parts bin |
| L2, R2 | Height of the part; otherwise scroll the parts bin |
| Start | Run or stop the machine |
| Select | Control panel, where the red sign quits |
| M + Start, or Select + Start | Leave the game |

## Manual installation

1. Copy `The Incredible Machine.sh` to `ROMS/Ports/` and the `tim-recomp/`
   directory to `ports/` on the same SD card. Restart the front-end if needed.
2. Copy the required original DOS 1.0 files into `ports/tim-recomp/data/`.
   `data/PUT_GAME_DATA_HERE.txt` is only an instruction placeholder.
3. Test on the target device and consult `ports/tim-recomp/log.txt` for errors.

## Updates

If you agree, the game looks for a new version on GitHub when it starts, and can install
it over Wi-Fi. `data/` and `conf/` are never touched. The launcher
`The Incredible Machine.sh` is not updated. If the search fails, `log.txt` says why. To
change your answer, delete `conf/tim-recomp.cfg`: the game asks again.

Version 0.3.1 and earlier cannot update themselves on a handheld: install the next one
by hand.

## Artwork

`cover.png` and `screenshot.png` are made of screenshots of this port running with
the original files; the pictures in them belong to the owners of the game.
PortMaster copies them to the catalogue of muOS, which shows them in the list of
ports. After an install by hand, copy them yourself, both renamed to
`The Incredible Machine.png`: `cover.png` to
`MUOS/info/catalogue/External - Ports/box/` and `screenshot.png` to `preview/`
beside it.

`tools/portmaster/make_art.py` builds the cover from the screenshots.

## Build and package

From the project root, with CMake and Python installed:

```sh
python -m pip install -r tools/requirements-portmaster.txt
python tools/portmaster/build.py --version 0.1.0
python tools/portmaster/inspect_elf.py build-portmaster/tim-recomp --require-sdl --require-stripped --max-glibc 2.28
python tools/portmaster/inspect_elf.py build-portmaster/tim-data --require-stripped --max-glibc 2.28
python tools/portmaster/package.py
```

The build targets `aarch64-linux-gnu.2.28`, uses pinned SDL 2.0.12 headers and a
link-only stub with SONAME `libSDL2-2.0.so.0`, and expects the device to provide
SDL2 and glibc. The stub is never packaged. Release binaries use the static Zig
C++/runtime support, have no build RPATH/RUNPATH, and are stripped at link time.
Packaging rejects dynamic libstdc++/libc++ dependencies, symbol requirements newer
than glibc 2.28, stale build hashes, embedded build paths, and proprietary input
files.

The expected CMake cache interface is `TIM_BUILD_SDL`, `TIM_BUILD_TESTS`,
`TIM_VERSION`, `TIM_SDL2_STUB_LIB`, and `TIM_SDL2_HEADERS`; targets `tim-recomp`
and `tim-data` must place their Linux AArch64 outputs at the build root (the build
script also sets `CMAKE_RUNTIME_OUTPUT_DIRECTORY`). The ZIP has sorted entries and
fixed timestamps/permissions so identical inputs produce identical bytes.

See `tools/portmaster/THIRD_PARTY_NOTICES.md` in the source tree and the packaged
`tim-recomp/licenses/` directory for reference-tool attribution and runtime
license notices.
