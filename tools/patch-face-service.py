#!/usr/bin/env python3
"""Patch the stock OPPO face HIDL service for the CPH1909 Lineage shim.

Target: vendor/bin/hw/vendor.oppo.hardware.biometrics.face@1.0-service
(32-bit Thumb-2; unpatched stock dump md5
5efc18389f52514d9e77a4cef60f727e).

Two binary patches are applied, both idempotently:

1. face_hidl::on_error (offset 0x6b88) null-checks its HIDL client callback sp
   before dereferencing it.

   The original code at 0x6bba does:

       0x6bba  ldr   r1, [r6, #8]   ; r1 = *(face_hidl+8) = client callback sp
       0x6bbc  mov   r2, r6
       0x6bbe  movs  r3, #0
       0x6bc0  ldr   r0, [r1]       ; faults when r1 == NULL
       0x6bc2  ldr   r4, [r0, #0x40]

   face_hidl+8 is the HIDL client callback registered by setNotify(), not a
   ColorOS IFaceHalService pointer. It is NULL before the first setNotify()
   (or if a callback arrives after the client cleared it), and the stock
   service has no null guard here, so an early error SIGSEGVs the vendor
   service (tombstone: do_enroll -> on_error+56, fault addr 0x0). Replace the
   2-byte movs r3,#0 with cbz r1, epilogue (0x6be0) so the callback call is
   skipped when r1 is NULL; every other instruction is preserved.

2. face_hidl::get(uint32_t gid) (offset 0x8774, 120 bytes including its
   literal pool) returns the enrolled template count from
   face_hidl::getEnrolledFaceCount() (entry 0x7944).

   Stock get() at 0x8774 only logs "get, type = %d %d" and returns SYS_OK; it
   never invokes onEnumerate. The internal face_hidl::getEnrolledFaceCount()
   helper does query face_tee_get_template_num() via face_get_enrolled_count(),
   but is not exposed by the vendor HIDL interface. Replace the body with a
   small Thumb routine that initialises the Return<RequestStatus> object
   (including the value slot at +24) and stores
   getEnrolledFaceCount(this) there. The shim's OppoFaceHal::enumerate()
   interprets non-negative values as the template count and synthesizes the
   AOSP onEnumerate callback; negative values keep their RequestStatus error
   meaning.
"""

import sys

ON_ERROR_OLD = bytes.fromhex("b1683246" "0023" "0868046c")
ON_ERROR_NEW = bytes.fromhex("b1683246" "79b1" "0868046c")

GET_OFFSET = 0x8774
GET_ORIGINAL = bytes.fromhex(
    "b0b582b004461348154678440078a8b1"
    "1149002011a22b4600900320794412f051ff"
    "13487844007840b1124901200ba22b4600900320794412f044ff"
    "0020c0ef5000c4f81100c4f80d0044f98f0aa06102b0b0bd"
    "538901006d4901006765742c2074797065203d202564202020256400"
    "3989010053490100"
)
GET_PATCHED = bytes.fromhex(
    "10b504460846002323606360a360e36023616361a361fff7dbf8"
    "a061204610bd"
) + b"\x00\xbf" * ((120 - 32) // 2)


def patch_onerror(data):
    """Returns True if the on_error null-check was inserted, False if already
    patched, raises ValueError on an unexpected blob."""
    old_count = data.count(ON_ERROR_OLD)
    if old_count == 1:
        i = data.find(ON_ERROR_OLD)
        data[i:i + len(ON_ERROR_NEW)] = ON_ERROR_NEW
        return True
    if old_count == 0 and data.count(ON_ERROR_NEW) == 1:
        return False
    if old_count > 1:
        raise ValueError(f"on_error pattern not unique ({old_count} matches)")
    raise ValueError("on_error pattern not found (unexpected service blob)")


def patch_get(data):
    """Returns True if the get() enrollment-count routine was inserted, False
    if already patched, raises ValueError on an unexpected blob."""
    if len(data) < GET_OFFSET + len(GET_ORIGINAL):
        raise ValueError("service blob too small for face_hidl::get patch")
    current = bytes(data[GET_OFFSET:GET_OFFSET + len(GET_ORIGINAL)])
    if current == GET_PATCHED:
        return False
    if current != GET_ORIGINAL:
        raise ValueError(
            "face_hidl::get at offset 0x%x does not match the expected stock "
            "or patched bytes" % GET_OFFSET
        )
    data[GET_OFFSET:GET_OFFSET + len(GET_PATCHED)] = GET_PATCHED
    return True


def main(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())

    try:
        changed_onerror = patch_onerror(data)
        changed_get = patch_get(data)
    except ValueError as e:
        print(f"{path}: {e}", file=sys.stderr)
        return 1

    if not changed_onerror and not changed_get:
        print(f"{path}: already patched (on_error null-check + get count)")
        return 0

    with open(path, "wb") as f:
        f.write(data)

    if changed_onerror:
        print(f"{path}: on_error NULL-check inserted (cbz r1, epilogue)")
    else:
        print(f"{path}: on_error NULL-check already present")
    if changed_get:
        print(f"{path}: face_hidl::get patched to return enrolled face count")
    else:
        print(f"{path}: face_hidl::get count patch already present")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <blob>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
