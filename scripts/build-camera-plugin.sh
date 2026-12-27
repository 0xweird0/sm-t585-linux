#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
#
# PipeWire's camera part with 10 picture buffers. With its normal 4 an app that
# shows and records at the same time loses every second picture.
# PipeWire 1.4 (Debian 13) gives 16 and needs nothing.
#   1.6   Ubuntu, Arch, Fedora          musl   Alpine
# Needs aarch64-linux-gnu-gcc, apt-get and dpkg-deb. Nothing gets installed.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SRC=${SRC:-$ROOT/out/camera-plugin}
CC=${CC:-aarch64-linux-gnu-gcc}
ALPINE=${ALPINE:-https://dl-cdn.alpinelinux.org/alpine/v3.25/main/aarch64}
V=1.6.12
mkdir -p "$SRC"
cd "$SRC"
[ -f pipewire-$V.tar.gz ] ||
	curl -fL -o pipewire-$V.tar.gz https://gitlab.freedesktop.org/pipewire/pipewire/-/archive/$V/pipewire-$V.tar.gz
sha256sum -c - <<EOF
73dd5d5c7e67993d33de0930df5189bd5cb8883d8e3c81ab7866b1370f029eb3  pipewire-$V.tar.gz
EOF
rm -rf build && mkdir -p build/deb build/glibc build/musl build/k
cd build
tar xzf ../pipewire-$V.tar.gz
f=pipewire-$V/spa/plugins/v4l2/v4l2-source.c
sed -i 's/SPA_MIN(4u, port->max_buffers)/SPA_MIN(10u, port->max_buffers)/' $f
grep -q 'SPA_MIN(10u' $f

(cd deb && apt-get download libc6-dev-arm64-cross libc6-arm64-cross libudev-dev libsystemd-dev)
for d in deb/*.deb; do dpkg-deb -x "$d" glibc; done
curl -fsL "$ALPINE/APKINDEX.tar.gz" | tar xzO APKINDEX > index
for p in musl musl-dev eudev-dev eudev-libs; do
	v=$(awk -v p="P:$p" 'BEGIN { RS = ""; FS = "\n" } { for (i = 1; i <= NF; i++) if ($i == p) for (j = 1; j <= NF; j++) if ($j ~ /^V:/) print substr($j, 3) }' index)
	curl -fsL "$ALPINE/$p-$v.apk" | tar xz -C musl 2>/dev/null
done
ln -s /usr/include/linux /usr/include/asm-generic k/
ln -s /usr/include/aarch64-linux-gnu/asm k/asm

# Only the names of these two libraries are needed
stub() { echo | $CC -shared -nostdlib -Wl,-soname,$1 -o $1 -x c -; }
stub libudev.so.1
stub libsystemd.so.0
echo '#define HAVE_LIBUDEV 1' > config.h
mkdir logind && printf '#define HAVE_LIBUDEV 1\n#define HAVE_LOGIND 1\n' > logind/config.h

G=glibc/usr/aarch64-linux-gnu
GCC=$($CC -print-file-name=include)
plugin() { # name, config, options
	o=$ROOT/tools/camera/spa/$1/v4l2; c=$2; p=pipewire-$V/spa; shift 2
	mkdir -p "$o"
	$CC -O2 -fPIC -shared -std=gnu11 -D_GNU_SOURCE -DFASTPATH -ffile-prefix-map="$PWD"/= \
		-nostdinc -isystem "$GCC" -I"$c" -I$p/include -o "$o/libspa-v4l2.so" \
		$p/plugins/v4l2/v4l2.c $p/plugins/v4l2/v4l2-device.c \
		$p/plugins/v4l2/v4l2-source.c $p/plugins/v4l2/v4l2-udev.c \
		-Wl,--no-as-needed -Wl,--build-id=none libudev.so.1 "$@"
	aarch64-linux-gnu-strip "$o/libspa-v4l2.so"
}
plugin 1.6 logind -isystem $G/include -isystem k -idirafter glibc/usr/include \
	-B$G/lib/ -L$G/lib --sysroot=glibc libsystemd.so.0 -lm
plugin musl . -isystem musl/usr/include -isystem k -nostdlib \
	-Lmusl/usr/lib -Lmusl/lib -l:libc.musl-aarch64.so.1 -lgcc
ls -l "$ROOT"/tools/camera/spa/*/v4l2/*.so
