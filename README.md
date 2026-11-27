# agy-cli-termux

Native **Termux `.deb`** packages for **Google Antigravity CLI (`agy`)** supporting legacy Android devices:

| Target Device | Architecture | Package | Mode |
| --- | --- | --- | --- |
| **Samsung Galaxy Note 9 (Android 10 / API 29)** & Android 7–15 ARM64 | `aarch64` (ARMv8 64-bit) | `agy-cli_<ver>-1_aarch64.deb` | **100% Local Native Engine + Full TUI** (VA39 TCMalloc + Android 10 `faccessat2` seccomp patch + Termux glibc + LSE/QEMU auto-detect) |
| **Legacy Samsung Tablet (Android 7.1.1 / API 25)** & Android 7+ 32-bit | `arm` (`armeabi-v7a` 32-bit) | `agy-cli_<ver>-1_arm.deb` | **Native ARMv7 C TUI Bridge** (< 30 KB, < 5 MB RAM) launching the real interactive `agy` TUI over SSH PTY from your Note 9, Android 16 tablet, Linux PC, or VPS |

---

## Why two architectures?

1. **Android 10 `aarch64` (Samsung Galaxy Note 9, Linux kernel 4.9):**
   - Official Google `agy` binaries assume a **48-bit virtual address space (VA48)** in TCMalloc and emit Linux 5.8+ `faccessat2` syscalls in Go.
   - Android 10 (kernel 4.9) uses a **39-bit virtual address space (VA39)** and blocks `faccessat2` via seccomp (`SIGSYS`).
   - `agy-cli_*_aarch64.deb` bundles the VA39 + `faccessat2`->`faccessat` patched engine (`agy.va39`) together with a native Android API 24 C bootstrapper (`agy`) that strips conflicting Bionic `LD_PRELOAD` libraries, wires Termux's `glibc` loader, TLS CA bundle, and cgo DNS resolver, and automatically checks ARMv8.1 LSE atomics (`getauxval(AT_HWCAP)`). On Note 9 (Snapdragon 845 / Exynos 9810, ARMv8.2-A), it runs **100% natively without QEMU**.

2. **Android 7.1.1 `armv7` (32-bit Samsung tablet):**
   - Google distributes Antigravity CLI strictly as a **closed-source 64-bit binary** (`amd64` / `arm64` only; `android_arm` and `linux_arm` do not exist).
   - A 32-bit ARMv7 kernel cannot execute 64-bit ELF binaries (`ENOEXEC`), and `qemu-user-aarch64` cannot emulate a 64-bit guest on a 32-bit host address space.
   - `agy-cli_*_arm.deb` provides a **native 32-bit ARMv7 Bionic C binary** (`agy`, compiled with NDK API 24, `DT_NEEDED: libc.so` only) that opens the **100% real Antigravity CLI TUI** inside Termux on your 32-bit tablet via SSH PTY multiplexing (`ControlMaster`), optional `tmux` session persistence, and `rsync` workspace syncing — connecting directly to your Note 9, Android 16 tablet, Linux PC, or VPS.

---

## Quick Install (One Command — Auto-Detects `aarch64` & `arm`)

Run this inside Termux on either your **Samsung Note 9 (Android 10 `aarch64`)** or your **Android 7.1.1 32-bit Samsung tablet (`arm`)**:

```sh
curl -fsSL https://raw.githubusercontent.com/nawa316/agy-cli-termux/main/install.sh | bash
```

The installer automatically detects your Termux architecture, installs the required Termux dependencies (`glibc`, `ca-certificates`, `resolv-conf` on `aarch64`; `openssh`, `rsync` on `arm`), verifies the SHA-256 checksum, and installs the matching `.deb` from GitHub Releases.

---

## Manual Installation

### 1. Samsung Note 9 / Legacy Android 7–15 (`aarch64`)

```sh
pkg update && pkg upgrade -y
pkg install -y glibc-repo
pkg install -y glibc ca-certificates resolv-conf
apt install ./agy-cli_1.5.18-1_aarch64.deb

# Verify detected CPU/glibc/TLS/DNS environment
agy --termux-info

# Launch full interactive Antigravity CLI TUI
agy
```

> **Older ARMv8.0-A CPUs (without LSE atomics):** If `agy --termux-info` reports `CPU LSE Atomics: no`, install QEMU user emulation once:
> ```sh
> pkg install -y qemu-user-aarch64
> ```
> Samsung Galaxy Note 9 (Snapdragon 845 / Exynos 9810) **has** LSE atomics and runs natively without QEMU.

---

### 2. Legacy Samsung Tablet — Android 7.1.1 32-bit (`arm` / `armeabi-v7a`)

#### Step A: On your 64-bit host (e.g., Samsung Note 9, Android 16 tablet, or Linux PC)
If using a Termux 64-bit device (Note 9 / Android 16 tablet) as host:
```sh
sh scripts/setup-host-sshd.sh
```
(Or on Linux PC, ensure `sshd` is running on port 22 and `agy` is installed in `~/.local/bin/agy`.)

#### Step B: On your 32-bit Android 7.1.1 Samsung tablet (Termux `arm`)
```sh
pkg update && pkg upgrade -y
pkg install -y openssh rsync
apt install ./agy-cli_1.5.18-1_arm.deb

# Interactive 1-time setup wizard (enter IP/Tailscale of Note 9 or PC)
agy --bridge-setup

# Copy SSH key once for instant passwordless launch
ssh-keygen -t ed25519
ssh-copy-id -p 8022 <user>@<host-ip>

# Check connection & remote agy version
agy --bridge-status

# Launch full Antigravity CLI TUI natively in Termux!
agy
```

#### Syncing local tablet files with the remote host
```sh
agy --bridge-sync push ~/my-project   # Push tablet files -> 64-bit host
agy                                   # Run Antigravity CLI TUI
agy --bridge-sync pull ~/my-project   # Pull edits <- 64-bit host
```

---

## Building from Source (Linux x86_64 host)

### Prerequisites
- Linux `x86_64` host with `curl`, `tar`, `python3`, `dpkg-deb`, `readelf`, `xz`
- Android NDK r26/r27 (`ANDROID_NDK_HOME`)

### Build both `.deb` packages

```sh
ANDROID_NDK_HOME=~/Android/Sdk/ndk/27.0.12077973 sh scripts/build-all.sh
```

Output:
- `out/agy-cli_1.5.18-1_aarch64.deb` (+ `.sha256`)
- `out/agy-cli_1.5.18-1_arm.deb` (+ `.sha256`)

---

## Credits & License

- VA39 TCMalloc & `faccessat2` seccomp patch methodology pioneered by `@hjotha`, `@Brajesh2022`, and [wallentx/antigravity-cli-termux](https://github.com/wallentx/antigravity-cli-termux).
- Antigravity CLI binary is copyright Google LLC and subject to Google's [Terms of Service](https://antigravity.google/terms).
- Build scripts, C bootstrapper, and ARMv7 native bridge in this repository are MIT-licensed (see [LICENSE](LICENSE)).
