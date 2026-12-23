#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SRC=$ROOT/kernel
OUT=${OUT:-$ROOT/out}
ARCH=arm64
CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
export ARCH CROSS_COMPILE
export TZ=UTC
DAY=${BUILD_DAY:-$(date +%Y-%m-%d)}

if [ ! -d "$OUT/modules/lib/modules" ]; then
    echo "out/modules is missing; run scripts/build.sh first" >&2
    exit 1
fi
if [ -z "${KREL:-}" ]; then
    KREL=$(make -s -C "$SRC" kernelrelease)
fi
[ -n "$KREL" ] || { echo "could not determine kernel release" >&2; exit 1; }

RD=$OUT/initramfs
rm -rf "$RD"
cp -a "$ROOT/initramfs" "$RD"
rm -f "$RD/README.md"
for d in data/vendor/wifi dev/pts dev/socket proc root sys system tmp var/run/wpa_supplicant; do
    mkdir -p "$RD/$d"
done
KD=$RD/lib/modules/$KREL/kernel
mkdir -p "$KD"

for m in $(grep -vE '^[[:space:]]*(#|$)' "$ROOT/configs/initramfs-modules.txt"); do
    f=$(find "$OUT/modules/lib/modules/$KREL" -type f \
        \( -name "$m.ko" -o -name "$m.ko.gz" -o -name "$m.ko.zst" \) \
        | head -n 1)
    if [ -z "$f" ]; then
        echo "missing module: $m (looked under $OUT/modules/lib/modules/$KREL)" >&2
        exit 1
    fi
    case "$m" in
        sm5703-fuel-gauge) dest=$KD/drivers/power/supply ;;
        *)                 dest=$KD ;;
    esac
    mkdir -p "$dest"
    case "$f" in
        *.ko.zst) zstd -dcf "$f" > "$dest/$m.ko" ;;
        *.ko.gz)  gzip -dc "$f" > "$dest/$m.ko" ;;
        *)        cp -f "$f" "$dest/$m.ko" ;;
    esac
done

find "$RD" -exec touch -h -d "$DAY" {} +
rm -f "$OUT/initramfs.cpio.gz"
(cd "$RD" && find . -print | LC_ALL=C sort | cpio -o -H newc --owner=0:0 2>/dev/null \
    | gzip -n9 > "$OUT/initramfs.cpio.gz")

ls -l "$OUT/initramfs.cpio.gz"
