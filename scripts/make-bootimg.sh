#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KERNEL=${1:-$ROOT/kernel/arch/arm64/boot/Image}
RAMDISK=${2:-$ROOT/out/initramfs.cpio.gz}
QCDT=${3:-$ROOT/out/boot.qcdt}
OUTPUT=${4:-$ROOT/out/boot-gtaxllte-linux-root.img}
CMDLINE=${CMDLINE:-"console=ttySAC2,115200 earlycon loglevel=7 androidboot.hardware=universal7870 printk.devkmsg=on"}

for f in "$KERNEL" "$RAMDISK" "$QCDT"; do
    [ -f "$f" ] || { echo "missing input: $f" >&2; exit 1; }
done
command -v mkbootimg >/dev/null 2>&1 || {
    echo "mkbootimg not found in PATH (see docs/BUILD.md)" >&2
    exit 1
}

mkdir -p "$(dirname "$OUTPUT")"
set -- python3 "$ROOT/scripts/make-samsung-bootimg.py" \
    --kernel "$KERNEL" --ramdisk "$RAMDISK" --qcdt "$QCDT" \
    --cmdline "$CMDLINE" --output "$OUTPUT"
if [ -n "${BOOT_TEMPLATE:-}" ]; then
    set -- "$@" --template "$BOOT_TEMPLATE"
fi
exec "$@"
