# `cardputer-sidecar` — COBS/JSON Protocol for Cardputer ADV ↔ E171

Lightweight framing protocol connecting **Cardputer ADV (`ESP32`, ~18 KB free
heap, no PSRAM)** to **Huawei E171 (`Linux 6.1.119`, ~21 MiB free RAM,
`microSD`, `ARMv5TE` DSP, `MicroPython`)** over USB `CDC ACM` (`0525:a4a7` →
`/dev/ttyACM*`).

## Wire Format (Chunk-Safe for `64 B` `EP1 OUT`)

```text
COBS( UTF-8 JSON payload + CRC16-CCITT(2 B, BE) ) + 0x00
```

- **Max raw frame:** `2048 B` (fits inside E171 `EP1 IN` / RAM buffers).
- **Host TX chunking:** split encoded bytes into `<= 64 B` writes so the
  ChipIdea `EP1 OUT` buffer in [`e171-hsusb-acm-s6.c`](../../scripts/stage6/e171-hsusb-acm-s6.c)
  never overflows; delimiter `0x00` marks end-of-frame.
- **No dynamic dependencies:** pure stdlib Python on host/MicroPython and
  trivial ~40-line C implementation on ESP32.

## Message Schema

| `op` | Direction | Fields | Purpose |
|---|---|---|---|
| `ping` | Host → E171 | `{"id":1,"op":"ping"}` | Liveness + uptime |
| `stats` | Host → E171 | `{"id":2,"op":"stats"}` | RAM, `microSD`, load |
| `log` | Cardputer → E171 | `{"id":3,"op":"log","tag":"cc1101","data":"..."}` | Black-box append to `/tmp` or `microSD` |
| `fft` | Cardputer → E171 | `{"id":4,"op":"fft","n":256,"q15":[...]}` | Offload Q15 FFT to `ARMv5TE` `kissfft` |
| `mpy` | Host → E171 | `{"id":5,"op":"mpy","code":"..."}` | Run `tinybot` / `MicroPython` snippet |
| `reboot` | Host → E171 | `{"id":6,"op":"reboot"}` | Clean WDT reset to stock `12d1:1436` |

Reply format: `{"id":N,"ok":true,"result":...}` or `{"id":N,"ok":false,"error":"..."}`.
