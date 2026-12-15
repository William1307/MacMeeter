#!/usr/bin/env bash
# Builds dist/MacMeeter-<version>.dmg: the app (Apple silicon, ad-hoc signed) with
# the two virtual audio drivers inside Contents/Resources/Drivers.
# Needs Xcode (for the drivers) and the Swift toolchain that comes with it.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
VERSION="$(cat VERSION)"
BUILD="$(git rev-list --count HEAD 2>/dev/null || echo 1)"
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
STAGE="build/dmg"
rm -rf "$STAGE" && mkdir -p "$STAGE" dist
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
DMG="dist/MacMeeter-$VERSION.dmg"
rm -f "$DMG"
hdiutil create -volname "MacMeeter $VERSION" -srcfolder "$STAGE" -ov -format UDZO "$DMG" >/dev/null
echo "Built $DMG"
