#!/usr/bin/env python3
"""Apply Android legacy kernel compatibility patches to Antigravity CLI linux_arm64 binary.

Patches applied:
  1. TCMalloc VA48 -> VA39 bitfield/mask/mmap rewrites for Android kernels with 39-bit VA
     (such as Samsung Galaxy Note 9 Android 10 / Linux 4.9, and Android 7-13 ARM64 kernels).
  2. Go runtime faccessat2 (syscall 439) -> faccessat (syscall 48) rewrite to avoid SIGSYS
     under Android 10 and earlier seccomp policies.

Based on community VA39/seccomp discoveries (@hjotha, @Brajesh2022, wallentx/antigravity-cli-termux).
"""

import pathlib
import shutil
import struct
import sys


WORD_REWRITES = {
    0xD2C20009: 0xD2C00409,
    0xD2C2000A: 0xD2C0040A,
    0xF2C20008: 0xF2DFF408,
    0xF2C20009: 0xF2DFF409,
    0xD2C10009: 0xD2C00209,
    0xD2C1000A: 0xD2C0020A,
    0xF2C38008: 0xF2DFF708,
    0xF2C38009: 0xF2DFF709,
    0x92560A6C: 0x925D0A6C,
    0x92560A6A: 0x925D0A6A,
    0xD2C3000D: 0xD2C0060D,
    0xD2C3000C: 0xD2C0060C,
    0xD2C08008: 0xD2C00108,
}


def patch_binary(src: pathlib.Path, dst: pathlib.Path) -> dict[str, int]:
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)
    data = bytearray(dst.read_bytes())

    n_words = len(data) // 4
    words = list(struct.unpack_from(f"<{n_words}I", data, 0))

    ubfx_count = 0
    lsl_count = 0
    mask_count = 0
    mmap_count = 0
    word_count = 0
    faccessat2_count = 0

    for i in range(n_words):
        w = words[i]
        # 1. UBFX / LSL bitfield extraction for TCMalloc page map levels (48-bit -> 39-bit)
        if (w & 0x7F800000) == 0x53000000:
            immr = (w >> 16) & 0x3F
            imms = (w >> 10) & 0x3F
            if immr == 42 and imms == 44:
                words[i] = (w & ~((0x3F << 16) | (0x3F << 10))) | (35 << 16) | (37 << 10)
                ubfx_count += 1
                continue
            if immr == 22 and imms == 21:
                words[i] = (w & ~((0x3F << 16) | (0x3F << 10))) | (29 << 16) | (28 << 10)
                lsl_count += 1
                continue

        # 2. Address mask pair
        if i + 1 < n_words and w == 0x92D3800A and words[i + 1] == 0xF2E0000A:
            words[i] = 0x9280000A
            words[i + 1] = 0xD35DFD4A
            mask_count += 1
            continue

        # 3. mmap alignment hint
        if w == 0xF2E00029:
            words[i] = 0xD3596129
            mmap_count += 1
            continue

        # 4. TCMalloc address-range constant immediates
        replacement = WORD_REWRITES.get(w)
        if replacement is not None:
            words[i] = replacement
            word_count += 1
            continue

        # 5. Go runtime faccessat2 (439 = 0x1B7 -> D28036E0) -> faccessat (48 = 0x30 -> D2800600)
        if (
            i + 3 < n_words
            and w == 0xAA1F03E5
            and words[i + 1] == 0xAA1F03E6
            and words[i + 2] == 0xD28036E0
            and (words[i + 3] & 0xFC000000) == 0x94000000
        ):
            words[i + 2] = 0xD2800600
            faccessat2_count += 1

    struct.pack_into(f"<{n_words}I", data, 0, *words)
    dst.write_bytes(data)
    dst.chmod(0o755)

    return {
        "ubfx": ubfx_count,
        "lsl": lsl_count,
        "mask": mask_count,
        "mmap": mmap_count,
        "const_words": word_count,
        "faccessat2": faccessat2_count,
    }


def main() -> int:
    if len(sys.argv) != 3:
        print(f"Usage: {sys.argv[0]} <src_linux_arm64_binary> <dst_va39_binary>", file=sys.stderr)
        return 2

    src = pathlib.Path(sys.argv[1])
    dst = pathlib.Path(sys.argv[2])
    if not src.is_file():
        print(f"Error: source binary not found: {src}", file=sys.stderr)
        return 1

    stats = patch_binary(src, dst)
    print(
        "[patch-va39] patched:"
        f" ubfx={stats['ubfx']}"
        f" lsl={stats['lsl']}"
        f" mask={stats['mask']}"
        f" mmap={stats['mmap']}"
        f" const_words={stats['const_words']}"
        f" faccessat2={stats['faccessat2']}"
    )

    if stats["ubfx"] == 0 or stats["lsl"] == 0:
        print(
            "[patch-va39] WARNING: expected TCMalloc VA48 patterns were not found; "
            "upstream binary layout may have changed.",
            file=sys.stderr,
        )
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
