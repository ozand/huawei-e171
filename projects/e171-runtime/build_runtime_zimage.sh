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
BUNDLE=""
if test "${1:-}" = "--bundle" && test -n "${2:-}"; then
    BUNDLE="$2"
    shift 2
fi
if test -n "$BUNDLE" && test "$BUNDLE" != "aparser"; then
    echo "Unknown --bundle '$BUNDLE' (supported: aparser)" >&2
    exit 2
fi

ML_LINES=""
if test -f "$ART/e171-router-v3"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-router $ART/e171-router-v3 0755 0 0"
elif test -f "$ART/e171-router-v2"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-router $ART/e171-router-v2 0755 0 0"
fi
if test -f "$ART/e171-edgecoder-v2"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-edgecoder $ART/e171-edgecoder-v2 0755 0 0"
fi
if test -f "$ART/e171-mini-qmd-univ"; then
    ML_LINES="${ML_LINES}"$'\n'"file /bin/e171-mini-qmd $ART/e171-mini-qmd-univ 0755 0 0"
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
# ADR-006: keep default zImage-runtime clean of domain-specific A-Parser models.
# e171-mini-qmd-univ is compiled with -DQMD_NO_BUILTIN_SYN (zero built-in synonyms);
# pass --syn-file /mnt/apps/aparser/aparser56_v2_nce.syn at runtime or use --bundle aparser.
OUT_NAME="zImage-runtime"
LIST_PATH="$OUT/initramfs_rt.list"
if test "$BUNDLE" = "aparser"; then
    OUT_NAME="zImage-aparser"
    LIST_PATH="$OUT/initramfs_aparser.list"
    QMD_BIN="$ART/e171-mini-qmd-univ"
    if ! test -f "$QMD_BIN"; then QMD_BIN="$ART/e171-mini-qmd-v2"; fi
    cat > "$LIST_PATH" <<EOF
dir /bin 0755 0 0
dir /dev 0755 0 0
dir /runtimes 0755 0 0
dir /apps 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/e171log 0600 0 0 c 10 120
nod /dev/e171cmd 0600 0 0 c 10 121
$MCP_LINE
file /bin/e171-router $ART/e171-router-v3 0755 0 0
file /bin/e171-edgecoder $ART/e171-edgecoder-v2 0755 0 0
file /bin/e171-mini-qmd $QMD_BIN 0755 0 0
file /apps/router.bin $ROOT/work/hadi2/r56s_8k_wb.bin 0644 0 0
file /apps/aparser56_v2_nce.qmdx $ROOT/work/hadi2/aparser56_v2_nce.qmdx 0644 0 0
file /apps/aparser56_v2_nce.syn $ROOT/work/hadi2/aparser56_v2_nce.syn 0644 0 0
file /apps/ec61_3l_nce_mrl_int4.bin $ROOT/work/hadi2/ec61_3l_nce_mrl_int4.bin 0644 0 0
file /apps/ec61_3l_nce_mrl.emb $ROOT/work/hadi2/ec61_3l_nce_mrl.emb 0644 0 0
file /init $OUT/e171-rt-init 0755 0 0
EOF
else
    cat > "$LIST_PATH" <<EOF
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
        echo "dir /runtimes/jvm-lib 0755 0 0" >> "$LIST_PATH"
        find "$OUT/jvm-lib-test" -type d | sort | tail -n +2 | while read -r d; do
            rel=${d#$OUT/jvm-lib-test/}
            echo "dir /runtimes/jvm-lib/$rel 0755 0 0" >> "$LIST_PATH"
        done
        find "$OUT/jvm-lib-test" -type f | sort | while read -r f; do
            rel=${f#$OUT/jvm-lib-test/}
            echo "file /runtimes/jvm-lib/$rel $f 0644 0 0" >> "$LIST_PATH"
        done
    fi
fi

grep -q "^CONFIG_ARCH_MULTI_V5=y" "$OUT/kbuild/.config"
grep -q "^CONFIG_CPU_ARM926T=y" "$OUT/kbuild/.config"
grep -q "^# CONFIG_VFP is not set" "$OUT/kbuild/.config"

install -m 0644 "$RT/e171-hsusb-acm-rt.c" "$KSRC/drivers/clocksource/e171-hsusb-acm-rt.c"
sed -i '/e171-/d' "$KSRC/drivers/clocksource/Makefile"
printf '\nobj-y += e171-ramlog-msm.o e171-ret-msm.o e171-mmc-msm.o e171-hsusb-acm-rt.o\n' >> "$KSRC/drivers/clocksource/Makefile"

"$KSRC/scripts/config" --file "$OUT/kbuild/.config" \
    --set-str LOCALVERSION -e171-rt \
    --set-str INITRAMFS_SOURCE "$LIST_PATH"
make -C "$KSRC" O="$OUT/kbuild" olddefconfig
make -C "$KSRC" O="$OUT/kbuild" -j"$(nproc)" zImage
cp "$OUT/kbuild/arch/arm/boot/zImage" "$ART/$OUT_NAME"
ls -lh "$ART/$OUT_NAME"
