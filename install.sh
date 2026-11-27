#!/usr/bin/env bash
# One-line Termux installer for nawa316/agy-cli-termux
# Supports:
#   - aarch64 (Android 7-16, incl. Samsung Galaxy Note 9 Android 10): Native VA39 engine + full TUI
#   - arm     (Android 7.0+ 32-bit, incl. Android 7.1.1 tablets):     Native ARMv7 C TUI bridge
#
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/nawa316/agy-cli-termux/main/install.sh | bash
set -euo pipefail

REPO="nawa316/agy-cli-termux"
DEFAULT_TAG="v1.5.18"
PACKAGE_REVISION="1"
PREFIX="${PREFIX:-/data/data/com.termux/files/usr}"

if [ -t 1 ]; then
  C_GREEN='\033[1;32m'
  C_YELLOW='\033[1;33m'
  C_RED='\033[1;31m'
  C_CYAN='\033[1;36m'
  C_RESET='\033[0m'
else
  C_GREEN='' C_YELLOW='' C_RED='' C_CYAN='' C_RESET=''
fi

info() { printf "${C_CYAN}[agy-install]${C_RESET} %s\n" "$*"; }
ok()   { printf "${C_GREEN}[agy-install]${C_RESET} %s\n" "$*"; }
warn() { printf "${C_YELLOW}[agy-install]${C_RESET} %s\n" "$*" >&2; }
die()  { printf "${C_RED}[agy-install] Error:${C_RESET} %s\n" "$*" >&2; exit 1; }

if [ ! -d "$PREFIX" ] || ! command -v dpkg >/dev/null 2>&1; then
  die "This installer must be run inside Termux on Android."
fi

# Detect Termux dpkg architecture
ARCH=""
if command -v dpkg >/dev/null 2>&1; then
  ARCH="$(dpkg --print-architecture 2>/dev/null || true)"
fi
if [ -z "$ARCH" ]; then
  case "$(uname -m)" in
    aarch64|arm64) ARCH="aarch64" ;;
    armv7*|armv8l|arm) ARCH="arm" ;;
    *) ARCH="$(uname -m)" ;;
  esac
fi

case "$ARCH" in
  aarch64)
    info "Detected Termux architecture: aarch64 (64-bit ARMv8 — native VA39 engine + TUI)"
    ;;
  arm)
    info "Detected Termux architecture: arm (32-bit ARMv7 — native TUI bridge for Android 7+)"
    ;;
  *)
    die "Unsupported architecture '$ARCH'. Supported Termux architectures: aarch64, arm."
    ;;
esac

# Resolve latest release tag from GitHub API (allow override via AGY_TAG)
TAG="${AGY_TAG:-}"
if [ -z "$TAG" ]; then
  info "Checking latest release of $REPO..."
  TAG="$(curl -fsSL "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null \
    | sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' \
    | head -n 1 || true)"
  if [ -z "$TAG" ]; then
    warn "Could not query GitHub Releases API; falling back to ${DEFAULT_TAG}."
    TAG="$DEFAULT_TAG"
  fi
fi
VERSION="${TAG#v}"
DEB_NAME="agy-cli_${VERSION}-${PACKAGE_REVISION}_${ARCH}.deb"
BASE_URL="https://github.com/${REPO}/releases/download/${TAG}"

info "Target release: ${TAG} (${DEB_NAME})"

# Install required Termux packages per architecture
info "Installing required Termux dependencies..."
if command -v pkg >/dev/null 2>&1; then
  pkg update -y || true
  if [ "$ARCH" = "aarch64" ]; then
    pkg install -y glibc-repo || true
    pkg install -y glibc ca-certificates resolv-conf curl
    if ! grep -qw "atomics" /proc/cpuinfo 2>/dev/null; then
      warn "CPU does not report ARMv8.1 LSE atomics; installing qemu-user-aarch64 fallback..."
      pkg install -y qemu-user-aarch64 || warn "Could not install qemu-user-aarch64 automatically."
    fi
  else
    pkg install -y openssh ca-certificates curl
    pkg install -y rsync || warn "Optional package 'rsync' could not be installed (workspace sync optional)."
  fi
else
  warn "'pkg' command not found; skipping automatic Termux dependency installation."
fi

# Download .deb and verify sha256
TMPDIR_WORK="$(mktemp -d "${TMPDIR:-$PREFIX/tmp}/agy-install.XXXXXX")"
trap 'rm -rf "$TMPDIR_WORK"' EXIT

info "Downloading ${DEB_NAME}..."
curl -fL --progress-bar "${BASE_URL}/${DEB_NAME}" -o "${TMPDIR_WORK}/${DEB_NAME}"

if curl -fsSL "${BASE_URL}/${DEB_NAME}.sha256" -o "${TMPDIR_WORK}/${DEB_NAME}.sha256" 2>/dev/null; then
  if command -v sha256sum >/dev/null 2>&1; then
    info "Verifying SHA-256 checksum..."
    (cd "$TMPDIR_WORK" && sha256sum -c "${DEB_NAME}.sha256")
  fi
else
  warn "Checksum file not found for ${DEB_NAME}; skipping SHA-256 check."
fi

info "Installing ${DEB_NAME}..."
if ! dpkg -i "${TMPDIR_WORK}/${DEB_NAME}"; then
  info "Resolving any missing dependencies via apt..."
  apt-get install -f -y
fi

echo ""
ok "Antigravity CLI (${TAG}, ${ARCH}) installed successfully!"
if [ "$ARCH" = "aarch64" ]; then
  echo "  Inspect device: agy --termux-info"
  echo "  Launch TUI:     agy"
else
  echo "  1-time setup:   agy --bridge-setup"
  echo "  Check host:     agy --bridge-status"
  echo "  Launch TUI:     agy"
fi
