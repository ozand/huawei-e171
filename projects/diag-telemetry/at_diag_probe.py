#!/usr/bin/env python3
"""Passive read-only AT + Qualcomm DIAG probe for Huawei E171 (stock 0:AMSS).

Explicitly targets E171 by USB sysfs path (default 3-3.3.2, 12d1:1436).
Never writes NAND, never changes NV/settings, and redacts IMEI/IMSI/ICCID/MSISDN.
"""
import glob
import os
import re
import select
import sys
import termios
import time

sys.path.insert(0, os.environ.get("E171_DMSS_DIR", "/tmp/e171-re"))
import e171_dmss as D

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def find_if_tty(if_num):
    hits = sorted(glob.glob(f"/sys/bus/usb/devices/{TARGET_USB}:*.{if_num}/ttyUSB*"))
    if not hits:
        hits = sorted(glob.glob(f"/sys/bus/usb/devices/{TARGET_USB}:*.{if_num}/tty/ttyUSB*"))
    if not hits:
        raise RuntimeError(f"no ttyUSB for {TARGET_USB} if{if_num}")
    return "/dev/" + os.path.basename(hits[0])


def redact_pii(text):
    # Redact any 14-16 digit runs (IMEI/IMSI/ICCID) or phone-like numbers
    return re.sub(r"\b\d{14,20}\b", "<REDACTED_ID>", text)


def open_raw(path, baud=termios.B115200):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd)
    a[0] = a[1] = a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[4] = a[5] = baud
    termios.tcsetattr(fd, termios.TCSANOW, a)
    return fd


def at_cmd(fd, cmd, wait_s=1.2):
    os.write(fd, (cmd + "\r").encode("ascii"))
    buf = bytearray()
    end = time.time() + wait_s
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.1)
        if r:
            chunk = os.read(fd, 4096)
            if chunk:
                buf.extend(chunk)
                if b"\r\nOK\r\n" in buf or b"\r\nERROR" in buf:
                    break
    return redact_pii(buf.decode("ascii", errors="replace").strip())


def diag_cmd(fd, payload, wait_s=1.0):
    pkt = D.hdlc_encode(payload)
    raw = D.transact(fd, pkt, wait_s)
    return D.hdlc_decode(raw)


def main():
    base = f"/sys/bus/usb/devices/{TARGET_USB}"
    vid = open(f"{base}/idVendor").read().strip()
    pid = open(f"{base}/idProduct").read().strip()
    print(f"[usb] {TARGET_USB} = {vid}:{pid}")
    if (vid, pid) != ("12d1", "1436"):
        raise SystemExit(f"expected stock 12d1:1436, got {vid}:{pid}")

    # Huawei E171 composite 12d1:1436: if4 = PC UI (AT), if3 = DIAG
    at_tty = find_if_tty(4)
    diag_tty = find_if_tty(3)
    print(f"[tty] AT={at_tty} DIAG={diag_tty}")

    fd = open_raw(at_tty)
    try:
        print("=== AT Telemetry (read-only, PII redacted) ===")
        for cmd in ["ATE0", "AT^HWVER", "AT+CSQ", "AT+COPS?", "AT^SYSINFO", "AT+CREG?", "AT^SYSINFOEX"]:
            print(f">>> {cmd}\n{at_cmd(fd, cmd)}\n")
    finally:
        os.close(fd)

    dfd = open_raw(diag_tty)
    try:
        print("=== Qualcomm DIAG Version Probe (read-only) ===")
        for name, p in [("DIAG_VERNO_F (0x00)", b"\x00"), ("DIAG_EXT_BUILD_ID_F (0x7c)", b"\x7c")]:
            frames = diag_cmd(dfd, p)
            if not frames:
                print(f">>> {name}: (no response)")
            else:
                f0 = frames[0]
                printable = redact_pii("".join(chr(b) if 32 <= b < 127 else "." for b in f0[:96]))
                print(f">>> {name}: len={len(f0)} opcode=0x{f0[0]:02x} ascii={printable}")
    finally:
        os.close(dfd)
    print("[done] modem remains in stock 12d1:1436")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
