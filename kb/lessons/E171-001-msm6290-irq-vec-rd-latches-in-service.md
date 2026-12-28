---
id: E171-001
workspace_kb_ref: KB-1126
title: "MSM6290 HAL_PIC_V1: reading IRQ_VEC_RD (0x8000049c) latches vector 0x1b and blocks subsequent IRQs"
category: runtime
tags: [msm6290, arm926, vic, irq, hal_pic_v1, linux, timer, huawei-e171]
severity: high
status: active
created: 2026-12-27
updated: 2026-12-27
environment:
  os: Linux 6.1.119 (ARMv5TEJ / MSM6290)
  shell: any
  tools: [arm-linux-gnueabi-gcc, DMSS]
error_signatures:
  - "timer IRQ fires once (irqs=1) then stalls permanently"
  - "e171: hdl=0 ack=0 msk=0 unm=1 raw=0x200c mask=0x4 act=0x1b"
  - "vic a0=0000001b a4=00000001 a8=00000001"
---

# MSM6290 HAL_PIC_V1: reading IRQ_VEC_RD (0x8000049c) latches vector 0x1b and blocks subsequent IRQs

## Symptom
**verified:** On Huawei E171 (`CD1E153M` / Qualcomm `MSM6290`), a Linux 6.1 custom IRQ/timer driver receives timer IRQ `0x22` (bank 1 `BIT(2)`, descriptor `0x1b`) exactly once (`irqs=1`) after reset, then receives no further timer interrupts. On subsequent RAM boots within the same DMSS session (without a hardware reset), `hdl=0` even though `CPSR.I=0`, `SCTLR.V=1`, `mask=0x4`, `raw=0x200c`, and `act=0x1b`.

## Root Cause
**verified:** Reading `0x8000049c` (`MSM_IRQ_ACTIVE` / `IRQ_VEC_RD`) inside the IRQ handler latches descriptor `0x1b` as in-service in the MSM6290 `HAL_PIC_V1` priority stack. Without a matching EOI sequence, the VIC blocks further delivery of IRQ `0x22` across both the current boot and later soft re-entries into OEMSBL.

## Why Not Obvious
The CPU IRQ flag (`CPSR=0x20000013`), vector table (`*(0xffff0018)=0xea000400`), `handle_arch_irq`, timer match programming (`pret=0`), and bank 1 mask/raw registers all look healthy. Writing `0` to `0x9c`, `0xa0`, `0xa4`, `0xa8`, `0xac`, or `0x8c` does not clear the already-latched state.

## Detection
- Log `hdl`, `ack`, `msk`, `unm`, `cpsr`, `raw`, `mask`, and `match - cnt` on driver exit.
- Perform a clean device reset (`DMSS RESET 0x0a`) and compare boot #1 (`hdl=1`, then stalled) against boot #2 (`hdl=0`).

## Resolution
- Remove reads of `0x8000049c` (`MSM_IRQ_ACTIVE`) from `e171_handle_irq()` and dispatch solely from `(raw & mask) & MSM_TIMER_BIT`.
- Reset the device once (`0x0a`) if `0x1b` is already latched from an earlier run.
- **verified:** After removing the `0x9c` read (`huawei-e171` commit `16f3da3`), `/proc/interrupts` advanced continuously (`IRQ_T0: 22` -> `IRQ_T1: 73` over 500 ms, `Err: 0`) across 3 consecutive boots in the same DMSS session.

## Prevention
- Do not read active-vector VIC registers with potential read-to-ack/in-service side effects unless the exact EOI register is verified on hardware.
- When debugging stalled embedded IRQs, dump the entire VIC register block once and test both post-reset boot #1 and repeated boot #2.

## Examples
### Bad
```c
u32 vec = readl_relaxed(irq_base + 0x9c);
if (vec == 0x1b || ((raw & mask) & BIT(2)))
    generic_handle_domain_irq(domain, 0x22);
```

### Good
```c
if ((raw & mask) & BIT(2))
    generic_handle_domain_irq(domain, 0x22);
```

## Related
- `huawei-e171` `docs/RESEARCH.md` (Stage 2)
- `KB-1127`
