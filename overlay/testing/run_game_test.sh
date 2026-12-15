#!/bin/zsh
# Runs Balatro with the OverlayTest mod and writes screenshots + true states to <outdir>.
#   overlay/testing/run_game_test.sh <outdir> [cases per size] [sizes] [seed]
# The game runs with a throwaway HOME, so your own saves and settings are not touched.
set -e
OUT=${1:?outdir}; N=${2:-30}; SIZES=${3:-1512x945}; SEED=${4:-1}
HERE=${0:A:h}
GAME="$HOME/Library/Application Support/Steam/steamapps/common/Balatro"
REAL_MODS="$HOME/Library/Application Support/Balatro/Mods"
mkdir -p "$OUT"; OUT=${OUT:A}
TMP=$(mktemp -d /tmp/overlaytest.XXXXXX)
mkdir -p "$TMP/home/Library/Application Support/Balatro" "$TMP/mods"
ln -s "$REAL_MODS/smods" "$TMP/mods/smods"
ln -s "$HERE/mod/OverlayTest" "$TMP/mods/OverlayTest"
# Same look as your game (contrast, etc.); the driver sets the window size itself.
cp "$HOME/Library/Application Support/Balatro/settings.jkr" "$TMP/home/Library/Application Support/Balatro/" 2>/dev/null || true
rm -f "$OUT"/driver.log
cd "$GAME"
HOME="$TMP/home" LOVELY_MOD_DIR="$TMP/mods" OVERLAY_TEST_OUT="$OUT" OVERLAY_TEST_N=$N OVERLAY_TEST_SIZES=$SIZES \
  OVERLAY_TEST_SEED=$SEED OVERLAY_TEST_QUIT=1 DYLD_INSERT_LIBRARIES="$PWD/liblovely.dylib" ./Balatro.app/Contents/MacOS/love
echo "game exited; temp dir $TMP"
