#!/usr/bin/env bash
# Developer helper: installs (or with --uninstall, removes) the MacMeeter drivers
# built by build_drivers.sh, then restarts CoreAudio. Asks for your password (sudo).
# The app does the same thing from its "Install Audio Driver" button.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HAL="/Library/Audio/Plug-Ins/HAL"
DRIVERS=(MacMeeterInput.driver MacMeeterOutput.driver)

for d in "${DRIVERS[@]}"; do
  sudo rm -rf "$HAL/$d"
done

if [ "${1:-}" != "--uninstall" ]; then
  sudo mkdir -p "$HAL"
  for d in "${DRIVERS[@]}"; do
    if [ ! -d "$ROOT/build/drivers/$d" ]; then
      echo "Missing build/drivers/$d. Run driver/build_drivers.sh first." >&2
      exit 1
    fi
    sudo cp -R "$ROOT/build/drivers/$d" "$HAL/$d"
    sudo xattr -dr com.apple.quarantine "$HAL/$d" 2>/dev/null || true
    sudo chown -R root:wheel "$HAL/$d"
  done
fi

sudo killall -9 coreaudiod 2>/dev/null || true
echo "Done. CoreAudio restarted."
