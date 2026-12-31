#!/usr/bin/env bash
# Run only the local APK probe. Exit 3 means the app has not shown a window.
set -euo pipefail
export LC_ALL=C PYTHONUTF8=1
if (( $# < 1 || $# > 2 )); then echo 'Usage: bash tests/check-launch.sh AppleMusic.apkm [320|480]' >&2; exit 2; fi
root="$(cd "$(dirname "$0")/.." && pwd)"
xapk="$(realpath "$1")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
cd "$root"
sha256sum --quiet -c tests/fixtures.sha256
mkdir -p "$work/switch/lunaria-probe"
for fixture in audio.dex execute.dex fixture.dex libnx2probe.so; do
    cp "switch/lunaria-probe/$fixture" "$work/switch/lunaria-probe/"
done
python3 minimal.py "$xapk" "$work/switch/lunaria-probe/apple" --dpi "${2:-320}" >/dev/null
cd source
python3 embed_fixture.py ../switch/lunaria-probe/libnx2probe.so > "$work/expected_elf.h"
cc -std=gnu11 -DLUNARIA_ZLIB -O1 -Wno-override-init -I. -Ivendor -I"$work" -Icompat -pthread \
   -DLUNARIA_PROBE_ROOT='"switch/lunaria-probe/"' ../tests/host_vm.c \
   surface.c manifest.c apk.c startup_probe.c elf_probe.c android_elf.c dex_probe.c execute_probe.c \
   ndk_image.c bionic.c bionic_heap.c dvm.c platform.c vendor/dex.c vendor/linker64.c \
   -lm -lz -o "$work/vm"
cd "$work"
./vm --startup > boot.log
echo "dpi=${2:-320}"
grep -E '^(provider_[a-z_]+|manifest_package|manifest_version|app_directories|min_sdk|target_sdk|package_mode|package_version_code|load_library_request|application_class_init|lifecycle|native_enter|jni_completed|guest_link|jni_unimplemented_slot|ndk_step_limit|ndk_stop_offset|ndk_import_failed|dex_jni_steps|dex_jni_path|dex_jni_status|dex_jni|guest_exception_at|first_external_failure|elf_dependency|apple_[a-z_]+|launcher_[a-z_]+|window_[a-z_]+)=' boot.log | grep -v '^load_library_request=nx2probe'
python3 "$root/diagnose.py" boot.log >&2
