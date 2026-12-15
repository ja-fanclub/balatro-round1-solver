#!/bin/zsh
# Builds BalatroOverlay.app (Dock icon + menu-bar item) next to this script.
set -e
cd "${0:A:h}"
APP=BalatroOverlay.app
mkdir -p "$APP/Contents/MacOS"
swiftc -O -target arm64-apple-macos14.0 -o "$APP/Contents/MacOS/BalatroOverlay" Sources/*.swift
cat > "$APP/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>local.balatro-overlay</string>
  <key>CFBundleName</key><string>BalatroOverlay</string>
  <key>CFBundleExecutable</key><string>BalatroOverlay</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.1</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
</dict></plist>
PLIST
# Sign with the local certificate if it exists: its signature stays the same across rebuilds, so macOS
# keeps the Screen Recording permission. Without it, an ad-hoc signature (re-asks after every build).
IDENTITY="BalatroOverlay Local Signing"
if security find-certificate -c "$IDENTITY" >/dev/null 2>&1; then
  codesign --force --sign "$IDENTITY" --identifier local.balatro-overlay "$APP"
else
  echo "note: no '$IDENTITY' certificate; signing ad hoc (see README: Stable signing)"
  codesign --force --sign - --identifier local.balatro-overlay "$APP"
fi
echo "built $PWD/$APP"
