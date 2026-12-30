#!/usr/bin/env python3
"""Live RAM-only E2E test for e171-net v2: CDC NCM + mDNS e171.local + PIN auth (#34)."""
import glob
import hashlib
import http.cookiejar
import json
import os
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.request

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")
E171_IP = os.environ.get("E171_IP", "169.254.7.2")
KEEP_UP = os.environ.get("E171_KEEP_UP", "0") == "1"
PIN_FILE = os.environ.get("E171_PIN_FILE", "/home/ozand/.cache/e171-stage2/out/e171_pin.txt")
EXPECT_VIDPID = os.environ.get("E171_EXPECT_VP", "0525:a4a2")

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


def find_driver(p=TARGET_USB):
    link = f"/sys/bus/usb/devices/{p}:1.0/driver"
    return os.path.basename(os.path.realpath(link)) if os.path.islink(link) else None


def sh(cmd):
    return subprocess.run(cmd, shell=True, text=True, capture_output=True)


def mdns_query(local_ip):
    """Send a raw mDNS A query for e171.local and parse any A answer."""
    q = b"\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x04e171\x05local\x00\x00\x01\x80\x01"
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    s.settimeout(2.0)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(local_ip))
    try:
        s.sendto(q, ("224.0.0.251", 5353))
        end = time.time() + 2.5
        while time.time() < end:
            data, addr = s.recvfrom(512)
            if len(data) >= 34 and data[2] & 0x80 and b"\x04e171\x05local\x00" in data:
                return socket.inet_ntoa(data[-4:]), addr[0]
    except socket.timeout:
        return None, None
    finally:
        s.close()
    return None, None


