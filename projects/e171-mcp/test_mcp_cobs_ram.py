#!/usr/bin/env python3
"""Live RAM test for `e171-mcp --mode cobs` (multi-chunk >64 B + dsp_fft + bad-CRC)."""
import base64
import json
import os
import sys

sys.path.insert(0, os.environ.get("E171_RT_DIR", "/home/ozand/.cache/e171-stage2/work/e171-runtime"))
sys.path.insert(0, os.environ.get("E171_PROTO_DIR", "/home/ozand/.cache/e171-stage2/work/cardputer-sidecar"))
import e171ctl as C
import sidecar_proto as sp


def rt_fetch_bytes(afd, trigger_cmd: str, timeout=30.0) -> bytes:
    reply = C.send_raw(afd, trigger_cmd, timeout, 0.18).decode("utf-8", "replace").strip()
    if not reply.startswith("RT_LEN "):
        raise RuntimeError(f"unexpected reply: {reply!r}")
    total = int(reply.split()[1])
    out = bytearray()
    off = 0
    while off < total:
        chunk = C.send_raw(afd, f"RT_GET {off}", 5.0, 0.08)
        if not chunk:
            break
        out.extend(chunk)
        off += len(chunk)
    return bytes(out)


def mcp_cobs_call(afd, wire: bytes) -> dict:
    C.buf_load(afd, base64.b64encode(wire))
    resp_wire = rt_fetch_bytes(afd, "MCPC_RUN", 30.0)
    assert resp_wire.endswith(b"\x00"), f"missing 0x00 delimiter: {resp_wire!r}"
    return sp.decode_msg(resp_wire)


def main():
    C.boot_ram()
    afd = C.open_acm()
    try:
        # 1. >64 B multi-chunk COBS request (proto_crc16)
        req1 = {"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                "params": {"name": "proto_crc16", "arguments": {"text": '{"id":1,"op":"ping","zero":"\\u0000"}'}}}
        wire1 = sp.encode_msg(req1)
        assert len(wire1) > 64, f"expected >64 B frame, got {len(wire1)}"
        r1 = mcp_cobs_call(afd, wire1)
        print(f"=== COBS >64B proto_crc16 (wire_len={len(wire1)}) ===\n{json.dumps(r1)}", flush=True)
        assert "0xfbdf" in json.dumps(r1), r1

        # 2. dsp_fft via COBS MCP
        req2 = {"jsonrpc": "2.0", "id": 2, "method": "tools/call", "params": {"name": "dsp_fft", "arguments": {}}}
        r2 = mcp_cobs_call(afd, sp.encode_msg(req2))
        print(f"=== COBS dsp_fft ===\n{json.dumps(r2)}", flush=True)
        assert "PEAK_BIN=17" in json.dumps(r2) and "MATCH=1" in json.dumps(r2), r2

        # 3. Corrupted CRC must return JSON-RPC parse error (-32700)
        bad = bytearray(sp.encode_msg({"jsonrpc": "2.0", "id": 3, "method": "ping"}))
        bad[3] ^= 0x01
        r3 = mcp_cobs_call(afd, bytes(bad))
        print(f"=== COBS bad CRC reject ===\n{json.dumps(r3)}", flush=True)
        assert r3.get("error", {}).get("code") == -32700, r3

        print(f"=== REBOOT ===\n{C.T.send_cmd(afd, 'REBOOT', 2.0)}", flush=True)
    finally:
        os.close(afd)
    ok = C.wait_stock()
    print("[reboot] returned cleanly to 12d1:1436" if ok else "[reboot] timeout!")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
