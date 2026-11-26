#!/bin/sh
# Builds the native Termux arm (32-bit ARMv7a, Android 7.0+ / API 24+) .deb package
# for Antigravity CLI TUI Bridge (for legacy 32-bit Android 7.1.1 tablets).
#
# Usage:
#   ANDROID_NDK_HOME=~/Android/Sdk/ndk/27.0.12077973 sh scripts/build-arm32.sh
set -eu

HERE=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=../versions.env
. "$HERE/versions.env"

ANDROID_API="${ANDROID_API:-24}"
OUT_DIR="${OUT_DIR:-$HERE/out}"
WORK_DIR="${WORK_DIR:-$HERE/work}"

if [ -z "${ANDROID_NDK_HOME:-}" ]; then
  for candidate in \
    "${ANDROID_NDK_ROOT:-}" \
    "$HOME/Android/Sdk/ndk/"* \
    "/usr/local/lib/android/sdk/ndk/"* \
    "/opt/android-ndk"*; do
    if [ -d "$candidate/toolchains/llvm/prebuilt" ]; then
      ANDROID_NDK_HOME="$candidate"
      break
    fi
  done
fi

if [ -z "${ANDROID_NDK_HOME:-}" ] || [ ! -d "$ANDROID_NDK_HOME" ]; then
  echo "Error: ANDROID_NDK_HOME not found. Set ANDROID_NDK_HOME to your Android NDK directory." >&2
  exit 1
fi

CC=$(ls "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/armv7a-linux-androideabi"${ANDROID_API}"-clang 2>/dev/null | head -1)
STRIP=$(ls "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/llvm-strip 2>/dev/null | head -1)
if [ -z "$CC" ] || [ ! -x "$CC" ]; then
  echo "Error: armv7a-linux-androideabi${ANDROID_API}-clang not found under $ANDROID_NDK_HOME" >&2
  exit 1
fi

STAGE_WORK="$WORK_DIR/arm32"
mkdir -p "$STAGE_WORK" "$OUT_DIR"

echo "[build-arm32] cross-compiling native Android API $ANDROID_API armv7a TUI bridge..."
BRIDGE_BIN="$STAGE_WORK/agy"
"$CC" -O2 -Wall -Wextra -Werror -fPIE -pie \
  -DAGY_TERMUX_VERSION="\"${AGY_VERSION}\"" \
  -o "$BRIDGE_BIN" "$HERE/src/arm32/agy_bridge.c"
if [ -n "$STRIP" ] && [ -x "$STRIP" ]; then
  "$STRIP" "$BRIDGE_BIN"
fi

if command -v readelf >/dev/null 2>&1; then
  echo "[build-arm32] auditing ARMv7a ELF:"
  readelf -h "$BRIDGE_BIN" | grep -E "Class:|Machine:|Flags:|Type:"
  NEEDED=$(readelf -d "$BRIDGE_BIN" | awk '/\(NEEDED\)/ {print $5}')
  echo "[build-arm32] DT_NEEDED: $NEEDED"
  if echo "$NEEDED" | grep -qvE '^\[(libc\.so|libdl\.so|libm\.so)\]$'; then
    echo "Error: unexpected DT_NEEDED library in $BRIDGE_BIN: $NEEDED" >&2
    exit 1
  fi
fi

# Package Termux arm (armeabi-v7a) .deb
DEB_ROOT="$STAGE_WORK/deb-root"
PREFIX_DIR="$DEB_ROOT/data/data/com.termux/files/usr"
rm -rf "$DEB_ROOT"
mkdir -p "$PREFIX_DIR/bin" "$DEB_ROOT/DEBIAN"

cp "$BRIDGE_BIN" "$PREFIX_DIR/bin/agy"
chmod 755 "$PREFIX_DIR/bin/agy"

INSTALLED_SIZE=$(du -sk "$DEB_ROOT/data" | cut -f1)

cat > "$DEB_ROOT/DEBIAN/control" <<EOF
Package: agy-cli
Version: ${AGY_VERSION}-${PACKAGE_REVISION}
Architecture: arm
Maintainer: agy-cli-termux contributors <https://github.com/nawa316/agy-cli-termux>
Installed-Size: ${INSTALLED_SIZE}
Depends: openssh
Recommends: rsync
Section: devel
Priority: optional
Homepage: https://github.com/nawa316/agy-cli-termux
Description: Google Antigravity CLI native TUI bridge for Termux armv7a (Android 7+)
 Native 32-bit ARMv7 Bionic binary (< 30 KB, < 5 MB RAM) that runs inside Termux
 on legacy 32-bit Android 7.1.1 devices and launches the full interactive
 Antigravity CLI TUI over SSH PTY from any 64-bit host (such as a Samsung Note 9
 running agy-cli aarch64, an Android 16 tablet, a Linux PC, or a VPS).
 Includes interactive setup wizard, ControlMaster fast reconnect, optional tmux
 persistence, and rsync workspace sync.
EOF

cat > "$DEB_ROOT/DEBIAN/postinst" <<'EOF'
#!/data/data/com.termux/files/usr/bin/sh
set -e
echo "[agy-cli] Installed Antigravity CLI native ARMv7 TUI Bridge (Android API 24+)."
echo "[agy-cli] Run 'agy --bridge-setup' to connect to your 64-bit host (Note 9 / PC / VPS)."
exit 0
EOF
chmod 755 "$DEB_ROOT/DEBIAN/postinst"

OUT_DEB="$OUT_DIR/agy-cli_${AGY_VERSION}-${PACKAGE_REVISION}_arm.deb"
dpkg-deb --root-owner-group -Zxz --build "$DEB_ROOT" "$OUT_DEB"
(cd "$OUT_DIR" && sha256sum "$(basename "$OUT_DEB")" > "$(basename "$OUT_DEB").sha256")
echo "[build-arm32] OK: $OUT_DEB ($(du -h "$OUT_DEB" | cut -f1))"
