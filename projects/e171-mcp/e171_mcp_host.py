#!/usr/bin/env python3
"""Thin host stdio MCP adapter bridging any MCP client to Huawei E171.

Unifies all 3 modes (per ADR-001 / ADR-003):
  - 12d1:1436 (stock 0:AMSS): read-only PII-redacted `modem_probe`
  - 12d1:1001 (DMSS): `e171_boot_linux` (RAM-only, zero NAND writes)
  - 0525:a4a7 (Linux runtime): transparently forwards to on-device `e171-mcp`
"""
import json
import os
import sys

sys.path.insert(0, os.environ.get("E171_RT_DIR", "/home/ozand/.cache/e171-stage2/work/e171-runtime"))
sys.path.insert(0, os.environ.get("E171_DIAG_DIR", "/home/ozand/.cache/e171-stage2/work/diag-telemetry"))
import e171ctl as C

HOST_TOOLS = [
    {"name": "e171_state", "description": "Inspect E171 USB path and current mode (stock_amss/dmss/linux_rt)", "inputSchema": {"type": "object", "properties": {}}},
    {"name": "modem_probe", "description": "Read-only PII-redacted AT/DIAG snapshot when E171 is in 12d1:1436", "inputSchema": {"type": "object", "properties": {}}},
    {"name": "e171_boot_linux", "description": "RAM-only DMSS boot of zImage-runtime (zero NAND writes)", "inputSchema": {"type": "object", "properties": {}}},
    {"name": "e171_reboot_modem", "description": "WDT reboot from Linux runtime back to stock 12d1:1436", "inputSchema": {"type": "object", "properties": {}}},
]


def detect_mode() -> dict:
    base = f"/sys/bus/usb/devices/{C.TARGET_USB}"
    if not os.path.exists(f"{base}/idVendor"):
        return {"usb": C.TARGET_USB, "vidpid": None, "mode": "absent"}
    v = open(f"{base}/idVendor").read().strip()
    p = open(f"{base}/idProduct").read().strip()
    mode = {("12d1", "1436"): "stock_amss", ("12d1", "1001"): "dmss", ("0525", "a4a7"): "linux_rt"}.get((v, p), "unknown")
    return {"usb": C.TARGET_USB, "vidpid": f"{v}:{p}", "mode": mode}


def forward_on_device(req: dict) -> dict:
    afd = C.open_acm()
    try:
        C.buf_load(afd, (json.dumps(req, separators=(",", ":")) + "\n").encode("utf-8"))
        return json.loads(C.rt_fetch(afd, "MCP_RUN", 30.0).strip())
    finally:
        os.close(afd)


def rpc_ok(req_id, result):
    return {"jsonrpc": "2.0", "id": req_id, "result": result}


def rpc_tool_text(req_id, text: str, is_error=False):
    return rpc_ok(req_id, {"content": [{"type": "text", "text": text}], "isError": is_error})


def handle_request(req: dict):
    method = req.get("method")
    req_id = req.get("id")
    if method == "notifications/initialized" or req_id is None:
        return None
    params = req.get("params") or {}
    st = detect_mode()

    if method == "initialize":
        return rpc_ok(req_id, {
            "protocolVersion": "2024-11-05",
            "capabilities": {"tools": {}, "resources": {}},
            "serverInfo": {"name": "e171-mcp-host", "version": "0.1.0"},
        })
    if method == "ping":
        return rpc_ok(req_id, {})
    if method == "tools/list":
        tools = list(HOST_TOOLS)
        if st["mode"] == "linux_rt":
            dev = forward_on_device({"jsonrpc": "2.0", "id": req_id, "method": "tools/list"})
            tools.extend(dev.get("result", {}).get("tools", []))
        return rpc_ok(req_id, {"tools": tools})
    if method in ("resources/list", "resources/read"):
        if st["mode"] != "linux_rt":
            return {"jsonrpc": "2.0", "id": req_id, "error": {"code": -32001, "message": f"E171 mode is {st['mode']}; call e171_boot_linux first"}}
        return forward_on_device(req)
    if method == "tools/call":
        name = params.get("name", "")
        if name == "e171_state":
            return rpc_tool_text(req_id, json.dumps(st))
        if name == "modem_probe":
            if st["mode"] != "stock_amss":
                return rpc_tool_text(req_id, f"mode is {st['mode']}, expected stock_amss (12d1:1436)", True)
            import diag_logger as DL
            return rpc_tool_text(req_id, json.dumps(DL.sample_once(), ensure_ascii=False))
        if name == "e171_boot_linux":
            acm = C.boot_ram()
            return rpc_tool_text(req_id, f"booted Linux runtime on {acm}")
        if name == "e171_reboot_modem":
            if st["mode"] != "linux_rt":
                return rpc_tool_text(req_id, f"mode is {st['mode']}, expected linux_rt", True)
            afd = C.open_acm()
            try:
                msg = C.T.send_cmd(afd, "REBOOT", 2.0)
            finally:
                os.close(afd)
            ok = C.wait_stock()
            return rpc_tool_text(req_id, f"{msg}; back_to_12d1_1436={ok}", not ok)
        if st["mode"] != "linux_rt":
            return rpc_tool_text(req_id, f"tool '{name}' requires linux_rt (current: {st['mode']}; call e171_boot_linux)", True)
        return forward_on_device(req)
    return {"jsonrpc": "2.0", "id": req_id, "error": {"code": -32601, "message": f"method not found: {method}"}}


def main():
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        resp = handle_request(json.loads(line))
        if resp is not None:
            sys.stdout.write(json.dumps(resp, ensure_ascii=False) + "\n")
            sys.stdout.flush()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
