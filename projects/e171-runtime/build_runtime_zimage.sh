#!/usr/bin/env bash
set -euo pipefail
export ARCH=arm
export CROSS_COMPILE=arm-linux-gnueabi-

ROOT=/work
KSRC=$ROOT/src/linux-6.1.119
RT=$ROOT/work/e171-runtime
OUT=$ROOT/out
ART=$OUT/artifacts

test -f "$ART/micropython-rt"
test -f "$ART/e171-rust-probe"

${CROSS_COMPILE}gcc -Os -static -nostdlib -fno-stack-protector -fno-builtin \
    -march=armv5te -marm -Wl,--build-id=none \
    -o "$OUT/e171-rt-init" "$RT/e171-rt-init.c"

MCP_LINE=""
if test -f "$ART/e171-mcp"; then
    MCP_LINE="file /runtimes/e171-mcp $ART/e171-mcp 0755 0 0"
fi
FFT_LINE=""
if test -f "$ART/kissfft-bench-q15"; then
    FFT_LINE="file /runtimes/kissfft-q15 $ART/kissfft-bench-q15 0755 0 0"
fi
JVM_LINES=""
if test -f "$ART/e171-jvm"; then
    JVM_LINES="file /runtimes/e171-jvm $ART/e171-jvm 0755 0 0"
fi
ML_LINES=""
if test -f "$ART/e171-router-v2"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-router $ART/e171-router-v2 0755 0 0"
fi
if test -f "$ART/e171-moe-v5"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-moe $ART/e171-moe-v5 0755 0 0"
elif test -f "$ART/e171-moe-v4"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-moe $ART/e171-moe-v4 0755 0 0"
fi
if test -f "$ART/e171-card"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-card $ART/e171-card 0755 0 0"
fi
if test -f "$ART/e171-anomaly"; then
    ML_LINES="${ML_LINES}"$'\n'"file /runtimes/e171-anomaly $ART/e171-anomaly 0755 0 0"
fi
if test -f "$ART/e171-fft-anomaly"; then
    ML_LINES="${ML_LINES}"$'\n'"file /runtimes/e171-fft-anomaly $ART/e171-fft-anomaly 0755 0 0"
fi
# Prefer 56-method Qwen3.8-distilled cascade bundle when staged; fall back to 16-method
if test -f "$ROOT/work/aparser56/router_56.bin"; then
    ML_LINES="${ML_LINES}"$'\n'"file /apps/router.bin $ROOT/work/aparser56/router_56.bin 0644 0 0"
    ML_LINES="${ML_LINES}"$'\n'"file /apps/tok.bin $ROOT/work/aparser56/tok_56.bin 0644 0 0"
    ML_LINES="${ML_LINES}"$'\n'"file /apps/cards.bin $ROOT/work/aparser56/cards.bin 0644 0 0"
    ML_LINES="${ML_LINES}"$'\n'"file /apps/model_bitnet5_loop2.bin $ROOT/work/aparser56/model_bitnet5_loop2_56.bin 0644 0 0"
else
    for f in router.bin tok.bin cards.bin model_bitnet5_loop2.bin; do
        if test -f "$ROOT/work/aparser/$f"; then
            ML_LINES="${ML_LINES}"$'\n'"file /apps/$f $ROOT/work/aparser/$f 0644 0 0"
        fi
    done
fi
for f in anomaly.bin anomaly_fft.bin; do
    if test -f "$ROOT/work/aparser/$f"; then
        ML_LINES="${ML_LINES}"$'\n'"file /apps/$f $ROOT/work/aparser/$f 0644 0 0"
    fi
done

cat > "$OUT/initramfs_rt.list" <<EOF
dir /bin 0755 0 0
dir /dev 0755 0 0
dir /runtimes 0755 0 0
dir /apps 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/e171log 0600 0 0 c 10 120
nod /dev/e171cmd 0600 0 0 c 10 121
file /bin/micropython $ART/micropython-rt 0755 0 0
file /bin/e171-rust-probe $ART/e171-rust-probe 0755 0 0
slink /runtimes/micropython /bin/micropython 0755 0 0
slink /runtimes/rust-probe /bin/e171-rust-probe 0755 0 0
$MCP_LINE
$FFT_LINE
$JVM_LINES
$ML_LINES
file /tinybot.py $ROOT/work/tinybot.py 0644 0 0
file /init $OUT/e171-rt-init 0755 0 0
EOF

if test -d "$OUT/jvm-lib-test"; then
    echo "dir /runtimes/jvm-lib 0755 0 0" >> "$OUT/initramfs_rt.list"
    find "$OUT/jvm-lib-test" -type d | sort | tail -n +2 | while read -r d; do
        rel=${d#$OUT/jvm-lib-test/}
        echo "dir /runtimes/jvm-lib/$rel 0755 0 0" >> "$OUT/initramfs_rt.list"
    done
    find "$OUT/jvm-lib-test" -type f | sort | while read -r f; do
        rel=${f#$OUT/jvm-lib-test/}
        echo "file /runtimes/jvm-lib/$rel $f 0644 0 0" >> "$OUT/initramfs_rt.list"
    done
fi

install -m 0644 "$RT/e171-hsusb-acm-rt.c" "$KSRC/drivers/clocksource/e171-hsusb-acm-rt.c"
sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o e171-hsusb-acm-rt.o\n' >> "$KSRC/drivers/clocksource/Makefile"

"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-rt \
    --set-str INITRAMFS_SOURCE "$OUT/initramfs_rt.list"
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
cp "$OUT/kbuild/arch/arm/boot/zImage" "$ART/zImage-runtime"
ls -lh "$ART/zImage-runtime"
