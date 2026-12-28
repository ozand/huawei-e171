---
name: embedded-linux-bringup
description: >
  Run disciplined, staged, RAM-only bring-up of custom code and Linux kernels on
  legacy or undocumented embedded hardware (USB modems, ARM9/ARMv5/ARMv7 SoCs,
  serial/DMSS/bootloader targets). Use when booting a custom kernel or bare-metal
  marker, debugging stalled interrupts or decompression, probing unknown MMIO
  peripherals (VIC, timers, SDCC/PL180), or recovering flaky USB/serial targets.
---

# embedded-linux-bringup

Bring up custom software on undocumented hardware in minimal, reversible,
evidence-backed layers. Do not conflate host-side communication, mode switches,
or static board descriptions with code execution on the target.

## 1. Isolate the target and define reversible recovery

- Identify the exact hardware target by stable bus path (e.g., sysfs USB path
  like `3-3.3.2`) **and** runtime identity (e.g., `AT^HWVER`, board ID), never
  by `/dev/ttyUSB*` index or VID:PID alone.
- Explicitly list forbidden neighbors (host disks, other modems, working SD
  cards, NAND, cellular/SIM).
- Confirm a reversible return path (soft return to bootloader/monitor, watchdog
  reset, or documented reset command) before running custom code.
- Never assume an external reference firmware image equals the live device.

## 2. Climb one verifiable layer at a time

1. **Read-only transport & memory map** — confirm bootloader commands, RAM
   window, and preserved regions (e.g., PMEM, USB packet buffers).
2. **Stage 1: bare-metal marker in RAM** — execute minimal code that emits a
   unique hardware-derived marker (magic + live timer delta + XOR check) back
   over an observed channel. Skip NAND writes.
3. **Stage 2: trampoline + tiny kernel + freestanding `/init`** — verify each
   handoff in order: CP15/cache/MMU disable -> stub jump -> decompressor ->
   `head.S` -> `start_kernel()` -> `dmesg` -> PID 1 -> continuous timer ticks
   -> real sleep syscall -> clean return with preserved regions intact.
4. **Stage 3: peripheral probe before driver** — clock the IP block, read ID
   registers (e.g., PrimeCell `PID`/`CID`) read-only first, then test with a
   **dedicated** test medium mounted `ro`.
5. **Stage 4: single minimal service** — verify one local health-check without
   unnecessary stacks. Do not mark Stage 4 complete until its prerequisites pass.

## 3. Kernel & bare-metal gotchas to check first

- **Never rely on `defconfig` fallback** — build minimal targets from
  `allnoconfig` + explicit `scripts/config`, then assert ELF architecture
  attributes (`readelf -A`, e.g. `Tag_CPU_arch: v5TE`) and `zImage` size.
- **Avoid bloat and fragile subsystems early** — test `KERNEL_LZO` over `GZIP`
  and `SLOB` over `SLUB` if decompression or `kmem_cache_init()` stalls on old
  ARM9/ARMv5 RAM targets.
- **Reserve RAM with `reserved-memory { no-map; }`** — on Linux ARM,
  `/memreserve/` without `no-map` can cause `ioremap_wc()` to return `NULL`.
- **Keep kernel trees clean** — isolate custom drivers and return trampolines
  in dedicated source files copied by a reproducible build script rather than
  editing core `arch/arm/kernel/head.S`.
- **Mind 32-bit `time64` syscalls** — on Linux 5.1+/6.x ARM32 `allnoconfig`
  without `CONFIG_COMPAT_32BIT_TIME`, legacy `SYS_NANOSLEEP` (`162`) is a no-op;
  use `SYS_CLOCK_NANOSLEEP_TIME64` (`407`) and always check syscall return values.
- **Watchdog discipline** — pet the hardware watchdog during uploads, logging,
  decompression, and wait loops until continuous timer IRQs are proven. On the
  first early reset after jumping to `zImage`, measure the hardware timer delta
  `t1 - t0` from stub entry to the last reached checkpoint *before* bisecting
  memory ranges or subsystems (e.g., an undocumented `~390 ms` bootloader WDT
  reset during `LZO` decompression).
- **Minimal initramfs & RO filesystem traps** — explicitly mount `devtmpfs` on
  `/dev` in PID 1 (after opening any early static log device node), mount
  journaled `ext3` with `ro,noload` for strict read-only inspection, and send
  `SOCK_STREAM` replies in one `write()` with a client read-loop to EOF/newline.
- **Safe coprocessor probing (CP14/CP15)** — never execute uncertain `mrc`
  instructions in kernel mode (can hang the kernel); probe from a forked
  userspace child (`pipe()` + `wait4`) so `SIGILL` is isolated cleanly.
- **ChipIdea `tdi_4x` USB gadget bring-up** — preserve `PTS` (`0xc0000000`) in
  `PORTSC1` after `USBCMD` reset; clear `ENDPTSETUPSTAT` before priming EP0;
  prime EP0 OUT ZLP for IN status stages; poll with `udelay(100)` rather than
  `msleep(1)` at `HZ=100`; track `td_last_slot[idx]` when alternating dTDs; put
  DMA QHs/dTDs/buffers in an `ioremap`'d reserved window on VIVT-cache ARM926;
  prefer `CDC ACM` (`0525:a4a7`) when host `/dev/bus/usb/*` is root-only and
  the operator is in `dialout`.

## 4. Debugging stalled interrupts and unknown MMIO

- Dump the **entire** interrupt controller register block once before guessing
  single-bit pokes.
- Beware **read-to-ack / in-service latching** (e.g., MSM6290 `HAL_PIC_V1`
  `0x8000049c`): compare boot #1 after clean reset vs boot #2 in the same
  session; if boot #1 fires once and boot #2 fires zero times, suspect an
  un-EOI'd active-vector register read.
- Verify `CPSR.I`, `SCTLR.V`, vector table instruction (`0xffff0018`), and
  `handle_arch_irq` in one snapshot.

## 5. USB/serial transport robustness

- Wait for **both** sysfs VID:PID and the bound child tty node (`ifN/ttyUSB*`),
  with retry loops for transient `EBUSY` (e.g., ModemManager), `EAGAIN` on
  `O_NONBLOCK`, and empty monitor/DMSS memory reads.
- Keep shared helpers (`wait_for_tty`, `open_wait`, `ensure_dmss`, `read_u32`,
  retrying `mread`) in one runner module with optional CLI flags; avoid
  duplicating one-shot inline `python3 -c` snippets over SSH.
- Avoid `podman -v /tmp:...:Z` on SELinux hosts (use a `$HOME/.cache/...` work
  dir instead), and write local `.py` files instead of PowerShell `python -c`
  f-strings with escaped quotes.
- Build `ext3` rootfs images without `sudo` or loop mounts using
  `mke2fs -t ext3 -d <tree> -F <img>` inside the build container; always pass
  the target USB sysfs path explicitly (never trust a stale script default).
- Measure USB stability with explicit `T0`/`T1`, separating intentional mode
  switches from unexpected disconnects, `error -110`, `DID_TIME_OUT`, and
  `I/O error`. Record whether removable media was inserted.

## 6. Clean repo & evidence hygiene

- Never commit raw firmware, dumps, secrets, private logs, or built binaries
  (`zImage`, `.dtb`, `.bin`, `.o`).
- Label every claim accurately (`verified`, `measured`, `reported`, `hypothesis`)
  and do not close hardware stages when a physical prerequisite is missing.
