#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
OUT=$ROOT/out
ART=$OUT/artifacts

test -f "$ART/micropython-armv5te"
# Copy tinybot.py from projects/tinybot/tinybot.py into $ROOT/work/ before running in container
test -f "$ROOT/work/tinybot.py"

${CROSS_COMPILE}gcc -Os -static -nostdlib -fno-stack-protector -fno-builtin \
    -march=armv5te -marm -Wl,--build-id=none \
    -o "$OUT/e171-s7-init" "$ROOT/work/e171-s7-init.c"

cat > "$OUT/initramfs_s7.list" <<'EOF'
dir /bin 0755 0 0
dir /dev 0755 0 0
dir /proc 0755 0 0
dir /tmp 0777 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/e171log 0600 0 0 c 10 120
nod /dev/e171cmd 0600 0 0 c 10 121
file /bin/micropython /work/out/artifacts/micropython-armv5te 0755 0 0
file /tinybot.py /work/work/tinybot.py 0644 0 0
file /init /work/out/e171-s7-init 0755 0 0
EOF

# Rebuild zImage with Stage-7 persistent ACM driver + MicroPython + tinybot.py
install -m 0644 "$ROOT/work/e171-hsusb-acm-s7.c" "$KSRC/drivers/clocksource/e171-hsusb-acm-s7.c"
sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o e171-hsusb-acm-s7.o\n' >> "$KSRC/drivers/clocksource/Makefile"

"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-mpy \
    --set-str INITRAMFS_SOURCE "$OUT/initramfs_s7.list"
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
cp "$OUT/kbuild/arch/arm/boot/zImage" "$ART/zImage-stage7-mpy"
ls -lh "$ART/zImage-stage7-mpy"
sha256sum "$ART/zImage-stage7-mpy"
