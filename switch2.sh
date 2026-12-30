#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
if [[ -n "${DEVKITPRO:-}" && -x "$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc" &&
      -f "$DEVKITPRO/libounce/switch.specs" && -f "$DEVKITPRO/libounce/lib/libnx.a" ]]; then
    exec bash build-switch.sh
fi
image="${OUNCE_IMAGE:-ounce-devkit:latest}"
if ! command -v docker >/dev/null || ! docker image inspect "$image" >/dev/null; then
    printf 'Missing devkitA64/libounce or local Docker image %s. See docs/uso.md.\n' "$image" >&2
    exit 2
fi
docker run --rm --network none --user "$(id -u):$(id -g)" \
    -e ZLIB_ROOT="${ZLIB_ROOT:-/opt/devkitpro/portlibs/switch}" -e DEVKITPRO=/opt/devkitpro -e HOME=/tmp -v "$PWD:/build/lunaria" \
    -w /build/lunaria "$image" bash build-switch.sh
