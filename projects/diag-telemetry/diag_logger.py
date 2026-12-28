#!/usr/bin/env python3
"""Bounded PII-redacted passive AT/DIAG JSONL logger for stock E171 (12d1:1436)."""
import argparse
import datetime
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import at_diag_probe as P


def sample_once() -> dict:
    base = f"/sys/bus/usb/devices/{P.TARGET_USB}"
    vid = open(f"{base}/idVendor").read().strip()
    pid = open(f"{base}/idProduct").read().strip()
    if (vid, pid) != ("12d1", "1436"):
        raise RuntimeError(f"expected stock 12d1:1436 on {P.TARGET_USB}, got {vid}:{pid}")
    at_tty = P.find_if_tty(4)
    diag_tty = P.find_if_tty(3)
    rec = {
        "ts": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "usb": f"{P.TARGET_USB} {vid}:{pid}",
        "at": {},
        "diag": {},
    }
    fd = P.open_raw(at_tty)
    try:
        P.at_cmd(fd, "ATE0", 0.6)
        for cmd in ["AT^HWVER", "AT+CSQ", "AT+COPS?", "AT^SYSINFO", "AT+CREG?"]:
            rec["at"][cmd] = P.at_cmd(fd, cmd, 1.0)
    finally:
        os.close(fd)
    dfd = P.open_raw(diag_tty)
    try:
        for name, pkt in [("verno_00", b"\x00"), ("ext_build_7c", b"\x7c")]:
            frames = P.diag_cmd(dfd, pkt, 0.8)
            if frames:
                f0 = frames[0]
                rec["diag"][name] = {
                    "len": len(f0),
                    "opcode": f"0x{f0[0]:02x}",
                    "ascii": P.redact_pii("".join(chr(b) if 32 <= b < 127 else "." for b in f0[:96])),
                }
            else:
                rec["diag"][name] = None
    finally:
        os.close(dfd)
    return rec


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--count", type=int, default=3)
    ap.add_argument("--interval", type=float, default=1.0)
    ap.add_argument("--out", default="")
    args = ap.parse_args()
    out_f = open(args.out, "a", encoding="utf-8") if args.out else None
    try:
        for i in range(max(1, args.count)):
            line = json.dumps(sample_once(), ensure_ascii=False)
            print(line, flush=True)
            if out_f:
                out_f.write(line + "\n")
                out_f.flush()
            if i + 1 < args.count:
                time.sleep(max(0.0, args.interval))
    finally:
        if out_f:
            out_f.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
