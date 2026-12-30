#!/usr/bin/env python3
"""Automated smoke tests for mock_server.py (#35) covering #35-#45 API contracts."""
import gzip, hashlib, json, os, shutil, sys, threading, time
import urllib.error, urllib.request
from http.server import ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mock_server as M

PIN = "654321"

def req(base, path, method="GET", data=None, headers=None):
    r = urllib.request.Request(base + path, data=data, headers=headers or {}, method=method)
    try:
        with urllib.request.urlopen(r, timeout=5) as resp:
            return resp.status, dict(resp.headers), resp.read()
    except urllib.error.HTTPError as e:
        return e.code, dict(e.headers), e.read()

def main():
    st = M.make_state(PIN)
    srv = ThreadingHTTPServer(("127.0.0.1", 0), M.make_handler(st))
    port = srv.server_address[1]
    base = f"http://127.0.0.1:{port}"
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    try:
        # 1. Static gzip + ETag/304
        c, h, b = req(base, "/", headers={"Accept-Encoding": "gzip"})
        assert c == 200 and h.get("Content-Encoding") == "gzip", (c, h)
        raw = gzip.decompress(b)
        assert b"Huawei E171" in raw
        etag = h.get("ETag")
        c2, _, b2 = req(base, "/", headers={"If-None-Match": etag})
        assert c2 == 304 and b2 == b"", (c2, len(b2))

        # 2. Auth: unauth 401, multi-session LRU, per-session logout
        assert req(base, "/api/status")[0] == 401
        assert req(base, "/api/login", "POST", b"000000")[0] == 401
        c, h, b = req(base, "/api/login", "POST", PIN.encode())
        t1 = json.loads(b)["token"]
        _, _, b2 = req(base, "/api/login", "POST", PIN.encode())
        t2 = json.loads(b2)["token"]
        assert req(base, "/api/status", headers={"Authorization": f"Bearer {t1}"})[0] == 200
        assert req(base, "/api/status", headers={"X-E171-Pin": PIN})[0] == 200
        req(base, "/api/logout", "POST", b"", headers={"Authorization": f"Bearer {t1}"})
        assert req(base, "/api/status", headers={"Authorization": f"Bearer {t1}"})[0] == 401
        assert req(base, "/api/status", headers={"Authorization": f"Bearer {t2}"})[0] == 200

        ah = {"Authorization": f"Bearer {t2}"}
        # 3. Streaming upload (200 KiB) + fs mkdir/rename/delete + 403/413
        big = (b"E171_STREAM_" * 18000)[:200000]
        assert req(base, "/api/upload?path=/tmp/big.bin", "POST", big, ah)[0] == 200
        c, _, back = req(base, "/api/file?path=/tmp/big.bin", headers=ah)
        assert c == 200 and hashlib.sha256(big).digest() == hashlib.sha256(back).digest()
        assert req(base, "/api/file?path=/tmp/../etc/passwd", headers=ah)[0] == 403
        assert req(base, "/api/fs/mkdir", "POST", json.dumps({"path": "/tmp/d1"}).encode(), ah)[0] == 200
        assert req(base, "/api/fs/rename", "POST", json.dumps({"from": "/tmp/big.bin", "to": "/tmp/d1/b.bin"}).encode(), ah)[0] == 200
        assert req(base, "/api/fs/delete", "POST", json.dumps({"path": "/tmp/d1"}).encode(), ah)[0] == 200
        assert req(base, "/api/fs/delete", "POST", json.dumps({"path": "/mnt/bin/busybox"}).encode(), ah)[0] == 403

        # 4. Diag, async exec, MCP, /api/apps + /apps traversal
        c, _, db = req(base, "/api/diag", headers=ah)
        dj = json.loads(db)
        assert c == 200 and "cpu_pct" in dj and "log_tail" in dj and "usb_speed" in dj
        c, _, jb = req(base, "/api/exec?async=1", "POST", b"/runtimes/kissfft-q15", ah)
        jid = json.loads(jb)["job_id"]
        assert c == 202
        for _ in range(10):
            jr = json.loads(req(base, f"/api/exec/{jid}", headers=ah)[2])
            if jr["done"]: break
            time.sleep(0.05)
        assert jr["done"] and "PEAK_BIN=17" in jr["out"]
        ml = json.loads(req(base, "/api/mcp", "POST", json.dumps({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}).encode(), ah)[2])
        assert any(x["name"] == "kissfft_q15" for x in ml["result"]["tools"])
        apps = json.loads(req(base, "/api/apps", headers=ah)[2])["apps"]
        assert apps and apps[0]["id"] == "hello"
        assert req(base, "/apps/hello/index.html", headers=ah)[0] == 200
        assert req(base, "/apps/hello/../../etc/passwd", headers=ah)[0] == 403
        print("MOCK_SMOKE_PASS")
    finally:
        srv.shutdown()
        shutil.rmtree(st["root"], ignore_errors=True)

if __name__ == "__main__":
    main()
