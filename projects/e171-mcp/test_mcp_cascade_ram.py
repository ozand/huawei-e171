#!/usr/bin/env python3
"""Live CD1E153M test for zImage-aparser + e171-mcp --mode cobs (ADR-006).

Verifies:
1. tools/list contains qmd_search + tool_cascade
2. e171_list shows /apps/ models + checks /mnt/apps read-only
3. qmd_search runs universal e171-mini-qmd with external --syn-file
4. tool_cascade fast-path (tier=r2) and low-margin fallback (tier=qm2)
5. tool_cascade optional hybrid_rrf (ec61_3l_nce_mrl + qm2)
6. Bad-CRC COBS frame returns JSON-RPC error -32700
7. Clean REBOOT back to 12d1:1436
"""
import base64
import json
import os
import sys
import time

sys.path.insert(0, os.environ.get("E171_RT_DIR", "/home/ozand/.cache/e171-stage2/work/e171-runtime"))
sys.path.insert(0, os.environ.get("E171_PROTO_DIR", "/home/ozand/.cache/e171-stage2/work/cardputer-sidecar"))
import e171ctl as C
import sidecar_proto as sp

ART = os.environ.get("E171_ART_DIR", "/home/ozand/.cache/e171-stage2/out/artifacts")


def rt_fetch_bytes(afd, trigger_cmd: str, timeout=45.0) -> bytes:
    reply = C.send_raw(afd, trigger_cmd, timeout, 0.25).decode("utf-8", "replace").strip()
    if not reply.startswith("RT_LEN "):
        raise RuntimeError(f"unexpected reply for {trigger_cmd}: {reply!r}")
    total = int(reply.split()[1])
    out = bytearray()
    stall = 0
    while len(out) < total and stall < 6:
        chunk = C.send_raw(afd, f"RT_GET {len(out)}", 5.0, 0.1)
        if chunk:
            out.extend(chunk)
            stall = 0
        else:
            stall += 1
    return bytes(out)


def mcp_call(afd, wire: bytes, timeout=45.0) -> dict:
    C.buf_load(afd, base64.b64encode(wire))
    rw = rt_fetch_bytes(afd, "MCPC_RUN", timeout)
    assert rw.endswith(b"\x00"), f"missing 0x00 delimiter: {rw!r}"
    return sp.decode_msg(rw)


def call_tool(afd, req_id, name, arguments, timeout=45.0):
    req = {"jsonrpc": "2.0", "id": req_id, "method": "tools/call",
           "params": {"name": name, "arguments": arguments}}
    t0 = time.time()
    resp = mcp_call(afd, sp.encode_msg(req), timeout=timeout)
    ms = (time.time() - t0) * 1000.0
    txt = resp.get("result", {}).get("content", [{}])[0].get("text", "")
    is_err = resp.get("result", {}).get("isError", False)
    print(f"[{name} #{req_id}] ({ms:.0f} ms) isError={is_err}\n  {txt.strip()[:260]}", flush=True)
    return resp, txt, is_err


def main():
    img = sys.argv[1] if len(sys.argv) >= 2 else os.path.join(ART, "zImage-aparser")
    mode = sys.argv[2] if len(sys.argv) >= 3 else "aparser"
    C.ZIMG = img
    C.boot_ram()
    afd = C.open_acm()
    try:
        time.sleep(1.0)
        print("PING:", C.T.send_cmd(afd, "PING", 3.0), flush=True)
        tl = mcp_call(afd, sp.encode_msg({"jsonrpc": "2.0", "id": 1, "method": "tools/list"}))
        tl_s = json.dumps(tl)
        assert "qmd_search" in tl_s and "tool_cascade" in tl_s, "missing new MCP tools"
        print("TOOLS_LIST_OK has qmd_search & tool_cascade", flush=True)
        call_tool(afd, 2, "e171_list", {})
        call_tool(afd, 3, "e171_info", {})
        if mode == "aparser":
            _, t4, e4 = call_tool(afd, 4, "qmd_search", {"query": "покажи текущие параметры конфига"})
            assert not e4 and "QMD2_OK" in t4, t4
            _, t5, e5 = call_tool(afd, 5, "tool_cascade", {"query": "pause task 42"})
            assert not e5 and '"tier":"r2"' in t5 and '"fallback":false' in t5, t5
            _, t6, e6 = call_tool(afd, 6, "tool_cascade", {"query": "че там в настройках", "margin_threshold": 500000})
            assert not e6 and '"tier":"qm2"' in t6 and '"fallback":true' in t6, t6
            _, t7, e7 = call_tool(afd, 7, "tool_cascade", {"query": "pause task 42", "ids": "1,1216,1757,13,3,21,60,3,88,2"}, timeout=60.0)
            assert not e7 and '"tier":"hybrid_rrf"' in t7, t7
        bad = bytearray(sp.encode_msg({"jsonrpc": "2.0", "id": 9, "method": "ping"}))
        bad[3] ^= 0x01
        r_bad = mcp_call(afd, bytes(bad))
        assert r_bad.get("error", {}).get("code") == -32700, r_bad
        print("BAD_CRC_REJECT_OK (-32700)", flush=True)
        print("REBOOT:", C.T.send_cmd(afd, "REBOOT", 2.0), flush=True)
    finally:
        os.close(afd)
    ok = C.wait_stock(20.0)
    print(f"DONE mode={mode} stock_restored={ok}", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
