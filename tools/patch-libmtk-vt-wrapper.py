#!/usr/bin/env python3
"""Provide the two VT JNI natives the donor IMS APK calls but the stock
8.1 libmtk_vt_wrapper.so does not export:
  Java_..._nUpdateNetworkTable            (called from the AVAILABLE
    network callback that ConnectivityManager dispatches on the
    ProviderHandler thread at registration time, i.e. at every service
    start -- an unresolved native here segfaulted com.mediatek.ims in
    ART's generic JNI trampoline within ~0.5 s of every start)
  Java_..._nSetCameraParametersWithSim    (called from
    ImsVTProvider.postEventFromNative, a native->Java callback)

The donor ImsService.apk is the Android 10 (Realme C2 QP1A) build; the
wrapper library in this tree is the stock CPH1909 8.1 blob, which
predates those two natives. Three of its exports are never invoked
from the donor dex (nSnapshot, nStartRecording, nStopRecording -- zero
call sites in smali), so repurpose two of them: rename the dynsyms to
the missing natives (patchelf --rename-dynamic-symbols) and stub the
function bodies to return 0. Internal calls inside the library use
direct addresses and are unaffected; the renamed-away Java entry
points were unreachable from Java anyway.

Re-running is a no-op (detected via the renamed symbols + stub bodies).
"""

import struct
import subprocess
import sys
import tempfile

PREFIX = "Java_com_mediatek_ims_internal_ImsVTProvider_"
RENAMES = {
    PREFIX + "nSnapshot": PREFIX + "nUpdateNetworkTable",
    PREFIX + "nStartRecording": PREFIX + "nSetCameraParametersWithSim",
}

# mov w0, #0 ; ret                       (aarch64)
STUB64 = bytes.fromhex("00000052c0035fd6")
# movs r0, #0 ; bx lr                    (ARM32 Thumb)
STUB32_THUMB = bytes.fromhex("00207047")
# mov r0, #0 ; bx lr                     (ARM32 ARM mode)
STUB32_ARM = bytes.fromhex("0000a0e31eff2fe1")


def parse_symbols(data):
    """Return (elf_class, {name: (st_value, st_size)}, loads) for a
    little-endian ELF32/ELF64 shared object."""
    if data[:4] != b"\x7fELF" or data[5] != 1:
        raise ValueError("not a little-endian ELF")
    elf_class = data[4]
    loads = []  # (p_offset, p_vaddr, p_filesz)
    sections = []  # (sh_type, sh_addr, sh_offset, sh_size, sh_link, sh_entsize)
    if elf_class == 2:
        e_phoff, = struct.unpack_from("<Q", data, 0x20)
        e_phentsize, e_phnum = struct.unpack_from("<HH", data, 0x36)
        e_shoff, = struct.unpack_from("<Q", data, 0x28)
        e_shentsize, e_shnum = struct.unpack_from("<HH", data, 0x3A)
        for i in range(e_phnum):
            p_type, _flags, p_offset, p_vaddr, _paddr, p_filesz = struct.unpack_from(
                "<IIQQQQ", data, e_phoff + i * e_phentsize)
            if p_type == 1:
                loads.append((p_offset, p_vaddr, p_filesz))
        for i in range(e_shnum):
            _name, sh_type, _flags, sh_addr, sh_offset, sh_size, sh_link, _info, _align, sh_entsize = \
                struct.unpack_from("<IIQQQQIIQQ", data, e_shoff + i * e_shentsize)
            sections.append((sh_type, sh_addr, sh_offset, sh_size, sh_link, sh_entsize))

        def sym_at(off):
            st_name, _info, _other, _shndx, st_value, st_size = struct.unpack_from(
                "<IBBHQQ", data, off)
            return st_name, st_value, st_size
    elif elf_class == 1:
        e_phoff, = struct.unpack_from("<I", data, 0x1C)
        e_phentsize, e_phnum = struct.unpack_from("<HH", data, 0x2A)
        e_shoff, = struct.unpack_from("<I", data, 0x20)
        e_shentsize, e_shnum = struct.unpack_from("<HH", data, 0x2E)
        for i in range(e_phnum):
            p_type, p_offset, p_vaddr, _paddr, p_filesz = struct.unpack_from(
                "<IIIII", data, e_phoff + i * e_phentsize)
            if p_type == 1:
                loads.append((p_offset, p_vaddr, p_filesz))
        for i in range(e_shnum):
            _name, sh_type, _flags, sh_addr, sh_offset, sh_size, sh_link, _info, _align, sh_entsize = \
                struct.unpack_from("<IIIIIIIIII", data, e_shoff + i * e_shentsize)
            sections.append((sh_type, sh_addr, sh_offset, sh_size, sh_link, sh_entsize))

        def sym_at(off):
            st_name, st_value, st_size = struct.unpack_from("<III", data, off)
            return st_name, st_value, st_size
    else:
        raise ValueError(f"unknown ELF class {elf_class}")

    symbols = {}
    for sh_type, _addr, sh_offset, sh_size, sh_link, sh_entsize in sections:
        if sh_type != 11:  # SHT_DYNSYM
            continue
        str_off = sections[sh_link][2]
        for off in range(sh_offset, sh_offset + sh_size, sh_entsize):
            st_name, st_value, st_size = sym_at(off)
            end = data.index(b"\x00", str_off + st_name)
            name = data[str_off + st_name:end].decode()
            if name:
                symbols[name] = (st_value, st_size)
    return elf_class, symbols, loads


