#!/usr/bin/env python3
"""Comprehensive live RAM-only E2E test for e171-net v3 (#36-#45)."""
import gzip, hashlib, http.client, json, os, socket, sys, time
import urllib.error, urllib.request

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")
E171_IP = os.environ.get("E171_IP", "169.254.7.2")
PIN_FILE = os.environ.get("E171_PIN_FILE", "/home/ozand/.cache/e171-stage2/out/e171_pin.txt")
KEEP_UP = os.environ.get("E171_KEEP_UP", "0") == "1"

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import e171_net_boot as B

def vidpid(p=TARGET_USB):
    try:
        return open(f"/sys/bus/usb/devices/{p}/idVendor").read().strip() + ":" + open(f"/sys/bus/usb/devices/{p}/idProduct").read().strip()
    except OSError:
        return "none"

def req(path, method="GET", data=None, headers=None, timeout=12):
    r = urllib.request.Request(f"http://{E171_IP}{path}", data=data, headers=headers or {}, method=method)
    try:
        with urllib.request.urlopen(r, timeout=timeout) as resp:
            return resp.status, dict(resp.headers), resp.read()
    except urllib.error.HTTPError as e:
        return e.code, dict(e.headers), e.read()

def wait_stock(timeout_s=40):
    for i in range(timeout_s * 2):
        if vidpid() in ("12d1:1436", "12d1:1001"):
            return True
        time.sleep(0.5)
    return False

