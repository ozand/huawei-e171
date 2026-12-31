#!/usr/bin/env python3
"""Host-first mock server for e171-net v3 Web UI development (#35).

Simulates e171-httpd endpoints using Python stdlib only and an isolated temp dir.
Usage: E171_PIN=123456 python3 projects/e171-net/mock_server.py [--port 18080]
"""
import argparse, gzip, hashlib, hmac, json, mimetypes, os, queue, secrets
import shutil, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, unquote, urlparse

HERE = os.path.dirname(os.path.abspath(__file__))
WWW_DIR = os.path.join(HERE, "www")
MAX_UPLOAD = 4 * 1024 * 1024
MAX_SESSIONS = 8
MAX_FAIL_IPS = 8
IDLE_TTL_S = 24 * 3600
MIME_EXTRA = {".js": "application/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
              ".json": "application/json", ".log": "text/plain; charset=utf-8", ".svg": "image/svg+xml"}

def mime_for(path):
    ext = os.path.splitext(path)[1].lower()
    if ext in MIME_EXTRA:
        return MIME_EXTRA[ext]
    return mimetypes.guess_type(path)[0] or "application/octet-stream"

def make_state(pin, sandbox=None):
    root = sandbox or tempfile.mkdtemp(prefix="e171-mock-")
    for d in ("tmp", "mnt/bin", "mnt/apps/hello", "runtimes"):
        os.makedirs(os.path.join(root, d), exist_ok=True)
    with open(os.path.join(root, "tmp/demo.txt"), "w") as f:
        f.write("Hello from E171 mock tmp!\n")
    with open(os.path.join(root, "mnt/apps/hello/manifest.json"), "w") as f:
        json.dump({"id": "hello", "title": "Hello App", "entry": "index.html", "icon": "🧪"}, f)
    with open(os.path.join(root, "mnt/apps/hello/index.html"), "w") as f:
        f.write("<!doctype html><h1>Hello from /mnt/apps/hello</h1>")
    return {
        "pin": pin, "root": root, "lock": threading.Lock(), "start": time.time(),
        "sessions": {}, "fails": {}, "jobs": {}, "job_seq": 0,
        "evt_seq": 0, "sse_clients": [], "rx_bytes": 10240, "tx_bytes": 20480,
        "log_lines": ["[boot] Linux 6.1.119-e171-net (mock)", "[usb] CDC NCM 0525:a4a2 UP", "[mdns] e171.local -> 169.254.7.2"],
    }

def emit_evt(st, topic, data):
    with st["lock"]:
        st["evt_seq"] += 1
        msg = f"id: {st['evt_seq']}\nevent: {topic}\ndata: {json.dumps(data)}\n\n"
        st["sse_clients"] = [q for q in st["sse_clients"] if _q_put(q, msg)]

def _q_put(q, msg):
    try:
        q.put_nowait(msg)
        return True
    except queue.Full:
        return False

def map_path(st, p, write=False):
    if not p or not p.startswith("/") or ".." in p.split("/") or ".." in p:
        return None
    if write:
        if not p.startswith("/tmp/") or p == "/tmp/":
            return None
    elif not (p == "/" or p.startswith("/tmp") or p.startswith("/mnt") or p.startswith("/runtimes") or p.startswith("/www")):
        return None
    base = WWW_DIR if p.startswith("/www") else st["root"]
    rel = p[4:] if p.startswith("/www") else p
    full = os.path.realpath(os.path.join(base, rel.lstrip("/")))
    if not full.startswith(os.path.realpath(base)):
        return None
    return full

def mock_cmd_out(cmd):
    c = cmd.strip()
    if c.startswith("/runtimes/kissfft-q15"):
        return 0, "MODE=Q15 NFFT=256 ITERS=200 PEAK_BIN=17 EXPECT=17 MATCH=1 TOTAL_US=255951 PER_FFT_US=1279\n"
    if c.startswith("/bin/micropython"):
        return 0, "42\n"
    if c.startswith("/runtimes/e171-rust-probe"):
        return 0, "rust-armv5te arch=arm ptr_bits=32 max_chunk=64 proto=e171-sidecar-proto/0.1.0\n"
    if c.startswith("/runtimes/e171-router"):
        return 0, "ROUTE=status SCORE=0.98 US=37\n"
    if c.startswith("sleep "):
        time.sleep(min(float(c.split()[1]), 3.0))
        return 0, "slept\n"
    if c.startswith("uname"):
        return 0, "Linux e171 6.1.119-e171-net #1 armv5tejl GNU/Linux (mock)\n"
    return 0, f"[mock] executed: {c}\n"

