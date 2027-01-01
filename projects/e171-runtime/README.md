# `e171-runtime` — Unified Launcher & Expanded Runtimes (`#21`)

Single reusable RAM-boot image **`zImage-runtime` (`2.8 MiB`)** hosting all three
E171 runtimes (**Python**, **Rust**, **Java**) plus **`e171-mcp`** (`--mode line`/`cobs`), **`kissfft-q15`**, and `BusyBox 1.36.1` from
`microSD` (`ext3 ro,noload`), controlled over `/dev/ttyACM*` without rebuilding
`zImage` for every app.

## Files

- [`e171-hsusb-acm-rt.c`](e171-hsusb-acm-rt.c) — ChipIdea `CDC ACM` driver (`0525:a4a7`, `64 KiB` request buffer, `16 KiB` response buffer, `BUF_CLR`/`BUF_APP`/`BUF_PUT64`/`RT_RUN`/`RT_GET`/`INFO`/`LIST`/`RUN`/`SH`/`MMIO`/`PING`/`REBOOT`; `MMIO` is strictly read-only and allowlisted to `CLK_REGIME`, `MDSP_CLK`, `SBI`, `QDSP4000_CTL`, `MDSP_CTL`, max 16 words).
- [`e171-rt-init.c`](e171-rt-init.c) — PID 1 launcher: mounts `/dev`, `/proc` (`alignment=2` `UM_FIXUP`), `/sys`, `/tmp` (`tmpfs`), optional `/mnt` (`microSD`), serves `/dev/e171cmd`.
- [`build_micropython_rt.sh`](build_micropython_rt.sh) — expanded `MicroPython v1.24.1` (`EXTRA_FEATURES` + `DEBUG_PRINTERS`, **`935 KiB` static ARMv5TE**, `SHA-256: 7825d496...c901`).
- [`build_runtime_zimage.sh`](build_runtime_zimage.sh) — packs reusable platform engines only (`/bin/micropython`, `/bin/e171-rust-probe`, `/runtimes/e171-jvm`, `/runtimes/jvm-lib/`, `/runtimes/e171-mcp`, `/bin/e171-router`, `/bin/e171-edgecoder`, `/bin/e171-mini-qmd` universal `-DQMD_NO_BUILTIN_SYN`, `/tinybot.py`, `/init`) into **`zImage-runtime` (`2.91 MiB`)**. Per [`ADR-006`](../../docs/adr/ADR-006-platform-runtime-vs-aparser-bundle.md), domain-specific A-Parser models live on `microSD` (`/mnt/apps/aparser/`) or in a lean separate opt-in build (`./build_runtime_zimage.sh --bundle aparser` → **`zImage-aparser` `5.55 MiB`**).
- [`e171ctl.py`](e171ctl.py) — host CLI (`boot`, `ping`, `info`, `list`, `put`, `py`, `java`, `run`, `sh`, `reboot`).
- [`mpy_bench.py`](mpy_bench.py) — live-uploaded MicroPython test (`re`, `hashlib.sha256`, `binascii`, `struct`, `collections`, `heapq`, `math`, `random`, `json`, `mpz`, `gc`, `CRC16=0xfbdf`).

## Verified Live Layout & Usage (`ozx1nano`, `E171_USB=3-3.3.2`)

```bash
python3 e171ctl.py boot                    # RAM-only upload (~2 min), zero NAND writes
python3 e171ctl.py info                    # SD=1, MemFree ~19.2 MiB, /runtimes, /apps, /tmp
python3 e171ctl.py py mpy_bench.py         # live upload via BUF_PUT64 -> /tmp/ & run!
python3 e171ctl.py run "/bin/e171-rust-probe bench 1000"
python3 e171ctl.py run "/runtimes/e171-jvm /runtimes/jvm-lib/ E171Bench"
python3 e171ctl.py sh "free; uptime"       # BusyBox 1.36.1 from microSD
python3 e171ctl.py reboot                  # clean WDT reset -> 12d1:1436
```

Verified (`task-3601`, `task-3745`, `task-3768`): `SD=1`, `MemFree: 19,184 kB`
(`18,296 kB` `MemAvailable`), `MPY_EXT_OK crc16=0xfbdf sha256_abc_8=ba7816bf re=6119 struct=fbdf0040 heap0=1 sqrt2=1.414 gc_free=1021904`.
