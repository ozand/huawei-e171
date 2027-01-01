#!/usr/bin/env python3
"""Live CD1E153M runner for HADI H1-H4 images (zImage-hadi-ec / zImage-hadi-r).

Refuses to touch 0525:a4a2 (active Model Hub net session). Requires E171 in
stock 12d1:1436 (or DMSS 12d1:1001). Always reboots back to 12d1:1436.
"""
import os
import sys
import time

sys.path.insert(0, os.environ.get("E171_RT_DIR", "/home/ozand/.cache/e171-stage2/work/e171-runtime"))
import e171ctl as C

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")


def usb_vid_pid(usb_path=None):
    usb_path = usb_path or C.TARGET_USB
    d = f"/sys/bus/usb/devices/{usb_path}"
    if not os.path.exists(f"{d}/idVendor"):
        return None
    return (open(f"{d}/idVendor").read().strip(), open(f"{d}/idProduct").read().strip())


def rt_exact(afd, cmd, timeout=45.0):
    C.buf_load(afd, cmd.encode("ascii"))
    reply = C.send_raw(afd, "RT_RUN", timeout, 0.25).decode("utf-8", "replace").strip()
    if not reply.startswith("RT_LEN "):
        return reply + "\n"
    total = int(reply.split()[1])
    out = bytearray()
    stall = 0
    while len(out) < total and stall < 6:
        chunk = C.send_raw(afd, f"RT_GET {len(out)}", 5.0, 0.12)
        if chunk:
            out.extend(chunk)
            stall = 0
        else:
            stall += 1
    return out.decode("utf-8", "replace")


def run_cmds(afd, cmds, log_f, timeout=45.0):
    for cmd in cmds:
        log_f.write(f"### RUN {cmd}\n")
        log_f.flush()
        res = rt_exact(afd, cmd, timeout=timeout)
        log_f.write(res if res.endswith("\n") else res + "\n")
        log_f.flush()
        first = res.strip().splitlines()[0] if res.strip() else "(empty)"
        print(f"OK {cmd} -> {first[:110]}", flush=True)


def phase_cmds(phase):
    if phase == "ec":
        return [
            "/bin/hra ecbench",
            *[f"/bin/hra echyb {i}" for i in range(56)],
        ]
    if phase == "r":
        return [
            "/bin/hra rtbench /apps/r0.bin",
            "/bin/hra rtbench /apps/r1.bin",
            "/bin/hra rtbench /apps/r2.bin",
            "/bin/hra rtbench /apps/r3.bin",
            "/bin/hra rt /apps/r0.bin 0 28",
            "/bin/hra rt /apps/r0.bin 28 56",
            "/bin/hra rt /apps/r1.bin 0 28",
            "/bin/hra rt /apps/r1.bin 28 56",
            "/bin/hra rt /apps/r2.bin 0 28",
            "/bin/hra rt /apps/r2.bin 28 56",
            "/bin/hra rt /apps/r3.bin 0 28",
            "/bin/hra rt /apps/r3.bin 28 56",
            "/bin/hra qm2 0 28",
            "/bin/hra qm2 28 56",
            "/bin/hra qm2 0 28 --nosyn",
            "/bin/hra qm2 28 56 --nosyn",
            "/bin/hra qm2 0 28 --no4g",
            "/bin/hra qm2 28 56 --no4g",
            *[f"/bin/hra moe /apps/m0.bin 0 {i}" for i in range(16)],
            *[f"/bin/hra moe /apps/m0.bin 1 {i}" for i in range(16)],
            *[f"/bin/hra moe /apps/ms.bin 1 {i}" for i in range(16)],
            *[f"/bin/hra moe /apps/mt.bin 1 {i}" for i in range(16)],
            *[f"/bin/hra moe5 /apps/ms.bin /apps/r1.bin {i}" for i in range(16)],
        ]
    raise ValueError(f"unknown phase: {phase}")


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("ec", "r"):
        print("Usage: run_hadi_live.py [ec|r] [log_path]")
        return 2
    phase = sys.argv[1]
    log_path = sys.argv[2] if len(sys.argv) >= 3 else f"/tmp/hadi_{phase}_live.txt"
    vp = usb_vid_pid()
    if vp == ("0525", "a4a2"):
        print(f"BLOCKED: {C.TARGET_USB} is in net mode 0525:a4a2 (Model Hub). Refusing to reboot.")
        return 3
    if vp not in (("12d1", "1436"), ("12d1", "1001")):
        print(f"BLOCKED: unexpected USB mode on {C.TARGET_USB}: {vp}")
        return 3
    C.ZIMG = os.path.join(ART, f"zImage-hadi-{phase}")
    C.boot_ram()
    afd = C.open_acm()
    try:
        time.sleep(1.0)
        print("PING:", C.T.send_cmd(afd, "PING", 3.0), flush=True)
        with open(log_path, "w", encoding="utf-8") as lf:
            run_cmds(afd, phase_cmds(phase), lf, timeout=60.0 if phase == "ec" else 45.0)
    finally:
        try:
            print("REBOOT:", C.T.send_cmd(afd, "REBOOT", 2.0), flush=True)
        finally:
            os.close(afd)
    ok = C.wait_stock(20.0)
    print(f"DONE phase={phase} log={log_path} stock_restored={ok}", flush=True)
    return 0 if ok else 4


if __name__ == "__main__":
    raise SystemExit(main())
