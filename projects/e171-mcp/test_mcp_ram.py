#!/usr/bin/env python3
"""Live RAM verification for on-device Rust MCP server (`e171-mcp`) on E171."""
import json
import os
import sys

sys.path.insert(0, os.environ.get("E171_RT_DIR", "/home/ozand/.cache/e171-stage2/work/e171-runtime"))
import e171ctl as C


def mcp_call(afd, req: dict) -> dict:
    payload = (json.dumps(req, separators=(",", ":")) + "\n").encode("utf-8")
    C.buf_load(afd, payload)
    raw = C.rt_fetch(afd, "MCP_RUN", 30.0).strip()
    return json.loads(raw)


def main():
    C.boot_ram()
    afd = C.open_acm()
    try:
        checks = [
            ("initialize", {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}}),
            ("tools/list", {"jsonrpc": "2.0", "id": 2, "method": "tools/list"}),
            ("resources/read state", {"jsonrpc": "2.0", "id": 3, "method": "resources/read", "params": {"uri": "e171://state"}}),
            ("proto_crc16", {"jsonrpc": "2.0", "id": 4, "method": "tools/call", "params": {"name": "proto_crc16", "arguments": {"text": '{"id":1,"op":"ping","zero":"\\u0000"}'}}}),
            ("proto_encode", {"jsonrpc": "2.0", "id": 5, "method": "tools/call", "params": {"name": "proto_encode", "arguments": {"text": "abc"}}}),
            ("py_eval", {"jsonrpc": "2.0", "id": 6, "method": "tools/call", "params": {"name": "py_eval", "arguments": {"code": "print(6*7)"}}}),
            ("java_run", {"jsonrpc": "2.0", "id": 7, "method": "tools/call", "params": {"name": "java_run", "arguments": {"class": "HelloE171"}}}),
            ("unknown_tool", {"jsonrpc": "2.0", "id": 8, "method": "tools/call", "params": {"name": "nope", "arguments": {}}}),
        ]
        for label, req in checks:
            resp = mcp_call(afd, req)
            print(f"=== {label} ===\n{json.dumps(resp, ensure_ascii=False)}", flush=True)
            if label == "proto_crc16":
                assert "0xfbdf" in json.dumps(resp), f"CRC mismatch: {resp}"
            if label == "py_eval":
                assert "42" in json.dumps(resp), f"py_eval mismatch: {resp}"
            if label == "java_run":
                assert "JAVA_HELLO_E171_OK" in json.dumps(resp), f"java_run mismatch: {resp}"
            if label == "unknown_tool":
                assert resp["result"]["isError"] is True, f"expected isError: {resp}"
        print(f"=== REBOOT ===\n{C.T.send_cmd(afd, 'REBOOT', 2.0)}", flush=True)
    finally:
        os.close(afd)
    ok = C.wait_stock()
    print("[reboot] returned cleanly to 12d1:1436" if ok else "[reboot] timeout!")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
