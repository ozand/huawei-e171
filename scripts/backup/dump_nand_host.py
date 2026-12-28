#!/usr/bin/env python3
"""Host-side reader for strictly READ-ONLY E171 128 MiB NAND backup over /dev/ttyACM*."""
import argparse, fcntl, glob, hashlib, os, sys, termios, time

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")
SYSFS = "/sys/bus/usb/devices"

def wait_acm(timeout=140.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        dev = os.path.join(SYSFS, TARGET_USB)
        try:
            vid = open(os.path.join(dev, "idVendor")).read().strip()
            pid = open(os.path.join(dev, "idProduct")).read().strip()
        except OSError:
            time.sleep(0.25); continue
        if f"{vid}:{pid}" == "0525:a4a7":
            ttys = glob.glob(os.path.join(SYSFS, f"{TARGET_USB}:1.*", "tty", "ttyACM*"))
            if ttys:
                return "/dev/" + os.path.basename(ttys[0])
        time.sleep(0.25)
    raise RuntimeError(f"Timed out waiting for 0525:a4a7 ttyACM on {TARGET_USB}")

def open_raw(path, timeout=10.0):
    end = time.monotonic() + timeout
    while True:
        try:
            fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK); break
        except OSError:
            if time.monotonic() >= end: raise
            time.sleep(0.2)
    a = termios.tcgetattr(fd)
    a[0] = a[1] = a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[4] = a[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, a)
    fcntl.ioctl(fd, termios.TCFLSH, 2)
    return fd

def read_line(fd, wait_s=5.0):
    end, buf = time.monotonic() + wait_s, bytearray()
    while time.monotonic() < end:
        try:
            c = os.read(fd, 1)
            if c:
                if c == b"\n":
                    return buf.decode("ascii", errors="replace").strip()
                buf.extend(c)
                continue
        except BlockingIOError:
            pass
        time.sleep(0.005)
    return buf.decode("ascii", errors="replace").strip()

def read_exact(fd, nbytes, timeout=60.0):
    out = bytearray()
    end = time.monotonic() + timeout
    while len(out) < nbytes:
        try:
            chunk = os.read(fd, min(65536, nbytes - len(out)))
            if chunk:
                out.extend(chunk)
                end = time.monotonic() + timeout
                continue
        except BlockingIOError:
            pass
        if time.monotonic() > end:
            raise TimeoutError(f"short read: {len(out)}/{nbytes}")
        time.sleep(0.001)
    return bytes(out)

def dump_range(fd, start_page, count, out_path, chunk_pages=1024):
    h = hashlib.sha256()
    t0 = time.monotonic()
    total_bytes = count * 2048
    done = 0
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        p = start_page
        while p < start_page + count:
            n = min(chunk_pages, start_page + count - p)
            os.write(fd, f"DUMP {p} {n}\r\n".encode("ascii"))
            hdr = read_line(fd, 5.0)
            if not hdr.startswith("DATA "):
                raise RuntimeError(f"bad header at page {p}: {hdr!r}")
            raw = read_exact(fd, n * 2048, timeout=30.0)
            ftr = read_line(fd, 10.0)
            if not ftr.startswith("DONE "):
                raise RuntimeError(f"bad footer at page {p}: {ftr!r}")
            f.write(raw)
            h.update(raw)
            done += len(raw)
            p += n
            dt = max(time.monotonic() - t0, 1e-3)
            print(f"[dump] {done // 1024}/{total_bytes // 1024} KiB ({done / 1024 / dt:.1f} KiB/s) {ftr}", flush=True)
    digest = h.hexdigest()
    print(f"[sha256] {out_path} = {digest}", flush=True)
    return digest

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=("probe", "full"), default="probe")
    ap.add_argument("--out-dir", default="/home/ozand/.cache/e171-backup")
    args = ap.parse_args()

    os.makedirs(args.out_dir, exist_ok=True)
    os.chmod(args.out_dir, 0o700)
    tty = wait_acm(140.0)
    print(f"[nand-bk] FOUND {TARGET_USB} 0525:a4a7 tty={tty}", flush=True)
    fd = open_raw(tty)
    try:
        os.write(fd, b"ID\r\n")
        print(f"[id] {read_line(fd, 5.0)}", flush=True)
        if args.mode == "probe":
            p1 = dump_range(fd, 0, 512, os.path.join(args.out_dir, "boot_1m_a.bin"), chunk_pages=128)
            p2 = dump_range(fd, 0, 512, os.path.join(args.out_dir, "boot_1m_b.bin"), chunk_pages=128)
            print(f"[double-read] match={p1 == p2}", flush=True)
        else:
            d_full = dump_range(fd, 0, 65536, os.path.join(args.out_dir, "e171_nand_128m.bin"), chunk_pages=1024)
            d_chk = dump_range(fd, 0, 1024, os.path.join(args.out_dir, "e171_boot_2m_verify.bin"), chunk_pages=256)
            print(f"[full-done] full_sha256={d_full} boot2m_sha256={d_chk}", flush=True)
        os.write(fd, b"QUIT\r\n")
        print(f"[quit] {read_line(fd, 5.0)}", flush=True)
    finally:
        os.close(fd)

if __name__ == "__main__":
    raise SystemExit(main())
