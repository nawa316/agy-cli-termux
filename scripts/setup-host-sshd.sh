#!/data/data/com.termux/files/usr/bin/sh
# Helper script to run on your 64-bit Termux host (e.g. Samsung Note 9 Android 10 or Android 16 tablet)
# so your 32-bit Android 7.1.1 tablet can connect via `agy` (native TUI bridge) over LAN or Tailscale.
set -eu

echo "=== Setting up Termux SSH host for Antigravity CLI ARMv7 Bridge ==="
pkg install -y openssh tmux rsync

if ! pgrep -x sshd >/dev/null 2>&1; then
  sshd
  echo "[OK] Started Termux sshd on port 8022."
else
  echo "[OK] Termux sshd is already running on port 8022."
fi

USER_NAME=$(whoami)
IP_LIST=$(ip -4 addr show 2>/dev/null | awk '/inet / && $2 !~ /^127\./ {sub(/\/.*/, "", $2); print $2}' || true)

echo ""
echo "Host details to enter in 'agy --bridge-setup' on your 32-bit Android 7.1.1 tablet:"
echo "  SSH User : $USER_NAME"
echo "  SSH Port : 8022"
echo "  Host IPs :"
if [ -n "$IP_LIST" ]; then
  for ip in $IP_LIST; do
    echo "    - $ip"
  done
else
  echo "    (run 'ifconfig' or 'tailscale ip -4' to check your IP)"
fi
echo ""
echo "If you haven't set a Termux SSH password yet, run: passwd"
echo "To keep sshd running when the screen turns off, run: termux-wake-lock"
