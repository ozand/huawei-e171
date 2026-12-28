#!/usr/bin/env python3
"""Host-side RAM test for Stage 6 (e171_nand_stub @ 0x00100000 + persistent CDC ACM)."""
import glob
import os
import select
import struct
import sys
import termios
import time
import zlib

sys.path.insert(0, os.environ.get("E171_WORK_DIR", "/home/ozand/.cache/e171-stage2/work"))
import run_stage2 as R

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
STUB = os.path.join(ART, "e171_nand_stub.bin")
ZIMG = os.path.join(ART, "zImage-stage6")
DTB = os.path.join(ART, "e171-cd1e153m-probe.dtb")
AMSS_BAK = "/home/ozand/.cache/e171-backup/partitions/05_AMSS.bin"
NAND_STUB_ADDR = 0x00100000
TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def find_acm_tty(vid="0525", pid="a4a7", timeout=25.0):
    end = time.time() + timeout
    while time.time() < end:
        base = f"/sys/bus/usb/devices/{TARGET_USB}"
        if os.path.exists(f"{base}/idVendor"):
            v = open(f"{base}/idVendor").read().strip()
            p = open(f"{base}/idProduct").read().strip()
            if v == vid and p == pid:
                hits = sorted(glob.glob(f"{base}:*/tty/ttyACM*"))
                if hits:
                    return "/dev/" + os.path.basename(hits[0])
        time.sleep(0.25)
    raise RuntimeError(f"timed out waiting for {TARGET_USB} {vid}:{pid} ttyACM*")


def open_raw(path):
    for _ in range(40):
        try:
            fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            attrs = termios.tcgetattr(fd)
            attrs[0] = attrs[1] = attrs[3] = 0
            attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
            termios.tcsetattr(fd, termios.TCSANOW, attrs)
            return fd
        except OSError:
            time.sleep(0.2)
    raise RuntimeError(f"failed to open {path}")


def send_cmd(fd, cmd, wait_s=3.0):
    os.write(fd, (cmd + "\n").encode("ascii"))
    buf = bytearray()
    end = time.time() + wait_s
    quiet_end = None
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.1)
        if r:
            chunk = os.read(fd, 4096)
            if chunk:
                buf.extend(chunk)
                quiet_end = time.time() + 0.18
        elif quiet_end and time.time() >= quiet_end:
            break
    return buf.decode("ascii", errors="replace").strip()


def main():
    R.D.TARGET_USB = TARGET_USB
    tty = R.ensure_dmss()
    fd = R.open_wait(tty)
    try:
        print(f"[dmss] {tty} -> uploading Stage-6 payload (RAM only, NO NAND writes)")
        R.upload_blob(fd, NAND_STUB_ADDR, open(STUB, "rb").read(), chunk=64)
        R.upload_blob(fd, R.ZIMAGE_ADDR, open(ZIMG, "rb").read())
        R.upload_blob(fd, R.DTB_ADDR, open(DTB, "rb").read(), chunk=512)
        # Tiny 0x01000000 jump stub -> exact e171_nand_stub.bin @ 0x00100000
        # header(16B) + ldr pc, [pc, #-4]; .word 0x00100000
        jmp = struct.pack("<6I", 0x01000000, 0, 0, 0x01000010, 0xE51FF004, NAND_STUB_ADDR)
        R.upload_blob(fd, R.STUB_ADDR, jmp, chunk=64)
        orig = R.mread(fd, R.CB_PTR, 8)
        R.mwrite_raw(fd, R.CB_PTR, struct.pack("<I", R.ENTRY) + orig[4:8])
        R.mwrite_raw(fd, R.MODE_BLK, b"\x00\x02\x01", 2.0)
    finally:
        os.close(fd)

    acm = find_acm_tty()
    print(f"[acm] enumerated {acm}", flush=True)
    time.sleep(0.6)
    afd = open_raw(acm)
    try:
        cmds = [
            "PING", "UNAME", "ECHO hello-stage6", "SDSTAT", "ULPI",
            "AMSS_INFO", "AMSS_READ_PAGE 2048",
            "AMSS_ERASE 31", "AMSS_ERASE 166", "AMSS_ERASE 32",
            "AMSS_WRITE_PAGE 2048 deadbeef",
            "SH echo SD_SH_OK; uname -r; free",
        ]
        for c in cmds:
            ans = send_cmd(afd, c, 5.0 if c.startswith("SH ") else 2.5)
            print(f">>> {c}\n{ans}\n", flush=True)
        if os.path.exists(AMSS_BAK):
            pg0 = open(AMSS_BAK, "rb").read(2048)
            print(f"[host-verify] 05_AMSS.bin[0:2048] crc32=0x{zlib.crc32(pg0)&0xffffffff:08x} head={pg0[:16].hex()}")
        print(f">>> REBOOT\n{send_cmd(afd, 'REBOOT', 2.0)}\n", flush=True)
    finally:
        os.close(afd)

    # Confirm clean return to 12d1:1436
    for _ in range(40):
        vp = (open(f"/sys/bus/usb/devices/{TARGET_USB}/idVendor").read().strip(),
              open(f"/sys/bus/usb/devices/{TARGET_USB}/idProduct").read().strip()) if os.path.exists(f"/sys/bus/usb/devices/{TARGET_USB}/idVendor") else None
        if vp == ("12d1", "1436"):
            print("[reboot] returned cleanly to 12d1:1436")
            return 0
        time.sleep(0.3)
    print("[warn] did not observe 12d1:1436 within 12s")
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
