#!/usr/bin/env python3
"""Minimal sysfs-verified DMSS/AT probe for Huawei E171 (stdlib only)."""
import fcntl, glob, os, sys, termios, time

TARGET_USB = "3-3.3.1.2.4"
SYSFS_BASE = "/sys/bus/usb/devices"

def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0x8408 if (crc & 1) else (crc >> 1)
    return (~crc) & 0xFFFF

def hdlc_encode(payload: bytes) -> bytes:
    crc = crc16_ccitt(payload)
    raw = payload + bytes((crc & 0xFF, (crc >> 8) & 0xFF))
    out = bytearray(b"\x7e")
    for b in raw:
        if b in (0x7D, 0x7E):
            out.extend((0x7D, b ^ 0x20))
        else:
            out.append(b)
    out.append(0x7E)
    return bytes(out)

def hdlc_decode(buf: bytes) -> list[bytes]:
    frames, cur, esc = [], bytearray(), False
    for b in buf:
        if b == 0x7E:
            if len(cur) >= 3:
                body, fcs = bytes(cur[:-2]), cur[-2] | (cur[-1] << 8)
                if crc16_ccitt(body) == fcs:
                    frames.append(body)
            cur.clear(); esc = False
        elif b == 0x7D:
            esc = True
        elif esc:
            cur.append(b ^ 0x20); esc = False
        else:
            cur.append(b)
    return frames

def find_tty(expected_vidpid: str, iface: str) -> str:
    dev = os.path.join(SYSFS_BASE, TARGET_USB)
    vid = open(os.path.join(dev, "idVendor")).read().strip()
    pid = open(os.path.join(dev, "idProduct")).read().strip()
    got = f"{vid}:{pid}"
    if got != expected_vidpid:
        raise RuntimeError(f"{TARGET_USB} is {got}, expected {expected_vidpid}")
    matches = glob.glob(os.path.join(SYSFS_BASE, f"{TARGET_USB}:1.{iface}", "ttyUSB*"))
    if len(matches) != 1:
        raise RuntimeError(f"Expected 1 ttyUSB on if{iface}, got {matches}")
    return "/dev/" + os.path.basename(matches[0])

def open_raw(path: str, timeout: float = 1.5) -> int:
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    attrs[0] = attrs[1] = attrs[3] = 0
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    attrs[4] = attrs[5] = termios.B115200
    attrs[6][termios.VMIN] = attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    fcntl.ioctl(fd, termios.TCFLSH, 2)
    return fd

def transact(fd: int, data: bytes, wait_s: float = 1.0) -> bytes:
    os.write(fd, data)
    end, out = time.monotonic() + wait_s, bytearray()
    while time.monotonic() < end:
        try:
            chunk = os.read(fd, 4096)
            if chunk:
                out.extend(chunk)
                if hdlc_decode(bytes(out)):
                    break
        except BlockingIOError:
            pass
        time.sleep(0.02)
    return bytes(out)

def main() -> int:
    import struct
    cmd = sys.argv[1] if len(sys.argv) > 1 else "probe"
    if cmd == "dload":
        tty = find_tty("12d1:1436", "3")
        print(f"target={TARGET_USB} vidpid=12d1:1436 tty={tty}")
        fd = open_raw(tty)
        try:
            raw = transact(fd, hdlc_encode(b"\x3a"))
            print(f"DLOAD: frames={[f.hex() for f in hdlc_decode(raw)]}")
        finally:
            os.close(fd)
        return 0
    if cmd in ("mem-read", "write32"):
        addr = int(sys.argv[2], 0)
        tty = find_tty("12d1:1001", "2")
        fd = open_raw(tty)
        try:
            if cmd == "mem-read":
                length = int(sys.argv[3], 0)
                req = struct.pack(">BIH", 0x12, addr, length)
            else:
                data = bytes.fromhex(sys.argv[3])
                req = struct.pack(">BIH", 0x0F, addr, len(data)) + data
            raw = transact(fd, hdlc_encode(req), 1.5)
            frames = hdlc_decode(raw)
            print(f"{cmd} 0x{addr:08x}: frames={[f.hex() for f in frames]}")
        finally:
            os.close(fd)
        return 0
    if cmd in ("probe", "reset"):
        tty = find_tty("12d1:1001", "2")
        print(f"target={TARGET_USB} vidpid=12d1:1001 tty={tty}")
        fd = open_raw(tty)
        try:
            ops = [("NOP", b"\x06"), ("VERREQ", b"\x0c"), ("MEMQ", b"\x10")]
            if cmd == "reset":
                ops = [("NOP", b"\x06"), ("RESET", b"\x0a")]
            for name, payload in ops:
                raw = transact(fd, hdlc_encode(payload))
                frames = hdlc_decode(raw)
                print(f"{name}: frames={[f.hex() for f in frames]} raw={raw.hex()}")
        finally:
            os.close(fd)
        return 0
    if cmd == "at-hwver":
        tty = find_tty("12d1:1436", "0")
        print(f"target={TARGET_USB} vidpid=12d1:1436 tty={tty}")
        fd = open_raw(tty)
        try:
            os.write(fd, b"AT^HWVER\r\n")
            time.sleep(0.6)
            print(os.read(fd, 1024).decode("ascii", "replace").strip())
        finally:
            os.close(fd)
        return 0
    print(f"Usage: {sys.argv[0]} [probe|reset|at-hwver|dload|mem-read|write32]", file=sys.stderr)
    return 2

if __name__ == "__main__":
    raise SystemExit(main())
