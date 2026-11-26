#!/bin/sh
# Builds the native Termux aarch64 .deb package for Antigravity CLI (Android 7.0 – 16 / API 24+),
# including Samsung Galaxy Note 9 (Android 10 / kernel 4.9 VA39 + seccomp).
#
# Usage:
#   ANDROID_NDK_HOME=~/Android/Sdk/ndk/27.0.12077973 sh scripts/build-arm64.sh
#
# Optional overrides:
#   UPSTREAM_TARBALL  Path to pre-downloaded cli_linux_arm64.tar.gz
#   OUT_DIR           Output directory (default: out)
#   WORK_DIR          Working directory (default: work)
#   ANDROID_API       Minimum Android API level for C bootstrapper (default: 24)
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

CC=$(ls "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/aarch64-linux-android"${ANDROID_API}"-clang 2>/dev/null | head -1)
STRIP=$(ls "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/llvm-strip 2>/dev/null | head -1)
if [ -z "$CC" ] || [ ! -x "$CC" ]; then
  echo "Error: aarch64-linux-android${ANDROID_API}-clang not found under $ANDROID_NDK_HOME" >&2
  exit 1
fi

STAGE_WORK="$WORK_DIR/arm64"
mkdir -p "$STAGE_WORK" "$OUT_DIR"

TARBALL="${UPSTREAM_TARBALL:-$STAGE_WORK/cli_linux_arm64.tar.gz}"
if [ ! -f "$TARBALL" ]; then
  echo "[build-arm64] querying manifest $AGY_MANIFEST_ARM64_URL..."
  MANIFEST=$(curl -fsSL "$AGY_MANIFEST_ARM64_URL")
  VERSION=$(printf '%s' "$MANIFEST" | python3 -c 'import json,sys; print(json.load(sys.stdin)["version"])')
  URL=$(printf '%s' "$MANIFEST" | python3 -c 'import json,sys; print(json.load(sys.stdin)["url"])')
  AGY_VERSION="$VERSION"
  echo "[build-arm64] downloading Antigravity CLI v$AGY_VERSION ($URL)..."
  curl -fL -o "$TARBALL" "$URL"
fi

echo "[build-arm64] extracting upstream linux_arm64 binary..."
rm -rf "$STAGE_WORK/extracted"
mkdir -p "$STAGE_WORK/extracted"
tar -xzf "$TARBALL" -C "$STAGE_WORK/extracted"

RAW_BIN=""
for candidate in "$STAGE_WORK/extracted/antigravity" "$STAGE_WORK/extracted/agy"; do
  if [ -f "$candidate" ]; then
    RAW_BIN="$candidate"
    break
  fi
done
if [ -z "$RAW_BIN" ]; then
  echo "Error: could not find extracted antigravity/agy binary in $STAGE_WORK/extracted" >&2
  exit 1
fi

echo "[build-arm64] applying VA39 TCMalloc + Android 10 seccomp (faccessat2) patches..."
PATCHED_BIN="$STAGE_WORK/agy.va39"
python3 "$HERE/scripts/patch-va39.py" "$RAW_BIN" "$PATCHED_BIN"

echo "[build-arm64] cross-compiling native Android API $ANDROID_API aarch64 C bootstrapper..."
BOOT_BIN="$STAGE_WORK/agy"
"$CC" -O2 -Wall -Wextra -Werror -fPIE -pie \
  -DAGY_TERMUX_VERSION="\"${AGY_VERSION}\"" \
  -o "$BOOT_BIN" "$HERE/src/arm64/agy_bootstrap.c"
if [ -n "$STRIP" ] && [ -x "$STRIP" ]; then
  "$STRIP" "$BOOT_BIN"
fi

if command -v readelf >/dev/null 2>&1; then
  echo "[build-arm64] auditing bootstrapper ELF:"
  readelf -h "$BOOT_BIN" | grep -E "Class:|Machine:|Type:"
  readelf -d "$BOOT_BIN" | grep "(NEEDED)" || true
fi

# Package Termux aarch64 .deb
DEB_ROOT="$STAGE_WORK/deb-root"
PREFIX_DIR="$DEB_ROOT/data/data/com.termux/files/usr"
rm -rf "$DEB_ROOT"
mkdir -p "$PREFIX_DIR/bin" "$PREFIX_DIR/lib/agy-cli" "$DEB_ROOT/DEBIAN"

cp "$BOOT_BIN" "$PREFIX_DIR/bin/agy"
cp "$PATCHED_BIN" "$PREFIX_DIR/lib/agy-cli/agy.va39"
chmod 755 "$PREFIX_DIR/bin/agy" "$PREFIX_DIR/lib/agy-cli/agy.va39"

INSTALLED_SIZE=$(du -sk "$DEB_ROOT/data" | cut -f1)

cat > "$DEB_ROOT/DEBIAN/control" <<EOF
Package: agy-cli
Version: ${AGY_VERSION}-${PACKAGE_REVISION}
Architecture: aarch64
Maintainer: agy-cli-termux contributors <https://github.com/nawa316/agy-cli-termux>
Installed-Size: ${INSTALLED_SIZE}
Depends: glibc, ca-certificates, resolv-conf
Recommends: openssh, tmux
Suggests: qemu-user-aarch64
Section: devel
Priority: optional
Homepage: https://github.com/nawa316/agy-cli-termux
Description: Google Antigravity CLI (TUI) for Termux aarch64 (Android 7–16)
 Native Termux build of Antigravity CLI ${AGY_VERSION} patched for Android legacy
 ARM64 kernels (VA39 TCMalloc + Android 10 seccomp faccessat2 compatibility),
 such as Samsung Galaxy Note 9 (Android 10) and Android 7–15 ARM64 devices.
 Includes automatic ARMv8.1 LSE detection with optional qemu-aarch64 fallback.
EOF

cat > "$DEB_ROOT/DEBIAN/postinst" <<'EOF'
#!/data/data/com.termux/files/usr/bin/sh
set -e
PREFIX="/data/data/com.termux/files/usr"
echo "[agy-cli] Installed Antigravity CLI for Termux aarch64."
if [ ! -x "$PREFIX/glibc/lib/ld-linux-aarch64.so.1" ]; then
  echo "[agy-cli] Missing glibc runtime. Run: pkg install glibc-repo && pkg install glibc"
fi
if ! grep -q "atomics" /proc/cpuinfo 2>/dev/null; then
  if [ ! -x "$PREFIX/bin/qemu-aarch64" ]; then
    echo "[agy-cli] Notice: CPU lacks ARMv8.1 LSE atomics. Install fallback with: pkg install qemu-user-aarch64"
  fi
fi
echo "[agy-cli] Run 'agy --termux-info' to inspect your device, or 'agy' to start the TUI."
exit 0
EOF
chmod 755 "$DEB_ROOT/DEBIAN/postinst"

OUT_DEB="$OUT_DIR/agy-cli_${AGY_VERSION}-${PACKAGE_REVISION}_aarch64.deb"
dpkg-deb --root-owner-group -Zxz --build "$DEB_ROOT" "$OUT_DEB"
(cd "$OUT_DIR" && sha256sum "$(basename "$OUT_DEB")" > "$(basename "$OUT_DEB").sha256")
echo "[build-arm64] OK: $OUT_DEB ($(du -h "$OUT_DEB" | cut -f1))"
