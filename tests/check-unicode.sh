#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../source"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
flags=(-std=gnu11 -Wall -Wextra -Werror -I.)
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie)
fi
cc "${flags[@]}" ../tests/test_unicode.c -o "$work/codec"
"$work/codec"
