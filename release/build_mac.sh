#!/bin/zsh
# Builds the macOS release: dist/BalatroOverlay-<version>-macOS-arm64.zip, a self-contained BalatroOverlay.app
# (Apple Silicon, macOS 14+) with the solver inside Contents/Resources/solver: v2, v2e, erratic/mkprob and the
# cache/*.prob problem files. Binaries target any Apple Silicon Mac (-mcpu=apple-m1), not just this one.
# Usage: release/build_mac.sh <version>       e.g. release/build_mac.sh 1.0.0
set -e
VER=${1:?usage: release/build_mac.sh <version>}
cd "${0:A:h}/.."
for d in Standard Abandoned Plasma Checkered; do [ -f cache/$d.prob ] || { echo "missing cache/$d.prob (export_problems.py)"; exit 1; }; done
OUT=dist/mac; rm -rf $OUT; mkdir -p $OUT
APP=$OUT/BalatroOverlay.app
SOL=$APP/Contents/Resources/solver
mkdir -p $APP/Contents/MacOS $SOL/cache $SOL/erratic
CF=(-O3 -mcpu=apple-m1 -Wall -Wextra -Werror)
clang $CF -o $SOL/v2 v2.c -lm
clang $CF -DERRATIC -o $SOL/v2e v2.c -lm
clang $CF -o $SOL/erratic/mkprob erratic/mkprob.c
cp cache/{Standard,Abandoned,Plasma,Checkered}.prob $SOL/cache/
swiftc -O -target arm64-apple-macos14.0 -o $APP/Contents/MacOS/BalatroOverlay overlay/Sources/*.swift
cat > $APP/Contents/Info.plist <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>local.balatro-overlay</string>
  <key>CFBundleName</key><string>BalatroOverlay</string>
  <key>CFBundleExecutable</key><string>BalatroOverlay</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$VER</string>
  <key>CFBundleVersion</key><string>$VER</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
</dict></plist>
PLIST
# No Developer ID here: ad-hoc signature (inner binaries first, then the app). Users clear quarantine once (README).
for b in $SOL/v2 $SOL/v2e $SOL/erratic/mkprob; do codesign --force --sign - $b; done
codesign --force --sign - --identifier local.balatro-overlay $APP
codesign --verify --deep --strict $APP
ZIP=dist/BalatroOverlay-$VER-macOS-arm64.zip
rm -f $ZIP
ditto -c -k --keepParent $APP $ZIP
shasum -a 256 $ZIP
echo "built $ZIP"
