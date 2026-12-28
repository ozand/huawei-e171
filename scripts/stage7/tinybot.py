# tinybot.py - compact MicroPython tool agent for Huawei E171 (RAM-boot, /tmp state)
import gc, json, os, sys, time

STATE_PATH = "/tmp/tinybot_state.json"
SYS_PROMPT = (
    "You are tinybot running on Linux 6.1.119 inside a Huawei E171 ARMv5TE modem (32 MiB RAM). "
    "Use tools when helpful. Notes are saved in /tmp (tmpfs). Keep answers concise."
)
TOOLS_SPEC = [
    {"type": "function", "function": {"name": "list_dir", "description": "List directory entries",
     "parameters": {"type": "object", "properties": {"path": {"type": "string"}}}}},
    {"type": "function", "function": {"name": "read_file", "description": "Read up to max_bytes of a file",
     "parameters": {"type": "object", "properties": {"path": {"type": "string"}, "max_bytes": {"type": "integer"}}, "required": ["path"]}}},
    {"type": "function", "function": {"name": "free_mem", "description": "Show RAM and MicroPython GC memory",
     "parameters": {"type": "object", "properties": {}}}},
    {"type": "function", "function": {"name": "uptime", "description": "Show Linux uptime",
     "parameters": {"type": "object", "properties": {}}}},
    {"type": "function", "function": {"name": "calc", "description": "Safe arithmetic (+ - * / // % ** parens)",
     "parameters": {"type": "object", "properties": {"expr": {"type": "string"}}, "required": ["expr"]}}},
    {"type": "function", "function": {"name": "note_save", "description": "Save a short note in /tmp (tmpfs)",
     "parameters": {"type": "object", "properties": {"name": {"type": "string"}, "text": {"type": "string"}}, "required": ["name", "text"]}}},
]

def _safe_text(raw):
    try:
        return raw.decode("utf-8")
    except Exception:
        return "".join(chr(b) if (32 <= b < 127 or b in (9, 10, 13)) else "." for b in raw)

def _calc_tokens(s):
    out, i, n = [], 0, len(s)
    while i < n:
        c = s[i]
        if c in " \t\r\n":
            i += 1
        elif c.isdigit() or c == ".":
            j, dot = i, False
            while j < n and (s[j].isdigit() or (s[j] == "." and not dot)):
                if s[j] == ".": dot = True
                j += 1
            out.append(("N", float(s[i:j]) if dot else int(s[i:j])))
            i = j
        elif s[i:i + 2] in ("//", "**"):
            out.append(("O", s[i:i + 2])); i += 2
        elif c in "+-*/%()":
            out.append(("O", c)); i += 1
        else:
            raise ValueError("bad char: " + c)
    return out