def make_handler(st):
    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def _send(self, code, ctype, body, extra=None):
            if isinstance(body, str):
                body = body.encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def _json(self, code, obj, extra=None):
            self._send(code, "application/json", json.dumps(obj), extra)

        def _token_from_req(self):
            ah = self.headers.get("Authorization", "")
            if ah.lower().startswith("bearer "):
                return ah[7:].strip()
            ck = self.headers.get("Cookie", "")
            for part in ck.split(";"):
                if part.strip().startswith("e171_sid="):
                    return part.strip()[9:]
            return ""

        def _authed(self):
            pin = self.headers.get("X-E171-Pin", "")
            if pin and hmac.compare_digest(pin, st["pin"]):
                return True
            tok = self._token_from_req()
            now = time.time()
            with st["lock"]:
                if tok in st["sessions"]:
                    if now - st["sessions"][tok] <= IDLE_TTL_S:
                        st["sessions"][tok] = now
                        return True
                    del st["sessions"][tok]
            return False

        def _serve_static(self, full):
            if not full or not os.path.isfile(full):
                return self._json(404, {"error": "not_found"})
            raw = open(full, "rb").read()
            etag = f'"{hashlib.sha256(raw).hexdigest()[:16]}"'
            if self.headers.get("If-None-Match") == etag:
                self.send_response(304)
                self.send_header("ETag", etag)
                self.end_headers()
                return
            extra = {"ETag": etag, "Vary": "Accept-Encoding"}
            body = raw
            if "gzip" in self.headers.get("Accept-Encoding", "").lower():
                body = gzip.compress(raw)
                extra["Content-Encoding"] = "gzip"
            self.send_response(200)
            self.send_header("Content-Type", mime_for(full))
            self.send_header("Content-Length", str(len(body)))
            for k, v in extra.items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            u = urlparse(self.path)
            p, q = u.path, parse_qs(u.query)
            if p in ("/", "/index.html"):
                return self._serve_static(os.path.join(WWW_DIR, "index.html"))
            if p.startswith("/www/") or p in ("/style.css", "/boot-fetch.js", "/wm.js", "/app.js"):
                rel = p[5:] if p.startswith("/www/") else p[1:]
                full = os.path.realpath(os.path.join(WWW_DIR, rel))
                if not full.startswith(os.path.realpath(WWW_DIR)):
                    return self._json(403, {"error": "denied"})
                return self._serve_static(full)
            if p == "/api/auth/state":
                return self._json(200, {"authed": self._authed()})
            if p.startswith("/api/") and not self._authed():
                return self._json(401, {"error": "auth_required"})
            if p == "/api/status":
                return self._json(200, self._status_obj())
            if p == "/api/diag":
                return self._json(200, self._diag_obj())
            if p == "/api/apps":
                return self._json(200, {"apps": self._scan_apps()})
            if p.startswith("/apps/"):
                return self._serve_app(p[6:])
            if p == "/api/events":
                return self._handle_sse()
            if p.startswith("/api/exec/"):
                jid = p[10:]
                with st["lock"]:
                    job = st["jobs"].get(jid)
                return self._json(200, job) if job else self._json(404, {"error": "not_found"})
            if p == "/api/files":
                rp = unquote(q.get("path", ["/mnt"])[0])
                full = map_path(st, rp, False)
                if not full:
                    return self._json(403, {"error": "denied"})
                if not os.path.isdir(full):
                    return self._json(404, {"error": "not_found"})
                ents = [{"name": n, "dir": os.path.isdir(os.path.join(full, n)),
                         "size": os.path.getsize(os.path.join(full, n))} for n in sorted(os.listdir(full))]
                return self._json(200, {"path": rp, "entries": ents})
            if p == "/api/file":
                rp = unquote(q.get("path", [""])[0])
                full = map_path(st, rp, False)
                if not full:
                    return self._json(403, {"error": "denied"})
                if not os.path.isfile(full):
                    return self._json(404, {"error": "not_found"})
                return self._send(200, mime_for(full), open(full, "rb").read())
            return self._json(404, {"error": "unknown_route"})

        def _status_obj(self):
            return {"kernel": "6.1.119-e171-net", "arch": "armv5tejl",
                    "uptime_s": f"{time.time()-st['start']:.2f}", "load": "0.18 0.09 0.03 1/23 23",
                    "mem_total_kb": 24036, "mem_free_kb": 18020, "mem_avail_kb": 17140,
                    "alignment": 2, "sd_ok": True,
                    "usb0": {"ip": "169.254.7.2", "rx_bytes": st["rx_bytes"], "tx_bytes": st["tx_bytes"], "rx_pkts": 88, "tx_pkts": 64}}

        def _diag_obj(self):
            t = time.time() - st["start"]
            st["rx_bytes"] += 1500
            st["tx_bytes"] += 4200
            return {"cpu_pct": round(12 + 8 * (int(t) % 3), 1), "usb_speed": "12 Mbit/s (Full Speed)",
                    "usb_driver": "cdc_ncm", "mtu": 1500,
                    "usb0": {"ip": "169.254.7.2", "rx_bytes": st["rx_bytes"], "tx_bytes": st["tx_bytes"],
                             "rx_bps": 1500, "tx_bps": 4200},
                    "procs": [{"pid": 1, "comm": "init", "rss_kb": 120}, {"pid": 14, "comm": "e171-httpd", "rss_kb": 680}],
                    "log_tail": "\n".join(st["log_lines"][-20:]) + "\n"}

        def _scan_apps(self):
            seen, out = set(), []
            for base in (os.path.join(st["root"], "mnt/apps"), os.path.join(HERE, "apps")):
                if not os.path.isdir(base): continue
                for d in sorted(os.listdir(base)):
                    mf = os.path.join(base, d, "manifest.json")
                    if os.path.isfile(mf):
                        try:
                            j = json.load(open(mf, encoding="utf-8"))
                            if j.get("id") and j.get("entry") and j["id"] not in seen:
                                seen.add(j["id"]); out.append(j)
                        except Exception:
                            pass
            return out

        def _serve_app(self, rel):
            if ".." in rel or rel.startswith("/"):
                return self._json(403, {"error": "denied"})
            for raw_base in (os.path.join(st["root"], "mnt/apps"), os.path.join(HERE, "apps")):
                base = os.path.realpath(raw_base)
                full = os.path.realpath(os.path.join(base, rel))
                if not full.startswith(base + os.sep):
                    return self._json(403, {"error": "denied"})
                if os.path.isfile(full):
                    return self._serve_static(full)
            return self._json(404, {"error": "not_found"})

        def _handle_sse(self):
            q = queue.Queue(maxsize=16)
            with st["lock"]:
                st["sse_clients"] = [q] # last-wins single client
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            emit_evt(st, "system.status", self._status_obj())
            try:
                for _ in range(10):
                    try:
                        msg = q.get(timeout=1.0)
                    except queue.Empty:
                        emit_evt(st, "system.status", self._status_obj())
                        continue
                    self.wfile.write(msg.encode("utf-8"))
                    self.wfile.flush()
            except Exception:
                pass

        def do_POST(self):
            u = urlparse(self.path)
            p, q = u.path, parse_qs(u.query)
            cl = int(self.headers.get("Content-Length", "0"))
            if p == "/api/upload":
                if not self._authed():
                    return self._json(401, {"error": "auth_required"})
                if cl > MAX_UPLOAD:
                    return self._json(413, {"error": "too_large"})
                rp = unquote(q.get("path", [""])[0])
                full = map_path(st, rp, True)
                if not full:
                    return self._json(403, {"error": "only_/tmp_allowed"})
                rem, tmpf = cl, full + ".part"
                with open(tmpf, "wb") as f:
                    while rem > 0:
                        chunk = self.rfile.read(min(8192, rem))
                        if not chunk:
                            break
                        f.write(chunk)
                        rem -= len(chunk)
                os.replace(tmpf, full)
                emit_evt(st, "fs.changed", {"op": "upload", "path": rp})
                return self._json(200, {"ok": True, "bytes": cl})
            body = self.rfile.read(min(cl, 65536)) if cl > 0 else b""
            if p == "/api/login":
                ip = self.client_address[0]
                now = time.time()
                with st["lock"]:
                    ent = st["fails"].get(ip, {"n": 0, "until": 0, "lvl": 0})
                    if now < ent["until"]:
                        ra = str(max(1, int(ent["until"] - now)))
                        return self._json(429, {"error": "cooldown"}, {"Retry-After": ra})
                pin = body.decode("utf-8", "ignore").strip()
                if hmac.compare_digest(pin, st["pin"]):
                    tok = secrets.token_hex(16)
                    with st["lock"]:
                        st["fails"].pop(ip, None)
                        if len(st["sessions"]) >= MAX_SESSIONS:
                            oldest = min(st["sessions"], key=st["sessions"].get)
                            del st["sessions"][oldest]
                        st["sessions"][tok] = now
                    return self._json(200, {"ok": True, "token": tok},
                                      {"Set-Cookie": f"e171_sid={tok}; Path=/; HttpOnly; SameSite=Lax"})
                with st["lock"]:
                    ent["n"] += 1
                    if ent["n"] >= 5:
                        ent["until"] = now + (15 << min(ent["lvl"], 4))
                        ent["lvl"] += 1
                        ent["n"] = 0
                    if len(st["fails"]) >= MAX_FAIL_IPS and ip not in st["fails"]:
                        st["fails"].pop(next(iter(st["fails"])))
                    st["fails"][ip] = ent
                return self._json(401, {"error": "bad_pin"})
            if p == "/api/logout":
                tok = self._token_from_req()
                with st["lock"]:
                    st["sessions"].pop(tok, None)
                return self._json(200, {"ok": True}, {"Set-Cookie": "e171_sid=; Path=/; Max-Age=0"})
            if p.startswith("/api/") and not self._authed():
                return self._json(401, {"error": "auth_required"})
            if p == "/api/fs/mkdir":
                rp = (json.loads(body or b"{}")).get("path", "")
                full = map_path(st, rp, True)
                if not full: return self._json(403, {"error": "only_/tmp_allowed"})
                os.makedirs(full, exist_ok=True)
                emit_evt(st, "fs.changed", {"op": "mkdir", "path": rp})
                return self._json(200, {"ok": True})
            if p == "/api/fs/delete":
                rp = (json.loads(body or b"{}")).get("path", "")
                full = map_path(st, rp, True)
                if not full: return self._json(403, {"error": "only_/tmp_allowed"})
                if os.path.isdir(full): shutil.rmtree(full)
                elif os.path.exists(full): os.remove(full)
                else: return self._json(404, {"error": "not_found"})
                emit_evt(st, "fs.changed", {"op": "delete", "path": rp})
                return self._json(200, {"ok": True})
            if p == "/api/fs/rename":
                j = json.loads(body or b"{}")
                fa, fb = map_path(st, j.get("from", ""), True), map_path(st, j.get("to", ""), True)
                if not fa or not fb: return self._json(403, {"error": "only_/tmp_allowed"})
                if not os.path.exists(fa): return self._json(404, {"error": "not_found"})
                os.replace(fa, fb)
                emit_evt(st, "fs.changed", {"op": "rename", "from": j.get("from"), "to": j.get("to")})
                return self._json(200, {"ok": True})
            if p == "/api/exec":
                cmd = body.decode("utf-8", "ignore").strip()
                if q.get("async", ["0"])[0] == "1":
                    with st["lock"]:
                        st["job_seq"] += 1
                        jid = f"j{st['job_seq']}"
                        st["jobs"][jid] = {"id": jid, "done": False, "rc": None, "out": ""}
                    def _run():
                        rc, out = mock_cmd_out(cmd)
                        with st["lock"]:
                            st["jobs"][jid] = {"id": jid, "done": True, "rc": rc, "out": out}
                        emit_evt(st, "exec.done", {"id": jid, "rc": rc})
                    threading.Thread(target=_run, daemon=True).start()
                    return self._json(202, {"job_id": jid})
                rc, out = mock_cmd_out(cmd)
                return self._json(200, {"rc": rc, "out": out})
            if p == "/api/mcp":
                return self._handle_mcp(body)
            if p == "/api/reboot":
                return self._json(200, {"rebooting": True, "mock": True})
            return self._json(404, {"error": "unknown_route"})

        def _handle_mcp(self, body):
            try:
                req = json.loads(body.decode("utf-8"))
                assert isinstance(req, dict)
            except Exception:
                return self._json(200, {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "parse error"}})
            rid, meth = req.get("id"), req.get("method", "")
            if meth == "tools/list":
                tools = [{"name": n} for n in ("status", "diag", "list_files", "read_file", "kissfft_q15", "rust_probe_info")]
                return self._json(200, {"jsonrpc": "2.0", "id": rid, "result": {"tools": tools}})
            if meth == "tools/call":
                tname = (req.get("params") or {}).get("name", "")
                if tname == "status": res = self._status_obj()
                elif tname == "diag": res = self._diag_obj()
                elif tname == "kissfft_q15": res = {"out": mock_cmd_out("/runtimes/kissfft-q15")[1]}
                elif tname == "rust_probe_info": res = {"out": mock_cmd_out("/runtimes/e171-rust-probe info")[1]}
                else: return self._json(200, {"jsonrpc": "2.0", "id": rid, "error": {"code": -32601, "message": "unknown tool"}})
                return self._json(200, {"jsonrpc": "2.0", "id": rid, "result": res})
            return self._json(200, {"jsonrpc": "2.0", "id": rid, "error": {"code": -32601, "message": "method not found"}})
    return H

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=18080)
    args = ap.parse_args()
    pin = os.environ.get("E171_PIN", "123456")
    st = make_state(pin)
    srv = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(st))
    print(f"e171-net mock server at http://127.0.0.1:{args.port}/ (sandbox={st['root']})", flush=True)
    try: srv.serve_forever()
    except KeyboardInterrupt: pass
    finally: shutil.rmtree(st["root"], ignore_errors=True)

if __name__ == "__main__":
    main()
