#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
CC=${CC:-aarch64-linux-gnu-gcc}
OUT=${OUT:-$ROOT/initramfs/bin}
cd "$ROOT/tools"
for p in ${*:-bootmenu rescueterm charger textscreen wifiscan}; do
	$CC -O3 -mcpu=cortex-a53 -Wall -Wextra -fno-math-errno -DUI_DIR='"ui"' \
		-static -s -o "$OUT/$p" $p.c -lpthread
	ls -l "$OUT/$p"
done
