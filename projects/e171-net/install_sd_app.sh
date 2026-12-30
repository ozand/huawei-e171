#!/usr/bin/env bash
# Safely install a web app directory onto the Huawei E171 microSD (/mnt/apps/<id>/).
# Verifies block device belongs to E171_USB and carries LABEL=e171-root before mounting.
set -euo pipefail

DEV=${E171_SD_DEV:-/dev/sdb}
TARGET_USB=${E171_USB:-3-3.3.2}
SRC=${1:-$(dirname "$0")/apps/hello}
APP_ID=$(basename "$SRC")

test -f "$SRC/manifest.json" && test -f "$SRC/index.html"
DEV_NAME=$(basename "$DEV")
SYS_PATH=$(readlink -f "/sys/block/$DEV_NAME")
echo "$SYS_PATH" | grep -q "$TARGET_USB" || { echo "REFUSE: $DEV ($SYS_PATH) is not on $TARGET_USB"; exit 1; }
LABEL=$(blkid -s LABEL -o value "$DEV" 2>/dev/null || true)
test "$LABEL" = "e171-root" || { echo "REFUSE: $DEV label is '$LABEL', expected 'e171-root'"; exit 1; }

MNT=$(mktemp -d /tmp/e171-sd-XXXXXX)
cleanup() { sync || true; umount "$MNT" 2>/dev/null || true; rmdir "$MNT" 2>/dev/null || true; }
trap cleanup EXIT

mount -t ext3 "$DEV" "$MNT"
mkdir -p "$MNT/apps/$APP_ID"
cp -f "$SRC"/* "$MNT/apps/$APP_ID/"
ls -lh "$MNT/apps/$APP_ID"
sync
echo "OK: installed /mnt/apps/$APP_ID/ on $DEV (e171-root)"