def main():
    pin = open(PIN_FILE).read().strip() if os.path.exists(PIN_FILE) else os.environ.get("E171_PIN", "")
    assert pin, f"missing PIN file {PIN_FILE}"

    vp = vidpid()
    print(f"PRE: {TARGET_USB} = {vp}", flush=True)
    if vp not in ("12d1:1436", "12d1:1001"):
        print(f"FAIL: expected stock 12d1:1436/dmss, got {vp}", flush=True)
        return 1

    try:
        B.boot_net()
    except Exception as e:
        print(f"[retry] boot: {e}", flush=True)
        time.sleep(1.5)
        B.boot_net()

    ifname = None
    for i in range(40):
        if vidpid() == EXPECT_VIDPID:
            ifname = find_netif()
            if ifname:
                print(f"[usb] t={i*0.5:.1f}s {EXPECT_VIDPID} driver={find_driver()} ifname={ifname}", flush=True)
                break
        time.sleep(0.5)
    if not ifname:
        print(f"FAIL: enum timeout, vidpid={vidpid()}", flush=True)
        print(sh("dmesg | tail -n 20").stdout, flush=True)
        return 1

    local_ip = None
    for i in range(40):
        out = sh(f"ip -4 -o addr show dev {ifname}").stdout.strip()
        if "169.254." in out:
            local_ip = out.split()[3].split("/")[0]
            print(f"[link] t={i*0.5:.1f}s {out}", flush=True)
            break
        time.sleep(0.5)
    if not local_ip:
        print("FAIL: no link-local IP", sh(f"ip addr show dev {ifname}").stdout, flush=True)
        return 2

    print("=== LAYER 2: PING ===", flush=True)
    pr = sh(f"ping -c 4 -W 2 {E171_IP}")
    print(pr.stdout + pr.stderr, flush=True)
    if pr.returncode != 0:
        print(sh(f"ip -s link show dev {ifname}").stdout, flush=True)
        return 3

    print("=== MDNS e171.local ===", flush=True)
    ans, src = mdns_query(local_ip)
    print(f"raw_mdns_query -> ip={ans} from={src}", flush=True)
    av = sh("avahi-resolve -n -4 e171.local")
    print(f"avahi-resolve -> rc={av.returncode} {av.stdout.strip()} {av.stderr.strip()}", flush=True)

    print("=== LAYER 3: AUTH & API ===", flush=True)
    cj = http.cookiejar.CookieJar()
    opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(cj))

    def req(path, method="GET", data=None, headers=None, timeout=15, use_cookie=True):
        r = urllib.request.Request(f"http://{E171_IP}{path}", data=data, method=method, headers=headers or {})
        op = opener if use_cookie else urllib.request.build_opener()
        with op.open(r, timeout=timeout) as resp:
            return resp.status, resp.read()

    st, html = req("/")
    print(f"GET / -> {st} len={len(html)} has_pin_modal={b'Huawei E171 PIN' in html}", flush=True)
    assert st == 200 and b"Huawei E171 PIN" in html
    assert json.loads(req("/api/auth/state")[1])["authed"] is False

    for bad_path, meth in (("/api/status", "GET"), ("/api/exec", "POST")):
        try:
            req(bad_path, meth, b"uname -a" if meth == "POST" else None)
            raise AssertionError(f"{bad_path} allowed unauthenticated!")
        except urllib.error.HTTPError as e:
            print(f"UNAUTH {meth} {bad_path} -> HTTP {e.code} (expected 401)", flush=True)
            assert e.code == 401

    wrong_pin = "000000" if pin != "000000" else "999999"
    try:
        req("/api/login", "POST", wrong_pin.encode())
        raise AssertionError("wrong PIN accepted!")
    except urllib.error.HTTPError as e:
        print(f"WRONG_PIN -> HTTP {e.code} (expected 401)", flush=True)
        assert e.code == 401

    st, lbody = req("/api/login", "POST", pin.encode())
    tok = json.loads(lbody)["token"]
    print(f"LOGIN_OK -> HTTP {st} token_len={len(tok)} cookies={len(list(cj))}", flush=True)
    assert json.loads(req("/api/auth/state")[1])["authed"] is True

    # Verify Cookie, Bearer, and X-E171-Pin all authenticate
    st1, sdata = req("/api/status")
    st2, _ = req("/api/status", headers={"Authorization": f"Bearer {tok}"}, use_cookie=False)
    st3, _ = req("/api/status", headers={"X-E171-Pin": pin}, use_cookie=False)
    print(f"AUTH_MODES cookie={st1} bearer={st2} x_pin={st3}", flush=True)
    print(f"STATUS: {sdata.decode()}", flush=True)

    # Check exec + upload + negative traversal
    for cmd in ["/runtimes/kissfft-q15", "/bin/micropython -c print(6*7)", "/runtimes/e171-rust-probe info"]:
        st, d = req("/api/exec", "POST", cmd.encode())
        print(f"EXEC [{cmd}] -> {st} {d.decode()[:200]}", flush=True)

    payload = (b"NCM_OK_" * 9000)[:60000]
    t0 = time.time()
    req("/api/upload?path=/tmp/ncm.bin", "POST", payload)
    up_dt = time.time() - t0
    _, back = req("/api/file?path=/tmp/ncm.bin")
    assert hashlib.sha256(payload).digest() == hashlib.sha256(back).digest()
    print(f"UPLOAD 60000 B in {up_dt:.3f}s = {len(payload)/up_dt/1024:.1f} KiB/s SHA256_MATCH=True", flush=True)

    t0 = time.time()
    _, rp = req("/api/file?path=/runtimes/e171-rust-probe", timeout=20)
    dl_dt = time.time() - t0
    print(f"DL /runtimes/e171-rust-probe: {len(rp)} B in {dl_dt:.3f}s = {len(rp)/dl_dt/1024:.1f} KiB/s ({len(rp)*8/dl_dt/1e6:.2f} Mbit/s) sha256={hashlib.sha256(rp).hexdigest()[:16]}", flush=True)

    # Logout invalidates session
    req("/api/logout", "POST", b"")
    try:
        req("/api/status", headers={"Authorization": f"Bearer {tok}"}, use_cookie=False)
        raise AssertionError("logged-out token still accepted!")
    except urllib.error.HTTPError as e:
        print(f"POST_LOGOUT bearer -> HTTP {e.code} (expected 401)", flush=True)
        assert e.code == 401

    print("=== HOST LINK STATS ===", flush=True)
    print(sh(f"ip -s link show dev {ifname}").stdout, flush=True)

    if KEEP_UP:
        print(f"KEEP_UP=1: leaving http://e171.local/ ({E171_IP}) live on {ifname}", flush=True)
        return 0

    print("=== REBOOT VIA AUTH HTTP ===", flush=True)
    try:
        req("/api/reboot", "POST", b"", headers={"X-E171-Pin": pin}, use_cookie=False, timeout=5)
    except Exception as e:
        print(f"reboot note: {e}", flush=True)
    for i in range(40):
        if vidpid() == "12d1:1436":
            print(f"REBOOT_STOCK_OK t={i*0.5:.1f}s -> 12d1:1436", flush=True)
            print("GOAL_NCM_MDNS_AUTH_PASS", flush=True)
            return 0
        time.sleep(0.5)
    print(f"WARN: reboot timeout, vidpid={vidpid()}", flush=True)
    return 4


if __name__ == "__main__":
    raise SystemExit(main())
