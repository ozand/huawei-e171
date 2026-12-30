#!/usr/bin/env python3
"""End-to-end 3-level A-Parser API v2 cascade demo (local C or live E171 CDC ACM).

Level 1: e171-router (char n-gram Q15, margin gate)
Level 2: e171-moe (bitnet5 loop2, JSON tool-call with args)
SD Card: e171-card (ECDX v1 pread() lookup over all 56 OpenAPI 3.1.0 cards)
Level 3: Host HTTP POST /API/v2 bridge (mock by default, or --url http://...)
"""

import json
import os
import subprocess
import sys
import urllib.request

try:
    import slot_extract as SE
except ImportError:
    SE = None

# Methods that take NO `data` parameters (safe for Level 1 fast-path!)
NO_ARG_ACTIONS = {
    "server.ping", "server.info", "server.restart", "config.get",
    "tasks.list", "tasks.clearCompleted", "parsers.list",
    "presets.list", "proxies.list", "scheduler.list", "files.list",
}


def mock_aparser(payload: dict) -> dict:
    act = payload.get("action", "")
    data = payload.get("data", {})
    table = {
        "server.ping": {"success": 1, "data": "pong"},
        "server.info": {"success": 1, "data": {"pid": 4120, "version": "1.2.1500", "tasks": {"active": 2, "queue": 5}}},
        "tasks.list": {"success": 1, "data": [{"id": 11, "status": "running"}, {"id": 23, "status": "queued"}]},
        "tasks.get": {"success": 1, "data": {"id": data.get("taskId"), "status": "running", "progress": 64}},
        "tasks.control": {"success": 1, "data": {"id": data.get("taskId"), "command": data.get("command"), "applied": True}},
        "tasks.create": {"success": 1, "data": {"taskId": 108, "parser": data.get("parser"), "queued": len(str(data.get("query", "")).split())}},
        "tasks.getResults": {"success": 1, "data": {"id": data.get("taskId"), "rows": 1420, "note": "large payload handled on host"}},
        "requests.run": {"success": 1, "data": {"parser": data.get("parser"), "query": data.get("query"), "results_count": 10}},
        "parsers.list": {"success": 1, "data": ["SE::Google", "SE::Bing", "HTML::LinkExtractor", "Net::DNS"]},
        "presets.list": {"success": 1, "data": ["default", "fast", "deep"]},
        "proxies.list": {"success": 1, "data": {"alive": 48, "total": 50}},
        "scheduler.list": {"success": 1, "data": []},
        "files.list": {"success": 1, "data": ["results_11.txt", "results_23.csv"]},
    }
    return table.get(act, {"success": 1, "data": {"mock_ok": True, "action": act, "echo": data}})


def call_aparser(payload: dict, url: str | None, password: str) -> dict:
    if not url:
        return mock_aparser(payload)
    body = dict(payload)
    if password:
        body["password"] = password
    req = urllib.request.Request(
        url.rstrip("/") + "/API/v2",
        data=json.dumps(body).encode("utf-8"),
        headers={"Content-Type": "application/json"},
    )
    with urllib.request.urlopen(req, timeout=15) as r:
        return json.loads(r.read().decode("utf-8"))


def run_cascade_one(exec_fn, query: str, margin_thr: int, url: str | None, password: str,
                    model_path: str, router_path: str, tok_path: str, cards_path: str,
                    router_bin: str, moe_bin: str, card_bin: str) -> dict:
    # Level 1: e171-router
    r_out = exec_fn([router_bin, router_path, *query.split()])
    lbl, sc_s = r_out.strip().split("|", 1)
    scores = sorted((int(x) for x in sc_s.split(",")), reverse=True)
    margin = scores[0] - scores[1] if len(scores) > 1 else scores[0]

    route = "L1_ROUTER"
    payload = None
    moe_meta = ""
    if margin >= margin_thr and lbl in NO_ARG_ACTIONS:
        payload = {"action": lbl}
    else:
        route = "L2_BITNET5_LOOP2"
        m_out = exec_fn([moe_bin, "--gen", model_path, "-", tok_path, *query.split(), "44"])
        gen_part, meta_part = m_out.strip().split("|PROMPT_TOKS=", 1)
        gen_json = gen_part[4:]
        moe_meta = "PROMPT_TOKS=" + meta_part
        try:
            payload = json.loads(gen_json)
        except Exception:
            payload = {"action": lbl, "_raw_gen": gen_json}

    action = payload.get("action", lbl)
    if SE is not None:
        payload = SE.merge_slots(action, query, payload)
        action = payload.get("action", lbl)
    card_file = "/mnt/cards.bin" if (cards_path == "/apps/cards.bin" and os.path.exists("/mnt/cards.bin")) else cards_path
    card_out = exec_fn([card_bin, card_file, action]).strip()
    api_resp = call_aparser(payload, url, password)
    return {
        "query": query,
        "route": route,
        "router_top1": lbl,
        "router_margin": margin,
        "payload": payload,
        "moe_meta": moe_meta,
        "card": card_out,
        "api_resp": api_resp,
    }


def main():
    args = sys.argv[1:]
    if not args or "--query" not in args:
        print("Usage: cascade_bridge.py --dir DIR --bin-dir BIN --query TEXT [--margin 60000] [--url URL]", file=sys.stderr)
        sys.exit(2)
    def opt(flag, default=None):
        return args[args.index(flag) + 1] if flag in args else default
    d = opt("--dir", "/apps")
    bd = opt("--bin-dir", "/bin")
    query = opt("--query")
    margin_thr = int(opt("--margin", "60000"))
    url = opt("--url")
    password = os.environ.get("APARSER_PASSWORD", "")

    def exec_local(cmd):
        return subprocess.check_output(cmd, text=True)

    res = run_cascade_one(
        exec_local, query, margin_thr, url, password,
        os.path.join(d, "model_bitnet5_loop2.bin"),
        os.path.join(d, "router.bin"),
        os.path.join(d, "tok.bin"),
        os.path.join(d, "cards.bin"),
        os.path.join(bd, "e171-router"),
        os.path.join(bd, "e171-moe"),
        os.path.join(bd, "e171-card"),
    )
    print(json.dumps(res, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
