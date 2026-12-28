#!/usr/bin/env python3
"""Host-side OpenAI-compatible proxy for Huawei E171 tinybot over /dev/ttyACM*.

Env:
  OPENAI_BASE_URL   Base URL of OpenAI-compatible API (e.g. http://127.0.0.1:4000/v1)
  OPENAI_API_KEY    Optional bearer token (never hardcoded or logged)
  OPENAI_MODEL      Model name (default: gpt-4o-mini)
  E171_USB          USB sysfs device path for auto-detect (default: 3-3.3.2)
"""
import argparse, glob, http.server, json, os, select, sys, termios, threading, time, urllib.request

TARGET_USB = os.environ.get("E171_USB", "3-3.3.2")


def find_acm_tty(vid="0525", pid="a4a7", timeout=25.0):
    end = time.time() + timeout
    while time.time() < end:
        base = f"/sys/bus/usb/devices/{TARGET_USB}"
        if os.path.exists(f"{base}/idVendor"):
            v = open(f"{base}/idVendor").read().strip()
            p = open(f"{base}/idProduct").read().strip()
            if v == vid and p == pid:
                hits = sorted(glob.glob(f"{base}:*/tty/ttyACM*"))
                if hits:
                    return "/dev/" + os.path.basename(hits[0])
        time.sleep(0.25)
    raise RuntimeError(f"timed out waiting for {TARGET_USB} {vid}:{pid} ttyACM*")


def open_raw(path):
    for _ in range(40):
        try:
            fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            attrs = termios.tcgetattr(fd)
            attrs[0] = attrs[1] = attrs[3] = 0
            attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
            termios.tcsetattr(fd, termios.TCSANOW, attrs)
            return fd
        except OSError:
            time.sleep(0.2)
    raise RuntimeError(f"failed to open {path}")


def read_exact_or_quiet(fd, wait_s=3.0, expect_len=None, quiet_s=0.12):
    buf = bytearray()
    end = time.time() + wait_s
    qend = None
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if r:
            chunk = os.read(fd, 4096)
            if chunk:
                buf.extend(chunk)
                if expect_len is not None and len(buf) >= expect_len:
                    return bytes(buf[:expect_len])
                qend = time.time() + quiet_s
        elif qend and time.time() >= qend:
            break
    return bytes(buf)


def send_line(fd, line, wait_s=3.0):
    os.write(fd, (line + "\n").encode("ascii"))
    return read_exact_or_quiet(fd, wait_s=wait_s).decode("ascii", errors="replace").strip()


def bot_rpc(fd, obj, chunk_sz=50):
    payload = json.dumps(obj, ensure_ascii=True, separators=(",", ":")).encode("ascii")
    ack = send_line(fd, "BOT_CLR", 2.0)
    if not ack.startswith("BOT_OK"):
        raise RuntimeError(f"BOT_CLR failed: {ack!r}")
    for off in range(0, len(payload), chunk_sz):
        part = payload[off:off + chunk_sz].decode("ascii")
        ack = send_line(fd, "BOT_APP " + part, 2.0)
        if not ack.startswith("BOT_OK"):
            raise RuntimeError(f"BOT_APP failed at {off}: {ack!r}")
    hdr = send_line(fd, "BOT_RUN", 18.0)
    if not hdr.startswith("BOT_LEN "):
        raise RuntimeError(f"BOT_RUN failed: {hdr!r}")
    total = int(hdr.split()[1])
    raw = bytearray()
    while len(raw) < total:
        need = min(512, total - len(raw))
        os.write(fd, f"BOT_GET {len(raw)}\n".encode("ascii"))
        part = read_exact_or_quiet(fd, wait_s=3.0, expect_len=need, quiet_s=0.2)
        if not part:
            raise RuntimeError(f"BOT_GET short read at {len(raw)}/{total}")
        raw.extend(part)
    return json.loads(raw.decode("utf-8"))


def _chat_url(base_url):
    b = base_url.rstrip("/")
    return b + "/chat/completions" if b.endswith("/v1") else b + "/v1/chat/completions"


