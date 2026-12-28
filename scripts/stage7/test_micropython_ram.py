#!/usr/bin/env python3
"""Host-side live MicroPython RAM test on Huawei E171 via CDC ACM (no NAND writes)."""
import os
import struct
import sys
import time

sys.path.insert(0, os.environ.get("E171_WORK_DIR", "/home/ozand/.cache/e171-stage2/work"))
import run_stage2 as R
import test_stage6_ram as T

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
STUB = os.path.join(ART, "e171_nand_stub.bin")
ZIMG = os.path.join(ART, "zImage-stage7-mpy")
DTB = os.path.join(ART, "e171-cd1e153m-probe.dtb")
NAND_STUB_ADDR = 0x00100000
TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def main():
    R.D.TARGET_USB = TARGET_USB
    T.TARGET_USB = TARGET_USB
    tty = R.ensure_dmss()
    fd = R.open_wait(tty)
    try:
        print(f"[dmss] {tty} -> uploading Stage-7 MicroPython payload (RAM only)")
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
        cmds = [
            "PING",
            "SDSTAT",
            "SH MPYTEST",
            "SH MPY:print('LIVE_CALC',2**32-1,123*456)",
            "SH MPY:import sys;print(sys.modules)",
            "SH MPY:print('INT_BIG',10**40+7)",
            "SH free",
        ]
        for c in cmds:
            ans = T.send_cmd(afd, c, 5.0 if c.startswith("SH ") else 2.5)
            print(f">>> {c}\n{ans}\n", flush=True)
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
    print("[warn] did not observe 12d1:1436 within 12s")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
