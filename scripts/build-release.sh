#!/bin/sh
# Copyright (C) 2026 0xweird0
# https://github.com/0xweird0/sm-t585-linux
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
OUT=${OUT:-$ROOT/out}
export TZ=UTC
DAY=${BUILD_DAY:-$(date +%Y-%m-%d)}
export OUT BUILD_DAY="$DAY"
[ -s "$OUT/boot-gtaxllte-linux-root.img" ] || { echo "run scripts/build.sh first" >&2; exit 1; }
"$ROOT/scripts/build-data-folder.sh"
D=$OUT/release/files
rm -rf "$OUT/release"
M=$D/META-INF/com/google/android
mkdir -p "$M"
cp "$OUT/boot-gtaxllte-linux-root.img" "$D/boot.img"
cp "$OUT/data-linux.tar.gz" "$ROOT/scripts/install-on-tablet.sh" "$D/"
cp "$ROOT/scripts/twrp-update-binary" "$M/update-binary"
echo "# TWRP runs update-binary" > "$M/updater-script"
cd "$D"
sha256sum boot.img data-linux.tar.gz > SHA256SUMS
find . -exec touch -d "$DAY" {} +
python3 -m zipfile -c ../t585-linux.zip META-INF boot.img data-linux.tar.gz install-on-tablet.sh SHA256SUMS
cd ..
rm -r files
mkdir -p maker/animation-maker
for f in README.md anim.js build-fx.sh fx.c fx.wasm index.html maker.py make-themes.py preview.html worker.js; do
	cp "$ROOT/animation-maker/$f" maker/animation-maker/
done
cp "$ROOT/LICENSE" maker/animation-maker/
find maker -exec touch -d "$DAY" {} +
(cd maker && python3 -m zipfile -c ../animation-maker.zip animation-maker)
rm -r maker
cp "$ROOT/scripts/boot-backup.py" "$ROOT/scripts/connect.py" .
python3 -m zipfile -l t585-linux.zip
sha256sum t585-linux.zip animation-maker.zip boot-backup.py connect.py
