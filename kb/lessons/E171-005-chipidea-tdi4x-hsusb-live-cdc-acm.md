---
id: E171-005
title: "ChipIdea tdi_4x HSUSB0 live CDC-ACM enumeration and DMA gotchas on MSM6290"
category: runtime
tags: [msm6290, chipidea, tdi_4x, hsusb, usb-gadget, cdc-acm, arm926, vivt, dma]
severity: high
status: active
created: 2026-12-28
updated: 2026-12-28
environment:
  os: Linux 6.1.119 (ARM926EJ-S, HZ=100)
  host: Fedora 45 (xhci_hcd, cdc_acm)
error_signatures:
  - "usb 3-3.3.2: device descriptor read/all, error -110"
  - "stale buffer tail on alternating dTD slots"
---

# ChipIdea tdi_4x HSUSB0 live CDC-ACM enumeration and DMA gotchas on MSM6290

## Symptom
**verified:** On Huawei E171 (`CD1E153M`, active `HSUSB0 @ 0x80002000`, `ID=0x0042fa05`), a minimal ChipIdea `tdi_4x` CDC-ACM driver (`0525:a4a7`) disconnected `12d1:1001` and re-attached as Full-Speed, but the host failed enumeration with `device descriptor read/all, error -110`. In a second run after enumeration succeeded, alternating `EP1 OUT` commands read stale `rem` lengths from the wrong dTD slot.

## Root Cause
**verified:**
1. Resetting `USBCMD |= 2` does not guarantee `PORTSC1` preserves `PTS=ULPI` (`bits 31:30 = 0x80000000`).
2. Polling with `msleep(1)` at `HZ=100` sleeps `10-20 ms` per iteration, missing tight USB setup timing.
3. ChipIdea requires clearing `ENDPTSETUPSTAT` bit 0 and waiting for it to clear before priming `EP0`, plus priming `EP0 OUT` (`len=0`) for the status stage after `IN` data transfers.
4. Reading `td_ptr(QH_IDX(1, 0))->token` (slot 0) instead of `td_last_slot[idx]` when alternating two dTD slots returns the previous transfer's residual byte count (`rem`).

## Resolution
- **verified:** Save `orig_portsc = readl(u_reg + CI_PORTSC1)` before reset and restore `(orig_portsc & 0xc0000000U) | (1U << 24)` (`PTS=ULPI` + `PFSC=1` Full-Speed).
- Explicitly set `ENDPTCTRL0 = 0x00800080`, clear and wait on `ENDPTSETUPSTAT`, and prime `EP0 OUT` ZLP after `IN` data stages.
- Poll with `udelay(100)` + periodic `cond_resched()` instead of `msleep(1)`.
- Track `td_last_slot[idx]` per endpoint and clear `OFF_BUF_EP1_OUT` after reading.
- Place QHs, dTDs, and packet buffers in an `ioremap`'d unused reserved RAM window (`0x01f20000`) to avoid ARM926 VIVT D-cache coherency bugs.
- Expose `CDC ACM` (`0525:a4a7`) so non-root operators in `dialout` can talk over `/dev/ttyACM*` without `sudo`.

## Prevention
- Verify `HSUSB` register offsets against live dumps first (`0x1ac=EPSETUPSTAT`, `0x1b0=EPPRIME`, `0x1b4=EPFLUSH`, `0x1b8=EPSTAT`, `0x1bc=EPCOMPLETE`, `0x1c0=EPCTRL0`).
- Record live results in `docs/RESEARCH.md` (commit `464a586`, `scripts/stage5/e171-hsusb-acm.c`).
