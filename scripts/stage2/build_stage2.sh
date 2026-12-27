#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
OUT=$ROOT/out
INITRAMFS_LIST=$OUT/initramfs.list
mkdir -p "$OUT/kbuild" "$OUT/artifacts"

# 1. Compile freestanding ARM EABI PID 1
arm-linux-gnueabi-gcc -O2 -static -nostdlib -ffreestanding \
    -march=armv5te -mcpu=arm926ej-s \
    -o "$OUT/e171-init" "$ROOT/work/e171-init.c"
ls -lh "$OUT/e171-init"

# 2. Build initramfs spec (minimal: /init, /proc, /sys, /dev/console, /dev/e171log)
cat > "$INITRAMFS_LIST" <<EOF
dir /dev 0755 0 0
dir /proc 0755 0 0
dir /sys 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
nod /dev/e171log 0600 0 0 c 240 0
file /init $OUT/e171-init 0755 0 0
EOF

# 3. Build Stage 2 boot stub
arm-linux-gnueabi-as -march=armv5te -o "$OUT/boot_stub.o" "$ROOT/work/e171_boot_stub.S"
arm-linux-gnueabi-objcopy -O binary "$OUT/boot_stub.o" "$OUT/artifacts/boot_stub.bin"

# 4. Compile DTB
dtc -I dts -O dtb -o "$OUT/artifacts/e171-cd1e153m-probe.dtb" "$ROOT/work/e171-cd1e153m-probe.dts"

# 5. Stage our MSM6290 IRQ/timer/ramlog driver and return helper inside Linux 6.1.119
install -m 0644 "$ROOT/work/e171-ramlog-msm.c" "$KSRC/drivers/clocksource/e171-ramlog-msm.c"
install -m 0644 "$ROOT/work/e171-ret-msm.S" "$KSRC/drivers/clocksource/e171-ret-msm.S"
if ! grep -q 'e171-ramlog-msm.o' "$KSRC/drivers/clocksource/Makefile"; then
    printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o\n' >> "$KSRC/drivers/clocksource/Makefile"
elif ! grep -q 'e171-ret-msm.o' "$KSRC/drivers/clocksource/Makefile"; then
    sed -i 's/e171-ramlog-msm.o/e171-ramlog-msm.o e171-ret-msm.o/' "$KSRC/drivers/clocksource/Makefile"
fi

# 6. Configure (allnoconfig + deterministic Stage 2 minimal ARM926 set) and build zImage
make -C "$KSRC" O="$OUT/kbuild" allnoconfig
"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-stage2 \
    -d LOCALVERSION_AUTO \
    -e MMU -e ARM_PATCH_PHYS_VIRT -e AUTO_ZRELADDR \
    -e ARCH_MULTIPLATFORM -e ARCH_MULTI_V4_V5 -e ARCH_MULTI_V5 \
    -d ARCH_MULTI_V6 -d ARCH_MULTI_V7 -d ARCH_MULTI_V6_V7 -d ARCH_MULTI_V4 -d ARCH_MULTI_V4T \
    -e CPU_ARM926T -d VFP -e AEABI -d OABI_COMPAT -d SMP -d HIGHMEM \
    -e USE_OF -e OF -e OF_FLATTREE -e OF_EARLY_FLATTREE -e OF_ADDRESS -e OF_IRQ -e OF_RESERVED_MEM -e TIMER_OF \
    -d ARM_APPENDED_DTB -d ARM_ATAG_DTB_COMPAT \
    -e EMBEDDED -e EXPERT -e CC_OPTIMIZE_FOR_SIZE -e BLOCK \
    -d SWAP -d MODULES -d NET -d PCI -d MTD -d MMC -d USB_SUPPORT \
    -e BLK_DEV_INITRD -e RD_XZ -e INITRAMFS_COMPRESSION_XZ \
    --set-str INITRAMFS_SOURCE "$INITRAMFS_LIST" \
    -e BINFMT_ELF -e PROC_FS -e SYSFS -e TMPFS -e DEVTMPFS -e DEVTMPFS_MOUNT \
    -e HZ_100 -e HZ_PERIODIC -e PREEMPT_NONE -e PRINTK -e DEBUG_INFO_NONE \
    -e KERNEL_LZO -d KERNEL_GZIP -d SLUB -d SLAB -e SLOB \
    -e MULTI_IRQ_HANDLER -e IRQ_DOMAIN -e GENERIC_IRQ_MULTI_HANDLER
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
grep -q '^CONFIG_ARCH_MULTI_V5=y' "$OUT/kbuild/.config"
grep -q '^CONFIG_CPU_ARM926T=y' "$OUT/kbuild/.config"
grep -q '^CONFIG_KERNEL_LZO=y' "$OUT/kbuild/.config"
grep -q '^CONFIG_SLOB=y' "$OUT/kbuild/.config"
grep -q '^CONFIG_OF_RESERVED_MEM=y' "$OUT/kbuild/.config"
! grep -q '^CONFIG_CPU_V7=y' "$OUT/kbuild/.config"
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
arm-linux-gnueabi-readelf -A "$OUT/kbuild/vmlinux" | grep -q 'Tag_CPU_arch: v5TE'
cp "$OUT/kbuild/arch/arm/boot/zImage" "$OUT/artifacts/zImage"
ls -lh "$OUT/artifacts/zImage"
