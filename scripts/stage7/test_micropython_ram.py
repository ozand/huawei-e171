#!/usr/bin/env python3
"""Host-side live MicroPython + tinybot RAM test on Huawei E171 via CDC ACM (no NAND writes)."""
import os
import struct
import sys
import time

sys.path.insert(0, os.environ.get("E171_WORK_DIR", "/home/ozand/.cache/e171-stage2/work"))
import run_stage2 as R
import tinybot_proxy as P

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")
STUB = os.path.join(ART, "e171_nand_stub.bin")
ZIMG = os.path.join(ART, "zImage-stage7-mpy")
DTB = os.path.join(ART, "e171-cd1e153m-probe.dtb")
NAND_STUB_ADDR = 0x00100000
TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def main():
    R.D.TARGET_USB = TARGET_USB
    P.TARGET_USB = TARGET_USB
    tty = R.ensure_dmss()
    fd = R.open_wait(tty)
    try:
        print(f"[dmss] {tty} -> uploading Stage-7 tinybot payload (RAM only)")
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

    acm = P.find_acm_tty()
    print(f"[acm] enumerated {acm}", flush=True)
    time.sleep(0.8)
    afd = P.open_raw(acm)
    srv = None
    try:
        for c in ("PING", "SDSTAT", "SH MPYTEST", "SH free"):
            ans = P.send_line(afd, c, 8.0 if c.startswith("SH ") else 2.5)
            print(f">>> {c}\n{ans}\n", flush=True)

        # Tinybot end-to-end cycle: prompt -> tool_call -> tool_result -> final reply
        base_url = os.environ.get("OPENAI_BASE_URL", "").strip()
        api_key = os.environ.get("OPENAI_API_KEY", "").strip()
        model = os.environ.get("OPENAI_MODEL", "gpt-4o-mini").strip() or "gpt-4o-mini"
        if not base_url:
            srv, base_url = P.start_mock_server()
            api_key, model = "", "mock-e171"
            print(f"[tinybot] OPENAI_BASE_URL unset -> mock endpoint {base_url}", flush=True)
        else:
            print(f"[tinybot] using endpoint {P._chat_url(base_url)} model={model}", flush=True)

        t0 = time.time()
        reply = P.run_turn(afd, "Check free_mem, uptime, calc 2**40+7, save note and list /tmp.", base_url, api_key, model)
        print(f"[tinybot] done in {time.time() - t0:.2f}s\n[reply] {reply}\n", flush=True)

        # Test calc safety (must reject dangerous expressions)
        bad = P.bot_rpc(afd, {"op": "tool", "name": "calc", "args": {"expr": "__import__('os').system('id')"}})
        print(f"[safety] calc reject -> {bad}\n", flush=True)

        print(f">>> REBOOT\n{P.send_line(afd, 'REBOOT', 2.0)}\n", flush=True)
    finally:
        os.close(afd)
        if srv:
            srv.shutdown()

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
