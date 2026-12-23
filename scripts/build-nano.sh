#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SRC=${SRC:-$ROOT/out/nano}
CC=${CC:-aarch64-linux-gnu-gcc}
HOST=aarch64-linux-gnu
JOBS=${JOBS:-$(nproc)}
NANO=nano-9.4
NCURSES=ncurses-6.6

mkdir -p "$SRC"
cd "$SRC"
[ -f $NANO.tar.xz ] || curl -fLO https://ftp.gnu.org/gnu/nano/$NANO.tar.xz
[ -f $NCURSES.tar.gz ] || curl -fLO https://ftp.gnu.org/gnu/ncurses/$NCURSES.tar.gz
sha256sum -c - <<EOF
f3b688f50d7458cd6cfcea1200a8dad7405fe92da7036200eb7ecf42480c99be  $NANO.tar.xz
355b4cbbed880b0381a04c46617b7656e362585d52e9cf84a67e2009b749ff11  $NCURSES.tar.gz
EOF
rm -rf build && mkdir build && cd build
tar xf ../$NCURSES.tar.gz
tar xf ../$NANO.tar.xz

cd $NCURSES
./configure --host=$HOST --prefix="$PWD/../root" CC="$CC" CFLAGS=-Os \
	--without-cxx --without-cxx-binding --without-ada --without-manpages \
	--without-progs --without-tests --without-debug --without-shared \
	--disable-database --disable-home-terminfo --with-fallbacks=linux,vt100,xterm,xterm-256color,screen,tmux \
	--disable-widec --with-normal
make -j"$JOBS" libs
make install.libs install.includes

cd ../$NANO
./configure --host=$HOST CC="$CC" CFLAGS="-Os -Wno-error=implicit-function-declaration" \
	CPPFLAGS="-I$PWD/../root/include -I$PWD/../root/include/ncurses" \
	LDFLAGS="-static -L$PWD/../root/lib" \
	NCURSES_CFLAGS="-I$PWD/../root/include" NCURSES_LIBS="-lncurses" \
	--disable-nls --disable-libmagic --disable-utf8 --disable-speller --disable-browser --disable-extra
make -j"$JOBS"
aarch64-linux-gnu-strip -o "$ROOT/initramfs/bin/nano" src/nano
ls -l "$ROOT/initramfs/bin/nano"
