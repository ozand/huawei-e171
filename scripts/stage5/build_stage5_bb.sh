#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
OUT=$ROOT/out
INITRAMFS_LIST=$OUT/initramfs_bb.list
BB_BIN=$OUT/rootfs/busybox-build/busybox
test -x "$BB_BIN"

arm-linux-gnueabi-gcc -O2 -static -nostdlib -ffreestanding \
    -march=armv5te -mcpu=arm926ej-s \
    -o "$OUT/e171-bb-launcher" "$ROOT/work/e171-bb-launcher.c"

cat > "$INITRAMFS_LIST" <<EOF
dir /dev 0755 0 0
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /run 0755 0 0
dir /mnt 0755 0 0
dir /bin 0755 0 0
dir /sbin 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
nod /dev/e171log 0600 0 0 c 240 0
file /init $OUT/e171-bb-launcher 0755 0 0
file /bin/busybox $BB_BIN 0755 0 0
slink /bin/sh busybox 0777 0 0
slink /bin/ls busybox 0777 0 0
slink /bin/free busybox 0777 0 0
slink /bin/uptime busybox 0777 0 0
slink /bin/uname busybox 0777 0 0
slink /bin/ps busybox 0777 0 0
slink /bin/sha256sum busybox 0777 0 0
EOF

# Remove one-off RO MMIO probe object so boot stays clean
install -m 0644 "$ROOT/work/e171-ramlog-msm.c" "$KSRC/drivers/clocksource/e171-ramlog-msm.c"
sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o\n' >> "$KSRC/drivers/clocksource/Makefile"

"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-bb \
    --set-str INITRAMFS_SOURCE "$INITRAMFS_LIST"
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
cp "$KSRC/../out/kbuild/arch/arm/boot/zImage" "$OUT/artifacts/zImage" 2>/dev/null || cp "$OUT/kbuild/arch/arm/boot/zImage" "$OUT/artifacts/zImage"
ls -lh "$OUT/artifacts/zImage"
