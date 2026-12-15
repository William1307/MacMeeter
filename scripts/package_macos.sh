#!/usr/bin/env bash
# Builds dist/MacMeeter-<version>.dmg: the app (Apple silicon, ad-hoc signed) with
# the two virtual audio drivers inside Contents/Resources/Drivers.
# Needs Xcode (for the drivers) and the Swift toolchain that comes with it.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
VERSION="$(cat VERSION)"
BUILD="$(git rev-list --count HEAD 2>/dev/null || echo 1)"
# Finder may resolve the layout target by volume name, so a same-named volume must not be mounted.
for v in "/Volumes/MacMeeter $VERSION" "/Volumes/MacMeeter $VERSION "[0-9]*; do
  [ -e "$v" ] && { echo "Eject the mounted 'MacMeeter $VERSION' volume first." >&2; exit 1; }
done
APP="build/MacMeeter.app"

echo "==> Drivers"
driver/build_drivers.sh

echo "==> App"
swift build -c release --arch arm64 --product MacMeeter
BIN_DIR="$(swift build -c release --arch arm64 --show-bin-path)"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/Drivers"
cp "$BIN_DIR/MacMeeter" "$APP/Contents/MacOS/MacMeeter"
sed -e "s/@VERSION@/$VERSION/" -e "s/@BUILD@/$BUILD/" packaging/Info.plist > "$APP/Contents/Info.plist"
cp -R build/drivers/MacMeeterInput.driver build/drivers/MacMeeterOutput.driver "$APP/Contents/Resources/Drivers/"

echo "==> Icon"
ICONSET="build/AppIcon.iconset"
rm -rf "$ICONSET" && mkdir -p "$ICONSET"
for size in 16 32 128 256 512; do
  sips -z $size $size packaging/AppIcon.png --out "$ICONSET/icon_${size}x${size}.png" >/dev/null
  sips -z $((size * 2)) $((size * 2)) packaging/AppIcon.png --out "$ICONSET/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns"

echo "==> Sign (ad hoc)"
codesign --force --sign - --timestamp=none "$APP/Contents/Resources/Drivers/MacMeeterInput.driver"
codesign --force --sign - --timestamp=none "$APP/Contents/Resources/Drivers/MacMeeterOutput.driver"
codesign --force --sign - --timestamp=none "$APP"
codesign --verify --deep --strict "$APP"

echo "==> DMG"
# Window layout; icon positions and window size must match packaging/dmg_background.swift.
STAGE="build/dmg"
rm -rf "$STAGE" && mkdir -p "$STAGE/.background" dist
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
swift packaging/dmg_background.swift build
tiffutil -cathidpicheck build/background.png build/background@2x.png -out "$STAGE/.background/background.tiff"

DMG="dist/MacMeeter-$VERSION.dmg"
RW="build/MacMeeter-rw.dmg"
MNT="$(mktemp -d /tmp/macmeeter-dmg.XXXXXX)"   # own mount point, never a /Volumes path
cleanup() {   # runs under set -e, so every step must succeed
  if [ -n "${WATCHDOG:-}" ]; then pkill -P "$WATCHDOG" 2>/dev/null || true; kill "$WATCHDOG" 2>/dev/null || true; fi
  if [ -n "${ATTACHED:-}" ]; then hdiutil detach "$MNT" -force >/dev/null 2>&1 || true; fi   # only ever our own image
  rmdir "$MNT" 2>/dev/null || true
}
trap cleanup EXIT
rm -f "$DMG" "$RW"
hdiutil create -volname "MacMeeter $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDRW \
  -size "$(( $(du -sm "$STAGE" | cut -f1) + 20 ))m" "$RW" >/dev/null
hdiutil attach "$RW" -mountpoint "$MNT" -noautoopen >/dev/null
ATTACHED=1

# Finder writes the layout to .DS_Store. A watchdog kills osascript if Finder hangs (e.g. on CI).
osascript - "$MNT" <<'APPLESCRIPT' &
on run argv
  with timeout of 60 seconds
    tell application "Finder"
      set d to item (POSIX file (item 1 of argv) as alias)
      open d
      set w to container window of d
      set current view of w to icon view
      set toolbar visible of w to false
      set statusbar visible of w to false
      set bounds of w to {200, 120, 840, 552}
      set o to icon view options of w
      set arrangement of o to not arranged
      set icon size of o to 128
      set text size of o to 13
      set label position of o to bottom
      set shows item info of o to false
      set background picture of o to file ".background:background.tiff" of d
      set position of item "MacMeeter.app" of d to {170, 180}
      set position of item "Applications" of d to {470, 180}
      update d without registering applications
      close w
      open d   -- reopen so Finder rereads and saves the layout
      delay 1
      close container window of d
    end tell
  end timeout
end run
APPLESCRIPT
OSA=$!
( sleep 120 && kill "$OSA" ) >/dev/null 2>&1 &
WATCHDOG=$!
wait "$OSA" || { echo "Finder layout of the DMG window failed" >&2; exit 1; }
pkill -P "$WATCHDOG" 2>/dev/null || true  # stop its sleep so nothing holds the CI log open
laid_out() { grep -qa background.tiff "$MNT/.DS_Store" 2>/dev/null; }
for _ in $(seq 30); do laid_out && break; sleep 1; done
laid_out || { echo "Finder did not save the DMG layout (.DS_Store)" >&2; exit 1; }
rm -rf "$MNT/.fseventsd" "$MNT/.Trashes"
sync
hdiutil detach "$MNT" >/dev/null || { sleep 2; hdiutil detach "$MNT" -force >/dev/null; }   # Spotlight can hold it briefly
ATTACHED=
hdiutil convert "$RW" -format UDZO -imagekey zlib-level=9 -o "$DMG" >/dev/null
rm -f "$RW"
echo "Built $DMG"
