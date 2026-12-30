#!/usr/bin/env python3
"""RAM-only DMSS boot helper for zImage-net (CDC ECM usb0 + e171-httpd, #29)."""
import os
import struct
import sys

sys.path.insert(0, os.environ.get("E171_WORK_DIR", "/home/ozand/.cache/e171-stage2/work"))
import run_stage2 as R

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
STUB = os.path.join(ART, "e171_nand_stub.bin")
ZIMG = os.path.join(ART, "zImage-net")
DTB = os.path.join(ART, "e171-cd1e153m-probe.dtb")
NAND_STUB_ADDR = 0x00100000
TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def boot_net():
    R.D.TARGET_USB = TARGET_USB
    tty = R.ensure_dmss()
    fd = R.open_wait(tty)
    try:
        zbytes = open(ZIMG, "rb").read()
        print(f"[dmss] {tty} -> uploading zImage-net ({len(zbytes)} B, RAM only)", flush=True)
        R.upload_blob(fd, NAND_STUB_ADDR, open(STUB, "rb").read(), chunk=64)
        R.upload_blob(fd, R.ZIMAGE_ADDR, zbytes)
        R.upload_blob(fd, R.DTB_ADDR, open(DTB, "rb").read(), chunk=512)
        jmp = struct.pack("<6I", 0x01000000, 0, 0, 0x01000010, 0xE51FF004, NAND_STUB_ADDR)
        R.upload_blob(fd, R.STUB_ADDR, jmp, chunk=64)
        orig = R.mread(fd, R.CB_PTR, 8)
        R.mwrite_raw(fd, R.CB_PTR, struct.pack("<I", R.ENTRY) + orig[4:8])
        R.mwrite_raw(fd, R.MODE_BLK, b"\x00\x02\x01", 2.0)
    finally:
        os.close(fd)
    print("[boot] jumped to zImage-net (CDC ECM 0525:a4a2, 169.254.7.2)", flush=True)


if __name__ == "__main__":
    boot_net()
