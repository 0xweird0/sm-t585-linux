#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SRC=$ROOT/kernel
OUT=${OUT:-$ROOT/out}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
ARCH=arm64
CROSS_COMPILE=${CROSS_COMPILE:-aarch64-linux-gnu-}
HOSTCC=${HOSTCC:-gcc}
HOSTCXX=${HOSTCXX:-g++}
CMDLINE=${CMDLINE:-"console=ttySAC2,115200 earlycon loglevel=7 androidboot.hardware=universal7870 printk.devkmsg=on"}
export ARCH CROSS_COMPILE HOSTCC HOSTCXX CMDLINE
export KBUILD_BUILD_USER=${KBUILD_BUILD_USER:-builder} KBUILD_BUILD_HOST=${KBUILD_BUILD_HOST:-t585}
export TZ=UTC
DAY=${BUILD_DAY:-$(date +%Y-%m-%d)}
export BUILD_DAY="$DAY"
export KBUILD_BUILD_TIMESTAMP="$(LC_ALL=C date -d "$DAY" '+%a %b %e 00:00:00 UTC %Y')"

if [ ! -f "$SRC/Makefile" ]; then
    echo "kernel/ is missing. Clone the whole repo." >&2
    exit 1
fi

BOARD=initramfs/vendor/firmware/ath10k/QCA9377/hw1.0/board.bin
if [ ! -s "$ROOT/$BOARD" ]; then
    echo "$BOARD is missing, Wi-Fi needs it. Where to get it: docs/BUILD.md" >&2
    exit 1
fi

for tool in make "${CROSS_COMPILE}gcc" python3 gzip cpio zstd cc mkbootimg; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "missing required tool: $tool (see docs/BUILD.md)" >&2
        exit 1
    fi
done

mkdir -p "$OUT"
LOG=$OUT/build.log
: > "$LOG"

run() {
    printf '>>> %s\n' "$*" >> "$LOG"
    if ! "$@" >> "$LOG" 2>&1; then
        echo "command failed: $*" >&2
        echo "--- last 40 lines of $LOG ---" >&2
        tail -n 40 "$LOG" >&2
        exit 1
    fi
}

cd "$SRC"

echo "[1/6] configuring"
cp "$ROOT/configs/baseline-kernel-config.txt" .config
cp "$ROOT/configs/exynos7870.config" arch/arm64/configs/exynos7870.config
run ./scripts/kconfig/merge_config.sh -m -O . .config arch/arm64/configs/exynos7870.config
run make olddefconfig

echo "[2/6] building Image, modules and DTBs (-j$JOBS)"
run make -j"$JOBS" KALLSYMS_EXTRA_PASS=1 Image modules dtbs

KREL=$(make -s kernelrelease)
if [ -z "$KREL" ]; then
    echo "could not read kernelrelease" >&2
    exit 1
fi
echo "kernel release: $KREL"

echo "[3/6] installing modules"
rm -rf "$OUT/modules"
run make INSTALL_MOD_PATH="$OUT/modules" INSTALL_MOD_STRIP=1 modules_install
# Tells the boot menu that a distro needs these modules, also when the name is the same
(cd "$OUT/modules/lib/modules/$KREL" && find . -name '*.ko*' -type f | LC_ALL=C sort | xargs sha256sum | sha256sum | cut -c1-64 > t585-build)
run sh -c 'cd "$1" && tar czf "$2" lib' sh "$OUT/modules" "$OUT/modules.tar.gz"

echo "[4/6] packing initramfs"
KREL="$KREL" OUT="$OUT" "$ROOT/scripts/build-initramfs.sh" >> "$LOG" 2>&1

echo "[5/6] packing QCDT"
run cc -O2 -o "$OUT/dtbTool-exynos" "$ROOT/dtbtool-exynos/dtbtool-exynos.c" -lfdt
DTB=$SRC/arch/arm64/boot/dts/exynos/exynos7870-gtaxllte.dtb
if [ ! -f "$DTB" ]; then
    echo "missing DTB: $DTB" >&2
    exit 1
fi
run "$OUT/dtbTool-exynos" -o "$OUT/boot.qcdt" -s 2048 "$DTB"

echo "[6/6] building boot image"
BOOT=$OUT/boot-gtaxllte-linux-root.img
"$ROOT/scripts/make-bootimg.sh" \
    "$SRC/arch/arm64/boot/Image" \
    "$OUT/initramfs.cpio.gz" \
    "$OUT/boot.qcdt" \
    "$BOOT" >> "$LOG" 2>&1

echo "done:"
ls -l "$BOOT" "$OUT/initramfs.cpio.gz" "$OUT/boot.qcdt" "$OUT/modules.tar.gz"
sha256sum "$BOOT"
