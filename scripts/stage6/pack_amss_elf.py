#!/usr/bin/env python3
"""Pack stub + zImage + DTB into a QCSBL-compatible 0:AMSS ARM ELF32."""
import hashlib
import os
import struct
import sys

ENTRY = 0x00100000
ZIMAGE_ADDR = 0x01200000
DTB_ADDR = 0x01F80000
AMSS_MAX_BYTES = (166 - 32) * 128 * 1024  # 17,152 KiB (blk 32..165)
PT_LOAD = 1
PF_HASH = 0x02200004
PF_RWX = 7
PF_R = 4


def align_up(n, align=0x1000):
    return (n + align - 1) & ~(align - 1)


def main():
    if len(sys.argv) != 5:
        raise SystemExit(f"usage: {sys.argv[0]} <stub.bin> <zImage> <dtb> <out.elf>")
    stub = open(sys.argv[1], "rb").read()
    zimg = open(sys.argv[2], "rb").read()
    dtb = open(sys.argv[3], "rb").read()
    out_path = sys.argv[4]

    # Segments: [0]=stub, [1]=zImage, [2]=DTB, [3]=QCSBL SHA-1 hash table
    ph_count = 4
    ehdr_size = 52
    phent_size = 32
    phoff = 0x1000

    off0 = 0x2000
    off1 = align_up(off0 + len(stub), 0x1000)
    off2 = align_up(off1 + len(zimg), 0x1000)
    off3 = align_up(off2 + len(dtb), 0x1000)
    hash_size = ph_count * 20
    total_size = off3 + hash_size
    if total_size > AMSS_MAX_BYTES:
        raise SystemExit(f"ELF too large for 0:AMSS: {total_size} > {AMSS_MAX_BYTES}")

    hashes = bytearray(hash_size)
    hashes[0:20] = hashlib.sha1(stub).digest()
    hashes[20:40] = hashlib.sha1(zimg).digest()
    hashes[40:60] = hashlib.sha1(dtb).digest()
    # hash segment entry for itself stays all-zero (same as stock 05_AMSS.bin)

    e_ident = b"\x7fELF\x01\x01\x01" + b"\x00" * 9
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        e_ident, 2, 40, 1, ENTRY, phoff, 0,  # e_shoff = 0 required by QCSBL!
        0x00000202, ehdr_size, phent_size, ph_count, 0, 0, 0,
    )
    phdrs = b"".join([
        struct.pack("<8I", PT_LOAD, off0, ENTRY, ENTRY, len(stub), len(stub), PF_RWX, 0x1000),
        struct.pack("<8I", PT_LOAD, off1, ZIMAGE_ADDR, ZIMAGE_ADDR, len(zimg), len(zimg), PF_RWX, 0x1000),
        struct.pack("<8I", PT_LOAD, off2, DTB_ADDR, DTB_ADDR, len(dtb), len(dtb), PF_R, 0x1000),
        struct.pack("<8I", PT_LOAD, off3, 0, 0, hash_size, hash_size, PF_HASH, 0x1000),
    ])

    buf = bytearray(total_size)
    buf[0:len(ehdr)] = ehdr
    buf[phoff:phoff + len(phdrs)] = phdrs
    buf[off0:off0 + len(stub)] = stub
    buf[off1:off1 + len(zimg)] = zimg
    buf[off2:off2 + len(dtb)] = dtb
    buf[off3:off3 + len(hashes)] = hashes

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(buf)
    print(f"Wrote {out_path}: {total_size} B ({(total_size + 131071)//131072} x 128 KiB blocks)")
    print(f"  e_entry=0x{ENTRY:08x} e_phoff=0x{phoff:x} e_shoff=0 phnum={ph_count}")
    for i, (off, va, sz, fl) in enumerate([
        (off0, ENTRY, len(stub), PF_RWX),
        (off1, ZIMAGE_ADDR, len(zimg), PF_RWX),
        (off2, DTB_ADDR, len(dtb), PF_R),
        (off3, 0, hash_size, PF_HASH),
    ]):
        print(f"  PH[{i}]: off=0x{off:x} pa=va=0x{va:08x} sz=0x{sz:x} fl=0x{fl:x} sha1={hashes[i*20:(i+1)*20].hex()}")


if __name__ == "__main__":
    main()
