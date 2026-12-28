---
id: E171-007
title: "MSM6290 QCSBL has no OEMSBL fallback on bad AMSS; clk ID 21 mask and integrated ULPI PHY"
category: hardware
tags: [msm6290, qcsbl, oemsbl, amss, nand, hsusb, ulpi, clk, recovery]
severity: high
status: active
created: 2026-12-28
updated: 2026-12-28
environment:
  os: Qualcomm MSM6290 QCSBL / OEMSBL / Linux 6.1.119
error_signatures:
  - "0:AMSS corrupted or empty dead-hangs at QCSBL 0x198..0x1a4"
  - "ULPI[0x00..0x03] returned 24 00 00 00 on first read"
---

# MSM6290 QCSBL has no OEMSBL fallback on bad AMSS; clk ID 21 mask and integrated ULPI PHY

## Symptom
**verified:**
1. Static analysis of the live device's `02_QCSBL.bin` (`45,522 / 45,522` exact byte match to reference `E173Update` `type_00040000.bin`) showed zero USB (`0x80002000`), zero GPIO/button, and zero `DLOAD` code.
2. Live `ULPI` read via `HSUSB0 + 0x170` (`ULPIVIEWPORT`) during an active `DMSS` session disrupted USB (`Errno 5`); reading it from Linux before `RS=1` returned `24 00 00 00` for regs `0x00..0x03`.
3. Disassembly of `OEMSBL 0x364e0` revealed `clk ID 21` disable clears bits `[31:17]` (`& 0x0001ffff`) rather than setting `0x00010000`.

## Resolution / Facts
- **verified (QCSBL boot & error path):** Live `0x8000551c = 0x00000000` (`boot_feature_cfg` ID 4 bit 10 = `0`, verified against ticking `0x80005408 = 0x00009881` and `0x80005514 = 1`), so `qcsbl_auth.c` skips signature checking. ELF validation requires `EI_CLASS=1`, `EI_VERSION=1`, `e_shoff=0`, a `PT_LOAD` matching `e_entry`, and a `PH[hash]` (`0x02200004`, 20 B SHA-1 per segment) if `[fp, #20]` is set. Every load/parse/hash error calls `err_handler` (`0x7508`) → writes crash string to `0x7800001c` → spins forever at `0x164..0x1a4` petting WDT (`0x8000540c = 1`).
- **verified (Cold HSUSB0/ULPI init):** Applying `OEMSBL 0x21f80..0x2211c` with `clk ID 19` (`bit 15 = 0x8000`) and `clk ID 21` (`& 0x0001ffff` disable, `| 0x00020000` enable) brought `HSUSB0` cleanly back from forced reset (`COLD=1` in `scripts/stage6/e171-hsusb-acm-s6.c`).
- **verified (ULPI viewport latch):** Issuing one dummy `ULPI` read after `USBCMD = 2` clears the stale viewport byte (`0x24` from reg `0x15`); the integrated MSM6290 PHY returns `00 00 00 00` for `0x00..0x03` and `R31=0x02`.
- **verified (Architecture decision):** Stock `0:AMSS` holds `14.64 MiB` of `QDSP4000`, `RTR6285`, and `WCDMA/GSM` firmware; `MSM6290` is single-core. Issue `#14` closed under Variant A (keep stock `0:AMSS` for `AT`/`DIAG`, use RAM-boot for Linux).

## Prevention
- Never erase or overwrite `0:AMSS` without an owner-verified physical Test Point recovery plan on the exact PCB revision.
- Never write `ULPIVIEWPORT` (`0x80002170`) while `OEMSBL` `DMSS` owns USB.
