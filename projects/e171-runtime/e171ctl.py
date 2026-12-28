#!/usr/bin/env python3
"""Host CLI for the unified Huawei E171 runtime launcher (#21)."""
import base64
import os
import select
import struct
import sys
import time

sys.path.insert(0, os.environ.get("E171_WORK_DIR", "/home/ozand/.cache/e171-stage2/work"))
import run_stage2 as R
import test_stage6_ram as T

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
STUB = os.path.join(ART, "e171_nand_stub.bin")
ZIMG = os.path.join(ART, "zImage-runtime")
DTB = os.path.join(ART, "e171-cd1e153m-probe.dtb")
NAND_STUB_ADDR = 0x00100000
TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def boot_ram():
    R.D.TARGET_USB = TARGET_USB
    T.TARGET_USB = TARGET_USB
    tty = R.ensure_dmss()
    fd = R.open_wait(tty)
    try:
        print(f"[dmss] {tty} -> uploading zImage-runtime (RAM only)", flush=True)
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
    time.sleep(0.8)
    print(f"[acm] ready on {acm}", flush=True)
    return acm


def open_acm():
    T.TARGET_USB = TARGET_USB
    return T.open_raw(T.find_acm_tty())


def send_raw(fd, cmd, wait_s=5.0, quiet_s=0.12):
    os.write(fd, (cmd + "\n").encode("ascii"))
    buf = bytearray()
    end = time.time() + wait_s
    quiet_end = None
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if r:
            chunk = os.read(fd, 4096)
            if chunk:
                buf.extend(chunk)
                quiet_end = time.time() + quiet_s
        elif quiet_end and time.time() >= quiet_end:
            break
    return bytes(buf)


def rt_fetch(afd, trigger_cmd, timeout=30.0):
    reply = send_raw(afd, trigger_cmd, timeout, 0.18).decode("utf-8", "replace").strip()
    if not reply.startswith("RT_LEN "):
        return reply
    total = int(reply.split()[1])
    out = bytearray()
    off = 0
    while off < total:
        chunk = send_raw(afd, f"RT_GET {off}", 5.0, 0.08)
        if not chunk:
            break
        out.extend(chunk)
        off += len(chunk)
    return out.decode("utf-8", errors="replace")


def buf_load(afd, data: bytes):
    r = send_raw(afd, "BUF_CLR", 2.0, 0.05).decode("ascii", "replace").strip()
    if not r.startswith("BUF_OK"):
        raise RuntimeError(f"BUF_CLR failed: {r}")
    for i in range(0, len(data), 52):
        part = data[i:i + 52].decode("ascii")
        r = send_raw(afd, f"BUF_APP {part}", 2.0, 0.05).decode("ascii", "replace").strip()
        if not r.startswith("BUF_OK"):
            raise RuntimeError(f"BUF_APP failed at {i}: {r}")


def put_file(afd, local_path: str, remote_path: str):
    if not (remote_path.startswith("/tmp/") or remote_path.startswith("/runtimes/jvm-lib/")) or ".." in remote_path:
        raise ValueError("remote_path must be under /tmp/ or /runtimes/jvm-lib/ without '..'")
    b64 = base64.b64encode(open(local_path, "rb").read())
    buf_load(afd, b64)
    r = send_raw(afd, f"BUF_PUT64 {remote_path}", 10.0, 0.15).decode("ascii", "replace").strip()
    if r != "PUT_OK":
        raise RuntimeError(f"BUF_PUT64 failed: {r}")
    return len(b64)


def wait_stock(timeout=15.0):
    end = time.time() + timeout
    vp_dir = f"/sys/bus/usb/devices/{TARGET_USB}"
    while time.time() < end:
        if os.path.exists(f"{vp_dir}/idVendor"):
            vp = (open(f"{vp_dir}/idVendor").read().strip(),
                  open(f"{vp_dir}/idProduct").read().strip())
            if vp == ("12d1", "1436"):
                return True
        time.sleep(0.3)
    return False


def main():
    if len(sys.argv) < 2:
        print("usage: e171ctl.py [boot|info|list|ping|run CMD|sh CMD|put LOCAL /tmp/R|py LOCAL|java LOCAL|reboot]")
        return 2
    sub = sys.argv[1]
    if sub == "boot":
        boot_ram()
        return 0
    afd = open_acm()
    try:
        if sub == "ping":
            print(T.send_cmd(afd, "PING", 2.5))
        elif sub == "info":
            print(rt_fetch(afd, "INFO", 10.0))
        elif sub == "list":
            print(rt_fetch(afd, "LIST", 10.0))
        elif sub == "run":
            cmd = " ".join(sys.argv[2:])
            buf_load(afd, cmd.encode("ascii"))
            print(rt_fetch(afd, "RT_RUN", 30.0))
        elif sub == "sh":
            print(T.send_cmd(afd, "SH " + " ".join(sys.argv[2:]), 10.0))
        elif sub == "put":
            n = put_file(afd, sys.argv[2], sys.argv[3])
            print(f"PUT_OK b64_bytes={n} -> {sys.argv[3]}")
        elif sub == "py":
            remote = "/tmp/" + os.path.basename(sys.argv[2])
            put_file(afd, sys.argv[2], remote)
            buf_load(afd, f"/bin/micropython {remote}".encode("ascii"))
            print(rt_fetch(afd, "RT_RUN", 30.0))
        elif sub == "java":
            cls = os.path.basename(sys.argv[2])
            remote = "/runtimes/jvm-lib/" + cls
            put_file(afd, sys.argv[2], remote)
            cls_name = cls[:-6] if cls.endswith(".class") else cls
            buf_load(afd, f"/runtimes/e171-jvm /runtimes/jvm-lib/ {cls_name}".encode("ascii"))
            print(rt_fetch(afd, "RT_RUN", 30.0))
        elif sub == "mmio":
            addr = sys.argv[2]
            cnt = sys.argv[3] if len(sys.argv) > 3 else "1"
            print(T.send_cmd(afd, f"MMIO {addr} {cnt}", 3.0))
        elif sub == "reboot":
            print(T.send_cmd(afd, "REBOOT", 2.0))
        else:
            print(f"unknown subcommand: {sub}")
            return 2
    finally:
        os.close(afd)
    if sub == "reboot":
        print("[reboot] returned to 12d1:1436" if wait_stock() else "[reboot] timeout waiting 12d1:1436")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
