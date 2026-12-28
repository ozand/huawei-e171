#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
OUT=$ROOT/out
ART=$OUT/artifacts
mkdir -p "$ART"

# 1. Build standalone e171_nand_stub.bin (linked at 0x00100000)
${CROSS_COMPILE}as -o "$OUT/e171_nand_stub.o" "$ROOT/work/e171_nand_stub.S"
${CROSS_COMPILE}ld -Ttext=0x00100000 -o "$OUT/e171_nand_stub.elf" "$OUT/e171_nand_stub.o"
${CROSS_COMPILE}objcopy -O binary "$OUT/e171_nand_stub.elf" "$ART/e171_nand_stub.bin"
ls -lh "$ART/e171_nand_stub.bin"

# 2. Build minimal Stage-6 PID 1 (BusyBox-from-SD bridge + graceful fallback)
${CROSS_COMPILE}gcc -Os -static -nostdlib -fno-stack-protector -fno-builtin \
    -march=armv5te -marm -Wl,--build-id=none \
    -o "$OUT/e171-s6-init" "$ROOT/work/e171-s6-init.c"
cat > "$OUT/initramfs_s6.list" <<'EOF'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/e171log 0600 0 0 c 10 120
nod /dev/e171cmd 0600 0 0 c 10 121
file /init /work/out/e171-s6-init 0755 0 0
EOF

# 3. Install Stage-6 persistent USB ACM driver and build zImage
install -m 0644 "$ROOT/work/e171-hsusb-acm-s6.c" "$KSRC/drivers/clocksource/e171-hsusb-acm-s6.c"
sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o e171-hsusb-acm-s6.o\n' >> "$KSRC/drivers/clocksource/Makefile"

"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-stage6 \
    --set-str INITRAMFS_SOURCE "$OUT/initramfs_s6.list"
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
cp "$OUT/kbuild/arch/arm/boot/zImage" "$ART/zImage-stage6"
ls -lh "$ART/zImage-stage6"