def call_openai(base_url, api_key, model, messages, tools):
    url = _chat_url(base_url)
    body = {"model": model, "messages": messages, "tools": tools, "tool_choice": "auto"}
    headers = {"Content-Type": "application/json"}
    if api_key:
        headers["Authorization"] = "Bearer " + api_key
    req = urllib.request.Request(url, data=json.dumps(body).encode("utf-8"), headers=headers, method="POST")
    with urllib.request.urlopen(req, timeout=45) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    msg = data["choices"][0]["message"]
    slim = {"role": msg.get("role", "assistant"), "content": msg.get("content")}
    if msg.get("tool_calls"):
        slim["tool_calls"] = [
            {"id": tc.get("id", f"tc_{i}"), "type": "function",
             "function": {"name": tc["function"]["name"], "arguments": tc["function"]["arguments"]}}
            for i, tc in enumerate(msg["tool_calls"])
        ]
    return slim


class _MockHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        return

    def do_POST(self):
        ln = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(ln).decode("utf-8"))
        msgs = req.get("messages", [])
        tool_msgs = [m for m in msgs if m.get("role") == "tool"]
        if not tool_msgs:
            msg = {
                "role": "assistant",
                "content": None,
                "tool_calls": [
                    {"id": "call_1", "type": "function", "function": {"name": "free_mem", "arguments": "{}"}},
                    {"id": "call_2", "type": "function", "function": {"name": "uptime", "arguments": "{}"}},
                    {"id": "call_3", "type": "function", "function": {"name": "calc", "arguments": '{"expr":"2**40+7"}'}},
                    {"id": "call_4", "type": "function", "function": {"name": "note_save", "arguments": '{"name":"tinybot_ok.txt","text":"hello-from-e171"}'}},
                    {"id": "call_5", "type": "function", "function": {"name": "read_file", "arguments": '{"path":"/tmp/tinybot_ok.txt","max_bytes":64}'}},
                    {"id": "call_6", "type": "function", "function": {"name": "list_dir", "arguments": '{"path":"/tmp"}'}},
                ],
            }
        else:
            summary = " | ".join(f"{m.get('name')}={m.get('content')}" for m in tool_msgs)
            msg = {"role": "assistant", "content": "MOCK_SUMMARY: " + summary}
        out = json.dumps({"id": "mock-1", "choices": [{"index": 0, "message": msg, "finish_reason": "stop"}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)


def start_mock_server():
    srv = http.server.HTTPServer(("127.0.0.1", 0), _MockHandler)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    return srv, f"http://127.0.0.1:{port}/v1"


def run_turn(fd, prompt, base_url, api_key, model, max_steps=6):
    tinfo = bot_rpc(fd, {"op": "tools"})
    tools = tinfo.get("tools", [])
    resp = bot_rpc(fd, {"op": "start", "prompt": prompt})
    for step in range(max_steps):
        act = resp.get("action")
        if act == "done":
            return resp.get("reply", "")
        if act != "llm":
            raise RuntimeError(f"unexpected action at step {step}: {resp}")
        for ev in resp.get("tool_events", []):
            print(f"[tool] {ev['name']} -> {ev['result']}", flush=True)
        llm_msg = call_openai(base_url, api_key, model, resp["messages"], tools)
        if llm_msg.get("tool_calls"):
            print(f"[llm] step={step} tool_calls={[tc['function']['name'] for tc in llm_msg['tool_calls']]}", flush=True)
        resp = bot_rpc(fd, {"op": "llm_resp", "message": llm_msg})
    raise RuntimeError(f"max_steps={max_steps} reached without done")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--acm", default="", help="explicit /dev/ttyACM* path")
    ap.add_argument("--prompt", default="Check free_mem, uptime, calc 2**40+7, save note and list /tmp.")
    ap.add_argument("--mock", action="store_true", help="use local mock OpenAI-compatible HTTP server")
    args = ap.parse_args()

    base_url = os.environ.get("OPENAI_BASE_URL", "").strip()
    api_key = os.environ.get("OPENAI_API_KEY", "").strip()
    model = os.environ.get("OPENAI_MODEL", "gpt-4o-mini").strip() or "gpt-4o-mini"
    srv = None
    if args.mock or not base_url:
        srv, base_url = start_mock_server()
        api_key = ""
        model = "mock-e171"
        print(f"[proxy] using local mock OpenAI-compatible endpoint: {base_url}", flush=True)
    else:
        print(f"[proxy] endpoint={_chat_url(base_url)} model={model} key={'set' if api_key else 'unset'}", flush=True)

    acm = args.acm or find_acm_tty()
    fd = open_raw(acm)
    try:
        reply = run_turn(fd, args.prompt, base_url, api_key, model)
        print(f"[reply] {reply}", flush=True)
    finally:
        os.close(fd)
        if srv:
            srv.shutdown()


if __name__ == "__main__":
    main()
