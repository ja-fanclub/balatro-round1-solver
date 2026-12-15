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
codesign --force --sign - --identifier local.balatro-overlay "$APP"
echo "built $PWD/$APP"
