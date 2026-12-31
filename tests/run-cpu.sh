#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../source"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags=(-std=gnu11 -I. -Ivendor -Wall -Wextra -Werror -Wno-override-init -DLUNARIA_ZLIB)
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie)
fi
cc "${flags[@]}" ../tests/test_cpu.c apk.c bionic.c bionic_heap.c -lm -lz -o "$tmp/cpu"
cc "${flags[@]}" -pthread ../tests/test_cancel.c apk.c bionic.c bionic_heap.c -lm -lz -o "$tmp/cancel"
timeout 15 "$tmp/cancel"
python3 ../tests/test_cpu.py "$tmp/cpu"