def va_to_offset(loads, va):
    for p_offset, p_vaddr, p_filesz in loads:
        if p_vaddr <= va < p_vaddr + p_filesz:
            return p_offset + (va - p_vaddr)
    raise ValueError(f"virtual address {va:#x} not in any PT_LOAD")


def stub_bytes(elf_class, st_value):
    if elf_class == 2:
        return STUB64
    if st_value & 1:
        return STUB32_THUMB
    return STUB32_ARM


def main(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())

    elf_class, symbols, loads = parse_symbols(data)
    already = all(new in symbols for new in RENAMES.values())
    bodies = {}
    for old, new in RENAMES.items():
        name = new if already else old
        if name not in symbols:
            print(f"{path}: expected symbol {name} not found", file=sys.stderr)
            return 1
        st_value, st_size = symbols[name]
        stub = stub_bytes(elf_class, st_value)
        addr = st_value & ~1 if elf_class == 1 else st_value
        off = va_to_offset(loads, addr)
        bodies[new] = (off, stub, st_size)
        if already and data[off:off + len(stub)] != stub:
            print(f"{path}: {new} renamed but body not stubbed; refusing partial patch",
                  file=sys.stderr)
            return 1
    if already:
        print(f"{path}: already patched")
        return 0

    for old, new in RENAMES.items():
        if new in symbols:
            print(f"{path}: {new} unexpectedly already present", file=sys.stderr)
            return 1
        if bodies[new][2] < len(bodies[new][1]):
            print(f"{path}: {old} too small to stub ({bodies[new][2]} bytes)",
                  file=sys.stderr)
            return 1

    with tempfile.NamedTemporaryFile("w", suffix=".map", delete=False) as tf:
        for old, new in RENAMES.items():
            tf.write(f"{old} {new}\n")
        map_path = tf.name
    try:
        subprocess.run(["patchelf", "--rename-dynamic-symbols", map_path, path],
                       check=True, capture_output=True, text=True)
    except (OSError, subprocess.CalledProcessError) as e:
        print(f"{path}: patchelf failed: {e}", file=sys.stderr)
        return 1
    finally:
        import os
        os.unlink(map_path)

    with open(path, "rb") as f:
        data = bytearray(f.read())
    _cls, symbols, loads = parse_symbols(data)
    for new, (off, stub, _size) in bodies.items():
        st_value, _st_size = symbols[new]
        addr = st_value & ~1 if elf_class == 1 else st_value
        off = va_to_offset(loads, addr)
        data[off:off + len(stub)] = stub
    with open(path, "wb") as f:
        f.write(data)
    print(f"{path}: renamed nSnapshot->nUpdateNetworkTable, "
          f"nStartRecording->nSetCameraParametersWithSim; stubbed both to return 0")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <blob>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
