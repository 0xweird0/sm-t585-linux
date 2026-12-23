#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
cd "$(dirname "$0")" || exit 1
command -v clang > /dev/null && command -v wasm-ld > /dev/null ||
	{ echo "clang or wasm-ld is missing. Install them: sudo apt install clang lld" >&2; exit 1; }
clang --target=wasm32 -O3 -msimd128 -nostdlib -fno-math-errno -Wall -Wextra \
	-Wl,--no-entry -Wl,--strip-all \
	-Wl,--export=web_start,--export=web_init,--export=web_draw,--export=web_scale,--export=fx_story \
	-o fx.wasm.new fx.c "$@" && mv fx.wasm.new fx.wasm
