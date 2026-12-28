#!/usr/bin/env python3
"""Stage-2 Linux 6.1 RAM boot runner for Huawei E171 (CD1E153M, MSM6290)."""
import argparse
import errno
import os
import struct
import sys
import time

sys.path.insert(0, os.environ.get("E171_DMSS_DIR", "/tmp/e171-re"))
import e171_dmss as D

D.TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")
ART_DIR = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
ZIMAGE = os.path.join(ART_DIR, "zImage")
DTB = os.path.join(ART_DIR, "e171-cd1e153m-probe.dtb")
STUB = os.path.join(ART_DIR, "boot_stub.bin")

ZIMAGE_ADDR, DTB_ADDR, STUB_ADDR, ENTRY = 0x01200000, 0x01F80000, 0x01000000, 0x01000010
LOG_ADDR, LOG_DATA_ADDR, LOG_CAP = 0x01F10000, 0x01F10010, 0x0000FE00
PMEM_ADDR, CB_PTR, MODE_BLK = 0x01F00000, 0x00054D0C, 0x0005EC10
LOG_MAGIC = 0x31474F4C  # "LOG1"


def mread(fd, addr, length, tries=4):
    pkt = D.hdlc_encode(struct.pack(">BIH", 0x12, addr, length))
    for _ in range(tries):
        raw = D.transact(fd, pkt, 1.5)
        fr = D.hdlc_decode(raw)
        b = fr[0] if fr else b""
        if len(b) >= 7:
            return b[7 : 7 + struct.unpack(">H", b[5:7])[0]]
        time.sleep(0.1)
    return b""


def mwrite_raw(fd, addr, data, wait_s=1.5):
    raw = D.transact(fd, D.hdlc_encode(struct.pack(">BIH", 0x0F, addr, len(data)) + data), wait_s)
    return [f.hex() for f in D.hdlc_decode(raw)]


