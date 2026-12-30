#!/bin/bash
# PORTMASTER: tim-recomp.zip, The Incredible Machine.sh
# Requires the user's own The Incredible Machine DOS 1.0 data.

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

controlfolder=""
for candidate in \
  /opt/system/Tools/PortMaster \
  /opt/tools/PortMaster \
  "$XDG_DATA_HOME/PortMaster" \
  /roms/ports/PortMaster
do
  if [ -f "$candidate/control.txt" ]; then
    controlfolder="$candidate"
    break
  fi
done
if [ -z "$controlfolder" ]; then
  echo "PortMaster control.txt was not found." >&2
  exit 1
fi

# shellcheck source=/dev/null
source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

gamedir="/$directory/ports/tim-recomp"
mkdir -p "$gamedir/data" "$gamedir/conf" || exit 1
cd "$gamedir" || exit 1
> "$gamedir/log.txt" && exec > >(tee "$gamedir/log.txt") 2>&1

export XDG_DATA_HOME="$gamedir/conf"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export LD_LIBRARY_PATH="$gamedir/libs.${DEVICE_ARCH}:$LD_LIBRARY_PATH"

chmod +x "$gamedir/tim-recomp.aarch64" "$gamedir/tim-data.aarch64"
"$gamedir/tim-recomp.aarch64" --version

# DOS filenames are case-insensitive. Check the required original inputs before
# starting the reconstruction; no original files are supplied in the package.
# The levels are stored in the archives. TIM.EXE is not used; TIM.CFG (progress of
# the DOS copy) and loose *.TIM machines are optional.
shopt -s nullglob nocaseglob
missing=0
for required in RESOURCE.MAP RESOURCE.001 RESOURCE.002 RESOURCE.003 RESOURCE.004; do
  found=0
  for match in "$gamedir/data"/$required; do
    if [ -f "$match" ]; then
      found=1
      break
    fi
  done
  if [ "$found" -eq 0 ]; then
    echo "Missing required original file: $required"
    missing=1
  fi
done
shopt -u nullglob nocaseglob
if [ "$missing" -ne 0 ]; then
  pm_message "Copy your The Incredible Machine DOS 1.0 files to ports/tim-recomp/data. See log.txt."
  sleep 8
  pm_finish
  exit 1
fi

# Only the exit hotkey of the system (M + Start on muOS): the game reads the
# controller itself. Never add -c: gptokeyb would then also type keys.
$GPTOKEYB "tim-recomp.aarch64" &
pm_platform_helper "$gamedir/tim-recomp.aarch64"
"$gamedir/tim-recomp.aarch64" --data "$gamedir/data" --saves "$gamedir/conf" --fullscreen
status=$?
pm_finish
exit "$status"