def main():
    pin = open(PIN_FILE).read().strip()
    vp = vidpid()
    print(f"PRE: {TARGET_USB} = {vp}", flush=True)
    if vp == "0525:a4a2":
        print("[prep] rebooting existing v2 session to 12d1:1436...", flush=True)
        try:
            req("/api/reboot", "POST", b"", {"X-E171-Pin": pin}, timeout=4)
        except Exception:
            pass
        assert wait_stock(35), f"failed to return to stock: {vidpid()}"
        print(f"[prep] back at {vidpid()}", flush=True)
    assert vidpid() in ("12d1:1436", "12d1:1001"), f"unexpected vidpid: {vidpid()}"

    B.boot_net()
    for i in range(40):
        if vidpid() == "0525:a4a2":
            print(f"[usb] t={i*0.5:.1f}s 0525:a4a2", flush=True)
            break
        time.sleep(0.5)
    for i in range(30):
        try:
            if req("/api/auth/state", timeout=2)[0] == 200:
                print(f"[http] ready t={i*0.5:.1f}s", flush=True)
                break
        except Exception:
            time.sleep(0.5)
    else:
        raise RuntimeError("httpd not ready")

    # #36: gzip + ETag/304 + MIME
    c, h, b = req("/", headers={"Accept-Encoding": "gzip"})
    assert c == 200 and h.get("Content-Encoding") == "gzip", (c, h)
    raw = gzip.decompress(b)
    assert b"Huawei E171 OS" in raw
    etag = h.get("ETag")
    c304, _, b304 = req("/", headers={"Accept-Encoding": "gzip", "If-None-Match": etag})
    assert c304 == 304 and b304 == b"", (c304, len(b304))
    _, hcss, _ = req("/style.css", headers={"Accept-Encoding": "gzip"})
    assert "text/css" in hcss.get("Content-Type", ""), hcss
    print(f"[#36 PASS] / gz={len(b)}B raw={len(raw)}B ETag={etag} -> 304", flush=True)

    # #39: multi-session auth + per-session logout
    assert req("/api/status")[0] == 401
    t1 = json.loads(req("/api/login", "POST", pin.encode())[2])["token"]
    t2 = json.loads(req("/api/login", "POST", pin.encode())[2])["token"]
    assert req("/api/status", headers={"Authorization": f"Bearer {t1}"})[0] == 200
    assert req("/api/status", headers={"X-E171-Pin": pin})[0] == 200
    req("/api/logout", "POST", b"", headers={"Authorization": f"Bearer {t1}"})
    assert req("/api/status", headers={"Authorization": f"Bearer {t1}"})[0] == 401
    assert req("/api/status", headers={"Authorization": f"Bearer {t2}"})[0] == 200
    print("[#39 PASS] multi-session + selective logout verified", flush=True)
    ah = {"Authorization": f"Bearer {t2}"}

    # #37: streaming upload 256 KiB + mkdir/rename/delete + 403/413
    big = (b"E171V3_STRM_" * 22000)[:262144]
    t0 = time.time()
    assert req("/api/upload?path=/tmp/big256.bin", "POST", big, ah, timeout=20)[0] == 200
    up_dt = time.time() - t0
    c, _, back = req("/api/file?path=/tmp/big256.bin", headers=ah, timeout=20)
    assert c == 200 and hashlib.sha256(big).digest() == hashlib.sha256(back).digest()
    assert req("/api/fs/mkdir", "POST", json.dumps({"path": "/tmp/d1"}).encode(), ah)[0] == 200
    assert req("/api/fs/rename", "POST", json.dumps({"from": "/tmp/big256.bin", "to": "/tmp/d1/b.bin"}).encode(), ah)[0] == 200
    assert req("/api/fs/delete", "POST", json.dumps({"path": "/tmp/d1"}).encode(), ah)[0] == 200
    assert req("/api/fs/delete", "POST", json.dumps({"path": "/mnt/bin/busybox"}).encode(), ah)[0] == 403
    assert req("/api/file?path=/tmp/../etc/passwd", headers=ah)[0] == 403
    print(f"[#37 PASS] stream upload 256 KiB in {up_dt:.2f}s ({len(big)/up_dt/1024:.1f} KiB/s) + mkdir/rename/delete", flush=True)

    # #38: /api/diag (honest cpu_pct separating e171ncm + non-empty log_tail)
    dj1 = json.loads(req("/api/diag", headers=ah)[2])
    time.sleep(0.5)
    dj2 = json.loads(req("/api/diag", headers=ah)[2])
    assert "cpu_pct" in dj2 and "cpu_raw_pct" in dj2 and "ncm_cpu_pct" in dj2, dj2
    assert dj2.get("log_src") in ("e171log", "klog") and len(dj2.get("log_tail", "")) > 0, (dj2.get("log_src"), len(dj2.get("log_tail", "")))
    print(f"[#38 PASS] diag cpu={dj2['cpu_pct']}% raw={dj2['cpu_raw_pct']}% ncm={dj2['ncm_cpu_pct']}% rx_bps={dj2['usb0']['rx_bps']} log_src={dj2['log_src']} log_len={len(dj2['log_tail'])}", flush=True)

    # #40: async exec (non-blocking) + SSE
    t0 = time.time()
    c, _, jb = req("/api/exec?async=1", "POST", b"sleep 2; echo ASYNC_OK", ah)
    dt_q = time.time() - t0
    jid = json.loads(jb)["job_id"]
    assert c == 202 and dt_q < 0.5, (c, dt_q)
    assert req("/api/status", headers=ah, timeout=2)[0] == 200
    for _ in range(25):
        jr = json.loads(req(f"/api/exec/{jid}", headers=ah)[2])
        if jr["done"]: break
        time.sleep(0.2)
    assert jr["done"] and "ASYNC_OK" in jr["out"], jr
    conn = http.client.HTTPConnection(E171_IP, 80, timeout=5)
    conn.request("GET", "/api/events", headers=ah)
    resp = conn.getresponse()
    assert resp.status == 200 and "text/event-stream" in resp.getheader("Content-Type", "")
    sse_chunk = resp.read(256).decode("utf-8", "ignore")
    conn.close()
    assert "id:" in sse_chunk and "event: system.status" in sse_chunk, sse_chunk
    print(f"[#40 PASS] async exec queued in {dt_q*1000:.0f}ms + SSE ok", flush=True)

    # #44: /api/mcp proxying full 12-tool e171-mcp
    ml = json.loads(req("/api/mcp", "POST", json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}).encode(), ah)[2])
    names = [x["name"] for x in ml["result"]["tools"]]
    assert len(names) == 12 and "dsp_fft" in names and "proto_crc16" in names and "dsp_anomaly" in names, names
    mc = json.loads(req("/api/mcp", "POST", json.dumps({"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "dsp_fft", "arguments": {}}}).encode(), ah)[2])
    mc_crc = json.loads(req("/api/mcp", "POST", json.dumps({"jsonrpc": "2.0", "id": 3, "method": "tools/call", "params": {"name": "proto_crc16", "arguments": {"text": "abc"}}}).encode(), ah)[2])
    assert "PEAK_BIN=17" in json.dumps(mc["result"]), mc
    assert "0x" in json.dumps(mc_crc["result"]), mc_crc
    print(f"[#44 PASS] /api/mcp 12 tools ok + dsp_fft + proto_crc16", flush=True)

    # #45: /api/apps + traversal guard
    apps = json.loads(req("/api/apps", headers=ah)[2])
    assert isinstance(apps.get("apps"), list)
    assert req("/apps/hello/../../etc/passwd", headers=ah)[0] == 403
    print(f"[#45 PASS] /api/apps len={len(apps['apps'])} traversal=403", flush=True)

    if KEEP_UP:
        print(f"KEEP_UP=1: leaving v3 live at http://e171.local/ ({E171_IP})", flush=True)
        return
    try:
        req("/api/reboot", "POST", b"", ah, timeout=4)
    except Exception:
        pass
    assert wait_stock(35), f"reboot timeout: {vidpid()}"
    print("GOAL_E171_NET_V3_LIVE_PASS", flush=True)

if __name__ == "__main__":
    main()