def upload_blob(fd, addr, data, chunk=1024):
    total, t0 = len(data), time.time()
    for off in range(0, total, chunk):
        c = data[off : off + chunk]
        c += b"\x00" * ((-len(c)) % 4)
        for _ in range(5):
            if "02" in mwrite_raw(fd, addr + off, c):
                break
            time.sleep(0.1)
        else:
            raise RuntimeError(f"upload failed at 0x{addr + off:08x}")
        if off and (off // 131072) > ((off - chunk) // 131072):
            dt = max(time.time() - t0, 1e-3)
            print(f"[upload] {off + len(c)}/{total} B ({(off + len(c)) / 1024 / dt:.1f} KiB/s)", flush=True)
    dt = max(time.time() - t0, 1e-3)
    print(f"[upload] done {total} B -> 0x{addr:08x} ({total / 1024 / dt:.1f} KiB/s)", flush=True)
    for chk_off in sorted({0, (total // 2) & ~3, max(0, (total - 32) & ~3)}):
        n = min(32, total - chk_off)
        got = b""
        for _ in range(4):
            got = mread(fd, addr + chk_off, 32)
            if len(got) >= n:
                break
            time.sleep(0.1)
        if got[:n] != data[chk_off : chk_off + n]:
            raise RuntimeError(f"verify fail @+0x{chk_off:x}: exp={data[chk_off:chk_off+n].hex()} got={got[:n].hex()}")


def read_u32(fd, addr):
    raw = mread(fd, addr, 4)
    if len(raw) < 4:
        raise RuntimeError(f"short read at 0x{addr:08x}: got {len(raw)} B")
    return struct.unpack("<I", raw[:4])[0]


def wait_for_tty(vidpid, iface, timeout=15.0):
    deadline = time.monotonic() + timeout
    last_err = None
    while time.monotonic() < deadline:
        try:
            return D.find_tty(vidpid, iface)
        except (OSError, RuntimeError) as exc:
            last_err = exc
            time.sleep(0.25)
    raise RuntimeError(f"timed out waiting for {vidpid} if{iface}: {last_err}")


def open_wait(path, timeout=10.0):
    deadline = time.monotonic() + timeout
    last_err = None
    while time.monotonic() < deadline:
        try:
            return D.open_raw(path)
        except OSError as exc:
            if exc.errno not in (errno.EBUSY, errno.ENOENT, errno.EAGAIN, errno.EACCES):
                raise
            last_err = exc
            time.sleep(0.2)
    raise RuntimeError(f"timed out opening {path}: {last_err}")


def ensure_dmss(expected_hwver="CD1E153M", timeout=15.0):
    try:
        return D.find_tty("12d1:1001", "2")
    except (OSError, RuntimeError):
        pass
    if expected_hwver:
        at_tty = wait_for_tty("12d1:1436", "4", timeout=timeout)
        at_fd = open_wait(at_tty, timeout=timeout)
        try:
            os.write(at_fd, b"AT^HWVER\r")
            end, buf = time.monotonic() + 2.0, bytearray()
            while time.monotonic() < end:
                try:
                    chunk = os.read(at_fd, 512)
                    if chunk:
                        buf.extend(chunk)
                        if b"OK" in buf or b"ERROR" in buf:
                            break
                except BlockingIOError:
                    pass
                time.sleep(0.05)
            resp = buf.decode("ascii", errors="replace")
            if expected_hwver not in resp:
                raise RuntimeError(f"AT^HWVER mismatch on {D.TARGET_USB}: {resp.strip()!r}")
        finally:
            os.close(at_fd)
    diag_tty = wait_for_tty("12d1:1436", "3", timeout=timeout)
    diag_fd = open_wait(diag_tty, timeout=timeout)
    try:
        raw = D.transact(diag_fd, D.hdlc_encode(b"\x3a"), 1.5)
        frames = [f.hex() for f in D.hdlc_decode(raw)]
        print(f"[dload] {D.TARGET_USB} {diag_tty} -> {frames}", flush=True)
    finally:
        os.close(diag_fd)
    return wait_for_tty("12d1:1001", "2", timeout=timeout)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ensure-dmss", action="store_true", help="switch 12d1:1436 -> 12d1:1001 after verifying AT^HWVER")
    ap.add_argument("--read-tag", type=lambda s: int(s, 0), help="read and print a single little-endian u32 at ADDR, then exit")
    args = ap.parse_args(argv)

    tty = ensure_dmss() if args.ensure_dmss else D.find_tty("12d1:1001", "2")
    print(f"[ok] target={D.TARGET_USB} vidpid=12d1:1001 tty={tty}", flush=True)
    fd = open_wait(tty)
    if args.read_tag is not None:
        try:
            val = read_u32(fd, args.read_tag)
            print(f"[u32] 0x{args.read_tag:08x} = 0x{val:08x}", flush=True)
            return 0
        finally:
            os.close(fd)
    try:
        mwrite_raw(fd, LOG_ADDR, b"\x00" * 64)
        mwrite_raw(fd, 0x01F1FF00, b"\x00" * 240)
        print(f"[pmem-before] {mread(fd, PMEM_ADDR, 16).hex()}", flush=True)

        zdata = open(ZIMAGE, "rb").read()
        mid = (len(zdata) // 2) & ~3
        lo = (len(zdata) - 32) & ~3
        if (mread(fd, ZIMAGE_ADDR, 32)[:32] == zdata[:32]
                and mread(fd, ZIMAGE_ADDR + mid, 32)[:32] == zdata[mid : mid + 32]
                and mread(fd, ZIMAGE_ADDR + lo, 32)[:32] == zdata[lo : lo + 32]):
            print(f"[skip] zImage ({len(zdata)} B) already intact at 0x{ZIMAGE_ADDR:08x}", flush=True)
        else:
            upload_blob(fd, ZIMAGE_ADDR, zdata)

        upload_blob(fd, DTB_ADDR, open(DTB, "rb").read(), chunk=512)
        upload_blob(fd, STUB_ADDR, open(STUB, "rb").read(), chunk=64)

        orig = mread(fd, CB_PTR, 8)
        print(f"[cb-before] {orig.hex()}", flush=True)
        mwrite_raw(fd, CB_PTR, struct.pack("<I", ENTRY) + orig[4:8])
        assert read_u32(fd, CB_PTR) == ENTRY

        # Changing mode byte [0x0005ec12] from 2 -> 1 triggers [0x00054d0c] immediately.
        print(f"[trigger] set-mode=1 -> {mwrite_raw(fd, MODE_BLK, b'\x00\x02\x01', 2.0)}", flush=True)
        time.sleep(6.0)

        hdr = b""
        t_end = time.time() + 12.0
        while time.time() < t_end:
            nop = [f.hex() for f in D.hdlc_decode(D.transact(fd, D.hdlc_encode(b"\x06"), 1.0))]
            if "02" in nop:
                hdr = mread(fd, LOG_ADDR, 16)
                print(f"[nop-after] {nop} [hdr] {hdr.hex()}", flush=True)
                break
            time.sleep(0.5)

        if len(hdr) == 16:
            magic, wpos, total, cap = struct.unpack("<4I", hdr)
            print(f"[log-hdr] magic=0x{magic:08x} wpos=0x{wpos:x} total={total} cap=0x{cap:x}", flush=True)
            if magic == LOG_MAGIC and total > 0:
                n = min(total, LOG_CAP)
                out = bytearray()
                for off in range(0, n, 512):
                    c = min(512, n - off)
                    out.extend(mread(fd, LOG_DATA_ADDR + off, c)[:c])
                print("=== E171 LINUX RING LOG ===")
                print(out.decode("ascii", errors="replace"))
                print("=== END RING LOG ===")
        else:
            print("[err] no DMSS response after trigger", flush=True)
            return 1

        print(f"[cb-after] {mread(fd, CB_PTR, 4).hex()}", flush=True)
        print(f"[pmem-after] {mread(fd, PMEM_ADDR, 16).hex()}", flush=True)
        return 0
    finally:
        os.close(fd)


if __name__ == "__main__":
    raise SystemExit(main())
