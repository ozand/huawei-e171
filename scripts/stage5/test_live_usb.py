#!/usr/bin/env python3
"""Host-side live USB CDC-ACM client for E171 Linux 6.1 (0525:a4a7 on 3-3.3.2)."""
import glob, os, sys, termios, time, fcntl

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")
SYSFS = "/sys/bus/usb/devices"

def wait_acm(timeout=35.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        dev = os.path.join(SYSFS, TARGET_USB)
        try:
            vid = open(os.path.join(dev, "idVendor")).read().strip()
            pid = open(os.path.join(dev, "idProduct")).read().strip()
        except OSError:
            time.sleep(0.25)
            continue
        if f"{vid}:{pid}" == "0525:a4a7":
            mfg = open(os.path.join(dev, "manufacturer")).read().strip() if os.path.exists(os.path.join(dev, "manufacturer")) else "?"
            prd = open(os.path.join(dev, "product")).read().strip() if os.path.exists(os.path.join(dev, "product")) else "?"
            ttys = glob.glob(os.path.join(SYSFS, f"{TARGET_USB}:1.*", "tty", "ttyACM*"))
            if ttys:
                return "/dev/" + os.path.basename(ttys[0]), mfg, prd
        time.sleep(0.25)
    raise RuntimeError(f"Timed out waiting for 0525:a4a7 ttyACM on {TARGET_USB}")

def open_raw(path, timeout=10.0):
    end = time.monotonic() + timeout
    while True:
        try:
            fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            break
        except OSError:
            if time.monotonic() >= end:
                raise
            time.sleep(0.2)
    a = termios.tcgetattr(fd)
    a[0] = a[1] = a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[4] = a[5] = termios.B115200
    termios.tcsetattr(fd, termios.TCSANOW, a)
    fcntl.ioctl(fd, termios.TCFLSH, 2)
    return fd

def cmd(fd, text, wait_s=3.0):
    os.write(fd, (text + "\r\n").encode("ascii"))
    end, out = time.monotonic() + wait_s, bytearray()
    while time.monotonic() < end:
        try:
            c = os.read(fd, 512)
            if c:
                out.extend(c)
                if b"\n" in out:
                    break
        except BlockingIOError:
            pass
        time.sleep(0.05)
    return out.decode("ascii", errors="replace").strip()

def main():
    tty, mfg, prd = wait_acm(40.0)
    print(f"[live-usb] FOUND {TARGET_USB} 0525:a4a7 mfg={mfg!r} prd={prd!r} tty={tty}", flush=True)
    fd = open_raw(tty)
    try:
        for c in ("PING", "UNAME", "ECHO hello-from-ozx1nano", "QUIT"):
            r = cmd(fd, c)
            print(f"  > {c}\n  < {r}", flush=True)
    finally:
        os.close(fd)
    # Wait for clean WDT return to 12d1:1436
    end = time.monotonic() + 20.0
    while time.monotonic() < end:
        try:
            vid = open(os.path.join(SYSFS, TARGET_USB, "idVendor")).read().strip()
            pid = open(os.path.join(SYSFS, TARGET_USB, "idProduct")).read().strip()
            if f"{vid}:{pid}" == "12d1:1436":
                print(f"[live-usb] CLEAN RETURN -> {TARGET_USB} 12d1:1436", flush=True)
                return 0
        except OSError:
            pass
        time.sleep(0.5)
    print("[live-usb] WARN: did not see 12d1:1436 within 20s", flush=True)
    return 1

if __name__ == "__main__":
    raise SystemExit(main())
