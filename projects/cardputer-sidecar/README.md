# `cardputer-sidecar` — Cardputer ADV ↔ Huawei E171 Bridge

Sidecar protocol specification and reference codec connecting Cardputer ADV
(`ESP32`, ~18 KB free heap) to Huawei E171 (`Linux 6.1.119`, ~21 MiB free RAM,
`microSD`, `ARMv5TE` DSP, `MicroPython`).

- Spec: [`PROTOCOL.md`](PROTOCOL.md)
- Codec + self-tests: [`sidecar_proto.py`](sidecar_proto.py)
- Issue: [#18](https://github.com/ozand/huawei-e171/issues/18)

## Verify

```bash
python3 projects/cardputer-sidecar/sidecar_proto.py
```

## Integration Path

1. Prototype over host bridge (`ozx1nano` forwarding Cardputer USB/UART ↔ E171 `/dev/ttyACM*`).
2. Reuse `e171-hsusb-acm-s7.c` chunked framing (already verified live with `tinybot` in `#15`).
3. Optional later step: direct hardware UART / USB Host connection on Cardputer ADV.
