#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
if [[ -z "${DEVKITPRO:-}" || ! -x "$DEVKITPRO/devkitA64/bin/aarch64-none-elf-gcc" ||
      ! -f "$DEVKITPRO/libounce/switch.specs" || ! -f "$DEVKITPRO/libounce/lib/libnx.a" ]]; then
    echo 'Missing devkitA64/libounce. Run bash switch2.sh with your ounce-devkit image.' >&2
    exit 2
fi
export PATH="$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
sha256sum -c tests/fixtures.sha256
make -B -C source -j2 all
test -s build/lunaria-probe.nro
test "$(dd if=build/lunaria-probe.nro bs=1 skip=16 count=4 2>/dev/null)" = NRO0
install -Dm644 build/lunaria-probe.nro switch/lunaria-probe/lunaria-probe.nro
sha256sum switch/lunaria-probe/lunaria-probe.nro
python3 source/package_sd.py
sha256sum build/Lunaria-NX2-0.27.0-SD.zip
printf '%s\n' 'Ready: switch/lunaria-probe/lunaria-probe.nro'
