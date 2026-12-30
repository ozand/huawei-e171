#!/usr/bin/env python3
"""Verify cascade_bridge.py HTTP POST /API/v2 against a loopback mock server."""

import json
import os
import sys
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cascade_bridge as CB
import slot_extract as SE

RECEIVED = []


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        ln = int(self.headers.get("Content-Length", "0"))
        body = json.loads(self.rfile.read(ln).decode("utf-8"))
        RECEIVED.append((self.path, body))
        resp = json.dumps({"success": 1, "data": {"echo": body}}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(resp)))
        self.end_headers()
        self.wfile.write(resp)

    def log_message(self, *_):
        pass


def main():
    # 1. Verify slot extraction on UNSEEN IDs, parsers, queries, booleans
    assert SE.merge_slots("tasks.get", "покажи задачу 9876") == {"action": "tasks.get", "data": {"taskId": 9876}}
    assert SE.merge_slots("tasks.control", "приостанови задачу 555") == {"action": "tasks.control", "data": {"taskId": 555, "command": "pause"}}
    assert SE.merge_slots("tasks.create", "create task Custom::Demo hello world") == {
        "action": "tasks.create", "data": {"parser": "Custom::Demo", "query": "hello world"}
    }
    assert SE.merge_slots("scheduler.setActive", "выключи расписание 77") == {
        "action": "scheduler.setActive", "data": {"scheduleId": 77, "active": False}
    }
    assert SE.merge_slots("files.readResult", "открой файл out_99.csv") == {
        "action": "files.readResult", "data": {"file": "out_99.csv"}
    }

    # 2. Real loopback HTTP POST /API/v2 test
    srv = HTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()
    try:
        out = CB.call_aparser(
            SE.merge_slots("tasks.create", "create task Custom::Demo docker"),
            f"http://127.0.0.1:{port}", "",
        )
        assert out["success"] == 1
        assert RECEIVED[0][0] == "/API/v2"
        assert RECEIVED[0][1] == {"action": "tasks.create", "data": {"parser": "Custom::Demo", "query": "docker"}}
    finally:
        srv.shutdown()
    print("SLOT_AND_HTTP_OK")


if __name__ == "__main__":
    main()
