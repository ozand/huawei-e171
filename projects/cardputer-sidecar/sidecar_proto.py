#!/usr/bin/env python3
"""COBS + CRC16-CCITT + JSON sidecar protocol codec (Cardputer ADV <-> E171).

Pure Python stdlib (compatible with CPython and MicroPython).
"""
import json
import struct
import unittest

MAX_CHUNK = 64


def crc16_ccitt(data: bytes, init: int = 0xFFFF) -> int:
    crc = init
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else ((crc << 1) & 0xFFFF)
    return crc


def cobs_encode(data: bytes) -> bytes:
    out = bytearray()
    code_idx = 0
    out.append(0)
    code = 1
    for b in data:
        if b == 0:
            out[code_idx] = code
            code_idx = len(out)
            out.append(0)
            code = 1
        else:
            out.append(b)
            code += 1
            if code == 0xFF:
                out[code_idx] = code
                code_idx = len(out)
                out.append(0)
                code = 1
    out[code_idx] = code
    return bytes(out)


def cobs_decode(data: bytes) -> bytes:
    out = bytearray()
    i = 0
    n = len(data)
    while i < n:
        code = data[i]
        if code == 0:
            raise ValueError("unexpected zero inside COBS frame")
        i += 1
        end = i + code - 1
        if end > n:
            raise ValueError("truncated COBS frame")
        out.extend(data[i:end])
        i = end
        if code != 0xFF and i < n:
            out.append(0)
    return bytes(out)


def encode_msg(obj: dict) -> bytes:
    body = json.dumps(obj, separators=(",", ":")).encode("utf-8")
    crc = struct.pack(">H", crc16_ccitt(body))
    return cobs_encode(body + crc) + b"\x00"


def decode_msg(frame: bytes) -> dict:
    if frame.endswith(b"\x00"):
        frame = frame[:-1]
    raw = cobs_decode(frame)
    if len(raw) < 3:
        raise ValueError("frame too short")
    body, rx_crc = raw[:-2], struct.unpack(">H", raw[-2:])[0]
    calc = crc16_ccitt(body)
    if rx_crc != calc:
        raise ValueError(f"CRC mismatch: rx=0x{rx_crc:04x} calc=0x{calc:04x}")
    return json.loads(body.decode("utf-8"))


def chunk_frame(encoded: bytes, size: int = MAX_CHUNK):
    return [encoded[i:i + size] for i in range(0, len(encoded), size)]


class _SidecarTests(unittest.TestCase):
    def test_roundtrip_and_chunking(self):
        msg = {"id": 4, "op": "fft", "n": 8, "note": "zero\x00safe", "pad": "x" * 120}
        wire = encode_msg(msg)
        self.assertTrue(wire.endswith(b"\x00"))
        self.assertNotIn(0, wire[:-1])
        chunks = chunk_frame(wire, 64)
        self.assertTrue(all(len(c) <= 64 for c in chunks))
        self.assertGreater(len(chunks), 2)
        self.assertEqual(decode_msg(b"".join(chunks)), msg)

    def test_crc_reject(self):
        wire = bytearray(encode_msg({"id": 1, "op": "ping"}))
        wire[3] ^= 0x01
        with self.assertRaises(ValueError):
            decode_msg(bytes(wire))

    def test_cobs_254_boundary(self):
        raw = bytes(range(1, 255)) * 2
        self.assertEqual(cobs_decode(cobs_encode(raw)), raw)


if __name__ == "__main__":
    unittest.main(verbosity=2)
