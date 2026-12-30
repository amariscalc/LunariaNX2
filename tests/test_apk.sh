#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
xapk="$(realpath "$1")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
flags=(-std=gnu11 -Wall -Wextra -Werror -I"$root/source" -DLUNARIA_PROBE_ROOT='"./"' "$root/source/apk.c" "$root/source/manifest.c" "$root/source/surface.c" "$root/tests/check_apk.c")
cc "${flags[@]}" -DLUNARIA_ZLIB -lz -o check
cc "${flags[@]}" -o noz
./check loose
python3 "$root/minimal.py" "$xapk" apple --dpi 480
if grep -q classes5.dex apple/profile.json; then ./check apk_7_1_0; else ./check apk_7_0_3; fi
./noz requires_zlib
mv apple/config.xxhdpi.apk density
echo 'invalid fallback' > apple/classes.dex
./check invalid_set
mv density apple/config.xxhdpi.apk
printf 'X' | dd of=apple/config.arm64_v8a.apk bs=1 seek=1 conv=notrunc status=none
./check profile_mismatch
echo 'PASS xxhdpi, DEX/ELF reads, bounds, missing zlib, incomplete set, corruption and no loose fallback'
