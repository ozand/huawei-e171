#!/usr/bin/env python3
"""Live RAM runner for static Rust armv5te-unknown-linux-gnueabi probe on E171."""
import os
import struct
import sys
import time

sys.path.insert(0, os.environ.get("E171_WORK_DIR", "/home/ozand/.cache/e171-stage2/work"))
import run_stage2 as R
import test_stage6_ram as T

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
STUB = os.path.join(ART, "e171_nand_stub.bin")
ZIMG = os.path.join(ART, "zImage-rust")
DTB = os.path.join(ART, "e171-cd1e153m-probe.dtb")
NAND_STUB_ADDR = 0x00100000
TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def main():
    R.D.TARGET_USB = TARGET_USB
    T.TARGET_USB = TARGET_USB
    tty = R.ensure_dmss()
    fd = R.open_wait(tty)
    try:
        print(f"[dmss] {tty} -> uploading Rust ARMv5TE probe (RAM only)")
        R.upload_blob(fd, NAND_STUB_ADDR, open(STUB, "rb").read(), chunk=64)
        R.upload_blob(fd, R.ZIMAGE_ADDR, open(ZIMG, "rb").read())
        R.upload_blob(fd, R.DTB_ADDR, open(DTB, "rb").read(), chunk=512)
        jmp = struct.pack("<6I", 0x01000000, 0, 0, 0x01000010, 0xE51FF004, NAND_STUB_ADDR)
        R.upload_blob(fd, R.STUB_ADDR, jmp, chunk=64)
        orig = R.mread(fd, R.CB_PTR, 8)
        R.mwrite_raw(fd, R.CB_PTR, struct.pack("<I", R.ENTRY) + orig[4:8])
        R.mwrite_raw(fd, R.MODE_BLK, b"\x00\x02\x01", 2.0)
    finally:
        os.close(fd)

    acm = T.find_acm_tty()
    print(f"[acm] enumerated {acm}", flush=True)
    time.sleep(0.8)
    afd = T.open_raw(acm)
    try:
        print(f">>> PING\n{T.send_cmd(afd, 'PING', 2.5)}\n", flush=True)
        print(f">>> SH RUST\n{T.send_cmd(afd, 'SH RUST', 5.0)}\n", flush=True)
        print(f">>> REBOOT\n{T.send_cmd(afd, 'REBOOT', 2.0)}\n", flush=True)
    finally:
        os.close(afd)

    for _ in range(40):
        vp_dir = f"/sys/bus/usb/devices/{TARGET_USB}"
        if os.path.exists(f"{vp_dir}/idVendor"):
            vp = (open(f"{vp_dir}/idVendor").read().strip(),
                  open(f"{vp_dir}/idProduct").read().strip())
            if vp == ("12d1", "1436"):
                print("[reboot] returned cleanly to 12d1:1436")
                return 0
        time.sleep(0.3)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
