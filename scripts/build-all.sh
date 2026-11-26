#!/bin/sh
# Builds BOTH Termux .deb packages:
#   1. out/agy-cli_<ver>-<rev>_aarch64.deb  (Android 7–16 64-bit ARMv8, incl. Samsung Note 9 Android 10)
#   2. out/agy-cli_<ver>-<rev>_arm.deb      (Android 7.0+ 32-bit ARMv7 native TUI bridge, incl. Android 7.1.1 tablet)
set -eu

HERE=$(cd "$(dirname "$0")/.." && pwd)

echo "=== [1/2] Building Termux aarch64 .deb (Android 7-16 / Note 9 Android 10) ==="
sh "$HERE/scripts/build-arm64.sh"

echo "=== [2/2] Building Termux arm (armv7a) .deb (Android 7.1.1 32-bit native TUI bridge) ==="
sh "$HERE/scripts/build-arm32.sh"

echo "=== All packages built ==="
ls -lh "${OUT_DIR:-$HERE/out}"/agy-cli_*.deb
