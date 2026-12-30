#!/usr/bin/env python3
"""Live RAM-only E2E verification for zImage-net (CDC ECM + 169.254.7.2 + e171-httpd, #29)."""
import glob
import os
import subprocess
import sys
import time
import urllib.request

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")
E171_IP = os.environ.get("E171_IP", "169.254.7.2")
KEEP_UP = os.environ.get("E171_KEEP_UP", "0") == "1"

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import e171_net_boot as B


def vidpid(p=TARGET_USB):
    base = f"/sys/bus/usb/devices/{p}"
    if not os.path.exists(f"{base}/idVendor"):
        return None
    return open(f"{base}/idVendor").read().strip() + ":" + open(f"{base}/idProduct").read().strip()


def find_netif(p=TARGET_USB):
    hits = glob.glob(f"/sys/bus/usb/devices/{p}:*.0/net/*")
    if not hits:
        hits = glob.glob(f"/sys/bus/usb/devices/{p}:*/net/*")
    return os.path.basename(hits[0]) if hits else None


def sh(cmd):
    return subprocess.run(cmd, shell=True, text=True, capture_output=True)


def http_req(path, method="GET", data=None, timeout=12):
    req = urllib.request.Request(f"http://{E171_IP}{path}", data=data, method=method)
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.status, r.headers.get("Content-Type"), r.read()


def main():
    vp = vidpid()
    print(f"PRE: {TARGET_USB} = {vp}", flush=True)
    if vp not in ("12d1:1436", "12d1:1001"):
        print("Waiting up to 170s for safety timeout -> 12d1:1436...", flush=True)
        for i in range(170):
            vp = vidpid()
            if vp in ("12d1:1436", "12d1:1001"):
                print(f"[safety-reset] returned to {vp} after {i}s", flush=True)
                break
            time.sleep(1.0)
        else:
            print(f"FAIL: still {vidpid()}", flush=True)
            return 1

    try:
        B.boot_net()
    except Exception as e:
        print(f"[retry] boot: {e}", flush=True)
        time.sleep(1.5)
        B.boot_net()

    ifname = None
    for i in range(40):
        if vidpid() == "0525:a4a2":
            ifname = find_netif()
            if ifname:
                print(f"[usb] t={i*0.5:.1f}s 0525:a4a2 ifname={ifname}", flush=True)
                break
        time.sleep(0.5)
    if not ifname:
        print(f"FAIL: enum timeout, vidpid={vidpid()}", flush=True)
        return 1

    got_ip = False
    for i in range(40):
        out = sh(f"ip -4 -o addr show dev {ifname}").stdout.strip()
        if "169.254." in out or "192.168.7." in out:
            print(f"[link] t={i*0.5:.1f}s {out}", flush=True)
            got_ip = True
            break
        time.sleep(0.5)
    if not got_ip:
        print(sh(f"ip addr show dev {ifname}").stdout, flush=True)
        return 2

    print("=== LAYER 2: PING ===", flush=True)
    pr = sh(f"ping -c 4 -W 2 {E171_IP}")
    print(pr.stdout + pr.stderr, flush=True)
    print("=== LINK STATS AFTER PING ===", flush=True)
    print(sh(f"ip -s link show dev {ifname}").stdout, flush=True)
    print("=== ARP NEIGH ===", flush=True)
    print(sh(f"ip neigh show dev {ifname}").stdout, flush=True)

    if pr.returncode != 0:
        return 3

    print("=== LAYER 3: HTTP API ===", flush=True)
    st, ct, html = http_req("/")
    print(f"GET / -> {st} {ct} len={len(html)}", flush=True)
    assert st == 200 and b"Huawei E171 OS" in html

    st, _, sdata = http_req("/api/status")
    print(f"GET /api/status -> {st} {sdata.decode()}", flush=True)

    for p in ("/runtimes", "/tmp", "/mnt"):
        st, _, d = http_req(f"/api/files?path={p}")
        print(f"GET /api/files?path={p} -> {st} {d.decode()[:260]}", flush=True)

    for cmd in [
        "uname -a; free 2>/dev/null || head -n 3 /proc/meminfo",
        "/runtimes/kissfft-q15",
        "/bin/micropython -c print(6*7)",
        "/runtimes/e171-rust-probe info",
    ]:
        st, _, d = http_req("/api/exec", "POST", cmd.encode())
        print(f"POST /api/exec [{cmd}] -> {st} {d.decode()[:300]}", flush=True)

    st, _, d = http_req("/api/upload?path=/tmp/hello.txt", "POST", b"E171_NET_OK_2026")
    print(f"POST /api/upload -> {st} {d.decode()}", flush=True)
    st, _, d = http_req("/api/file?path=/tmp/hello.txt")
    print(f"GET /api/file -> {st} {d!r}", flush=True)
    assert d == b"E171_NET_OK_2026"

    # Security negative controls: path traversal and /bin must be rejected
    for bad in ("/api/file?path=/tmp/../etc/passwd", "/api/file?path=/bin/e171-httpd"):
        try:
            http_req(bad)
            raise AssertionError(f"{bad} was NOT denied")
        except urllib.error.HTTPError as e:
            print(f"NEG_CTRL {bad} -> HTTP {e.code} (expected 403)", flush=True)
            assert e.code == 403

    t0 = time.time()
    st, _, d = http_req("/api/file?path=/runtimes/e171-rust-probe", timeout=20)
    dt = time.time() - t0
    print(f"THROUGHPUT GET /runtimes/e171-rust-probe: {len(d)} B in {dt:.3f}s = {len(d)/dt/1024:.1f} KiB/s", flush=True)
    assert len(d) > 800000

    print("=== FINAL LINK STATS ===", flush=True)
    print(sh(f"ip -s link show dev {ifname}").stdout, flush=True)

    if KEEP_UP:
        print(f"KEEP_UP=1: leaving http://{E171_IP}/ running on {ifname}", flush=True)
        return 0

    print("=== REBOOT VIA HTTP ===", flush=True)
    try:
        st, _, d = http_req("/api/reboot", "POST", b"")
        print(f"POST /api/reboot -> {st} {d.decode()}", flush=True)
    except Exception as e:
        print(f"reboot note: {e}", flush=True)
    for i in range(40):
        if vidpid() == "12d1:1436":
            print(f"REBOOT_STOCK_OK t={i*0.5:.1f}s -> 12d1:1436", flush=True)
            print("GOAL_LIVE_E2E_PASS", flush=True)
            return 0
        time.sleep(0.5)
    print(f"WARN: reboot timeout, vidpid={vidpid()}", flush=True)
    return 4


if __name__ == "__main__":
    raise SystemExit(main())