class _Calc:
    def __init__(self, toks): self.t, self.i = toks, 0
    def peek(self): return self.t[self.i] if self.i < len(self.t) else (None, None)
    def take(self): tok = self.t[self.i]; self.i += 1; return tok
    def expr(self):
        v = self.term()
        while self.peek()[1] in ("+", "-"):
            op = self.take()[1]; r = self.term()
            v = v + r if op == "+" else v - r
        return v
    def term(self):
        v = self.power()
        while self.peek()[1] in ("*", "/", "//", "%"):
            op = self.take()[1]; r = self.power()
            v = v * r if op == "*" else (v / r if op == "/" else (v // r if op == "//" else v % r))
        return v
    def power(self):
        v = self.unary()
        if self.peek()[1] == "**":
            self.take(); e = self.power()
            if abs(e) > 256 or (isinstance(v, int) and abs(v) > 10**6 and e > 16):
                raise ValueError("exponent too large")
            v = v ** e
        return v
    def unary(self):
        if self.peek()[1] == "+": self.take(); return self.unary()
        if self.peek()[1] == "-": self.take(); return -self.unary()
        return self.atom()
    def atom(self):
        k, v = self.peek()
        if k == "N": self.take(); return v
        if v == "(":
            self.take(); res = self.expr()
            if self.peek()[1] != ")": raise ValueError("missing )")
            self.take(); return res
        raise ValueError("unexpected token")

def tool_list_dir(args):
    path = args.get("path", "/mnt") or "/mnt"
    items = sorted(os.listdir(path))
    extra = len(items) - 40
    res = ", ".join(items[:40])
    if extra > 0: res += " ...(+%d)" % extra
    return res or "(empty)"

def tool_read_file(args):
    path = args.get("path", "")
    limit = int(args.get("max_bytes", 512))
    if limit < 1: limit = 1
    if limit > 1024: limit = 1024
    with open(path, "rb") as f:
        data = f.read(limit)
    return _safe_text(data)

def tool_free_mem(_args):
    info = []
    with open("/proc/meminfo", "r") as f:
        for line in f:
            for k in ("MemTotal:", "MemFree:", "MemAvailable:", "Cached:"):
                if line.startswith(k): info.append(" ".join(line.split()))
    gc.collect()
    if hasattr(gc, "mem_free"):
        info.append("gc_free=%d gc_alloc=%d" % (gc.mem_free(), gc.mem_alloc()))
    return "; ".join(info)

def tool_uptime(_args):
    with open("/proc/uptime", "r") as f:
        up = f.read().strip().split()[0]
    return "uptime_s=%s epoch=%d" % (up, int(time.time()))

def tool_calc(args):
    expr = str(args.get("expr", "")).strip()
    if not expr or len(expr) > 128: raise ValueError("invalid expr length")
    p = _Calc(_calc_tokens(expr))
    val = p.expr()
    if p.i != len(p.t): raise ValueError("trailing token")
    return str(val)

def tool_note_save(args):
    raw = str(args.get("name", "note.txt"))
    safe = "".join(c for c in raw if ("0" <= c <= "9" or "a" <= c <= "z" or "A" <= c <= "Z" or c in "._-")).lstrip(".")
    if not safe: safe = "note.txt"
    text = str(args.get("text", ""))[:2048]
    dst = "/tmp/" + safe
    with open(dst, "w") as f:
        f.write(text)
    return "saved %s (%d bytes)" % (dst, len(text))

TOOLS = {
    "list_dir": tool_list_dir, "read_file": tool_read_file,
    "free_mem": tool_free_mem, "uptime": tool_uptime,
    "calc": tool_calc, "note_save": tool_note_save,
}

def _load_state():
    try:
        with open(STATE_PATH, "r") as f: return json.load(f)
    except Exception:
        return [{"role": "system", "content": SYS_PROMPT}]

def _save_state(msgs):
    if len(msgs) > 12:
        msgs = [msgs[0]] + msgs[-11:]
    with open(STATE_PATH, "w") as f: json.dump(msgs, f)

def handle_req(req):
    op = req.get("op", "")
    if op == "tools":
        return {"action": "tools", "tools": TOOLS_SPEC}
    if op == "reset":
        _save_state([{"role": "system", "content": SYS_PROMPT}])
        return {"action": "done", "reply": "state reset"}
    if op == "tool":
        name, args = req.get("name", ""), req.get("args", {})
        fn = TOOLS.get(name)
        if not fn: return {"action": "error", "error": "unknown tool: " + name}
        try: return {"action": "tool_result", "name": name, "result": fn(args)}
        except Exception as e: return {"action": "error", "error": str(e)}
    if op == "start":
        msgs = [{"role": "system", "content": SYS_PROMPT},
                {"role": "user", "content": str(req.get("prompt", ""))}]
        _save_state(msgs)
        return {"action": "llm", "messages": msgs}
    if op == "llm_resp":
        msgs = _load_state()
        msg = req.get("message", {})
        tcs = msg.get("tool_calls") or []
        if tcs:
            msgs.append({"role": "assistant", "content": msg.get("content"), "tool_calls": tcs})
            events = []
            for tc in tcs:
                fn_info = tc.get("function") or {}
                name = fn_info.get("name", "")
                raw_args = fn_info.get("arguments", "{}")
                try:
                    args = json.loads(raw_args) if isinstance(raw_args, str) else (raw_args or {})
                    res = TOOLS[name](args) if name in TOOLS else ("error: unknown tool " + name)
                except Exception as e:
                    res = "error: " + str(e)
                res_s = str(res)[:600]
                msgs.append({"role": "tool", "tool_call_id": tc.get("id", ""), "name": name, "content": res_s})
                events.append({"name": name, "result": res_s})
            gc.collect()
            _save_state(msgs)
            return {"action": "llm", "messages": msgs, "tool_events": events}
        reply = msg.get("content") or ""
        msgs.append({"role": "assistant", "content": reply})
        _save_state(msgs)
        return {"action": "done", "reply": reply}
    return {"action": "error", "error": "unknown op: " + op}

def main():
    raw = sys.stdin.read().strip()
    if not raw:
        sys.stdout.write('{"action":"error","error":"empty input"}\n')
        return
    try:
        out = handle_req(json.loads(raw))
    except Exception as e:
        out = {"action": "error", "error": str(e)}
    sys.stdout.write(json.dumps(out) + "\n")

if __name__ == "__main__":
    main()
