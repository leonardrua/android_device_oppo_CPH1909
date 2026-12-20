#!/usr/bin/env python3
"""Patch SenseTime's libstfaceunlockocl.so to use the v9 GE8320 kernel set.

Target: vendor/lib/libstfaceunlockocl.so (32-bit ARM; stock md5
4e6af86ba07b4c7bbc85906777fa67dd).

Background
----------
The stock ColorOS 5.2 firmware ships this library with two complete,
identically named Convolutional Neural Network kernel sets embedded as BEXE
containers:

  * GE8320   - v9 BEXE, magic 0x0d010009, 315 kernels
  * GE8320p  - v10 BEXE, magic 0x0d01000a, 315 kernels

The library picks the set at runtime from the GPU name it reports through
its own bclDevice/bclPlatform code (strcmp against "GE8320" /
"GE8320p").  In two places it also reads the Android SDK level via
``__system_property_get("ro.build.version.sdk")`` and, when the value is
greater than 27, replaces the "GE8320" device name with "GE8320p":

    4a3160:  cmp  r9, #27        ; r9 = atoi(ro.build.version.sdk)
    4a3164:  ble  0x4a2dd8       ; SDK <= 27 keeps "GE8320" (v9)
    4a3168:  ldr  r1, "GE8320p"   ; SDK > 27 switches to v10
    ...

    4a3ac8:  cmp  r5, #27        ; second device-info query path
    4a3acc:  ble  0x4a377c
    4a3ad0:  ldr  r1, "GE8320p"
    ...

The stock ROM runs Android 8.1 (SDK 27) and therefore always uses the v9
GE8320 kernels.  LineageOS 17.1 reports SDK 29, so the library switches to
the v10 GE8320p kernels, which the stock PowerVR OpenCL driver shipped on
this device (libPVROCL.so, 1.9@4971894) rejects.  libPVROCL's BEXE parser
only accepts magic 0x0d010009 and treats every 0x0d01000a container as
"Invalid Binary" (BCL_OCL_ERROR 254), aborting the vendor face service
during OpenCL engine initialisation in conv_direct_allimg.cpp.

The v9 and v10 sets contain the same 313 kernel names (315 BEXE blocks with
duplicates in the same order), so forcing the v9 set is functionally
equivalent to the stock ROM and matches the driver that ships on this
device.

Patch
-----
Turn the two conditional branches into unconditional branches to the same
SDK <= 27 skip paths.  The "GE8320p" assignment blocks are then never
executed, regardless of SDK level, and all subsequent family selection sees
"GE8320" and uses the v9 tables:

    0x4a3164:  1b ff ff da  (ble 0x4a2dd8)  ->  1b ff ff ea  (b 0x4a2dd8)
    0x4a3acc:  2a ff ff da  (ble 0x4a377c)  ->  2a ff ff ea  (b 0x4a377c)

The script is idempotent: it accepts the exact stock bytes or the patched
bytes and fails loudly on any unexpected blob.
"""

import sys

STOCK_MD5 = "4e6af86ba07b4c7bbc85906777fa67dd"

# (offset, expected stock word, patched word, stock context before branch)
PATCHES = [
    # cmp r9, #27 ; ble 0x4a2dd8  ->  b 0x4a2dd8
    (0x4A3164, 0xDAFFFF1B, 0xEAFFFF1B, bytes.fromhex("1b0059e3")),
    # cmp r5, #27 ; ble 0x4a377c  ->  b 0x4a377c
    (0x4A3ACC, 0xDAFFFF2A, 0xEAFFFF2A, bytes.fromhex("1b0055e3")),
]


def main(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())

    changed = 0
    for offset, stock, patched, cmp_bytes in PATCHES:
        if offset + 8 > len(data):
            print(f"{path}: blob too small for patch at 0x{offset:x}", file=sys.stderr)
            return 1
        current = int.from_bytes(data[offset:offset + 4], "little")
        cmp_current = bytes(data[offset - 4:offset])
        if current == patched:
            if cmp_current != cmp_bytes:
                print(
                    f"{path}: patched branch at 0x{offset:x} has unexpected "
                    f"preceding bytes {cmp_current.hex()}",
                    file=sys.stderr,
                )
                return 1
            continue
        if current != stock:
            print(
                f"{path}: unexpected bytes at 0x{offset:x}: "
                f"{bytes(data[offset:offset + 4]).hex()} "
                f"(expected {stock.to_bytes(4, 'little').hex()})",
                file=sys.stderr,
            )
            return 1
        if cmp_current != cmp_bytes:
            print(
                f"{path}: unexpected preceding bytes at 0x{offset - 4:x}: "
                f"{cmp_current.hex()} (expected {cmp_bytes.hex()})",
                file=sys.stderr,
            )
            return 1
        data[offset:offset + 4] = patched.to_bytes(4, "little")
        changed += 1

    if changed == 0:
        print(f"{path}: already patched (force v9 GE8320 kernel set)")
        return 0

    with open(path, "wb") as f:
        f.write(data)

    print(
        f"{path}: patched {changed} SDK>27 GE8320p override branch(es) "
        "to always use the v9 GE8320 kernel set"
    )
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <blob>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
