#!/usr/bin/env python3
"""Null-check the ColorOS IFaceHalService pointer in face_hidl::on_error.

on_error (Thumb, file offset 0x6b88 in the stock
vendor.oppo.hardware.biometrics.face@1.0-service, md5
8d3469f4cb419e2b95d936192930816c) loads the faceservice pointer unchecked:

    0x6bba  ldr   r1, [r6, #8]   ; r1 = *(ctx+8) = IFaceHalService*
    0x6bbc  mov   r2, r6
    0x6bbe  movs  r3, #0
    0x6bc0  ldr   r0, [r1]       ; faults when r1 == NULL
    0x6bc2  ldr   r4, [r0, #0x40]

That service does not exist on LineageOS ("service NULL" at every vendor
start), so the first enroll error SIGSEGVs the vendor service
(tombstone: do_enroll -> on_error+56, fault addr 0x0). Replace the
2-byte movs r3,#0 with cbz r1, 0x6be0 (the epilogue) so the call is
skipped when the pointer is NULL; every other instruction is preserved.
Re-running is a no-op.
"""

import sys

OLD = bytes.fromhex("b1683246" "0023" "0868046c")
NEW = bytes.fromhex("b1683246" "79b1" "0868046c")


def main(path):
    data = bytearray(open(path, "rb").read())
    count = data.count(OLD)
    if count == 0:
        if data.count(NEW) == 1:
            print(f"{path}: already patched")
            return 0
        print(f"{path}: expected pattern not found", file=sys.stderr)
        return 1
    if count != 1:
        print(f"{path}: pattern not unique ({count} matches)", file=sys.stderr)
        return 1
    i = data.find(OLD)
    data[i:i + len(NEW)] = NEW
    open(path, "wb").write(data)
    print(f"{path}: on_error NULL-check inserted (cbz r1, epilogue)")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <blob>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
