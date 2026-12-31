#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
export PYTHONUTF8=1
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
python3 "$ROOT/tests/test_diagnose.py"
bash "$ROOT/tests/run-cpu.sh"
bash "$ROOT/tests/check-unicode.sh"
python3 "$ROOT/tests/test_ouncarium.py"
python3 "$ROOT/tests/test_minimal.py" "$@"
python3 "$ROOT/tests/test_package.py"
python3 "$ROOT/tests/test_package_sd.py"
if (( $# > 1 )); then echo 'Usage: bash tests/run-host-tests.sh [AppleMusic.apkm or AppleMusic.xapk]' >&2; exit 2; fi
if (( $# == 1 )); then
    command -v readelf >/dev/null
    original=$(realpath "$1")
    python3 "$ROOT/preparar-apple-dex.py" "$1" "$TMP" > "$TMP/package.log"
    grep '^Prepared:' "$TMP/package.log"
fi
(cd "$ROOT" && sha256sum --quiet -c tests/fixtures.sha256)
mkdir -p "$TMP/switch/lunaria-probe"
python3 "$ROOT/tests/make_audio_dex.py" "$TMP/audio.dex"
cmp "$TMP/audio.dex" "$ROOT/switch/lunaria-probe/audio.dex"
python3 "$ROOT/tests/make_view_dex.py" "$TMP/window.dex" "$TMP/application.dex"
for fixture in audio.dex execute.dex fixture.dex libnx2probe.so; do
    cp "$ROOT/switch/lunaria-probe/$fixture" "$TMP/switch/lunaria-probe/"
done
cd "$ROOT/source"
python3 embed_fixture.py "$TMP/switch/lunaria-probe/libnx2probe.so" > "$TMP/expected_elf.h"
flags=(-std=gnu11 -DLUNARIA_ZLIB -O0 -g -Wall -Wextra -Werror -Wno-override-init -I. -Ivendor -I"$TMP")
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie)
fi
cc "${flags[@]}" "$ROOT/tests/test_bionic.c" bionic.c bionic_heap.c -lm -lz -o "$TMP/bionic"
"$TMP/bionic"
cc "${flags[@]}" "$ROOT/tests/test_runtime.c" bionic.c bionic_heap.c -lm -lz -o "$TMP/runtime"
"$TMP/runtime"
cc "${flags[@]}" "$ROOT/tests/check_image.c" apk.c ndk_image.c bionic.c bionic_heap.c -lm -lz -o "$TMP/image"
cc "${flags[@]}" "$ROOT/tests/inspect_elf.c" apk.c android_elf.c -lz -o "$TMP/inspect"
"$TMP/inspect" "$TMP/switch/lunaria-probe/libnx2probe.so"
vm_flags=(-Icompat -pthread -DLUNARIA_PROBE_ROOT='"switch/lunaria-probe/"')
sources=(surface.c manifest.c apk.c startup_probe.c elf_probe.c android_elf.c dex_probe.c execute_probe.c ndk_image.c
         bionic.c bionic_heap.c dvm.c platform.c vendor/dex.c vendor/linker64.c)
objects=()
for unit in "${sources[@]}"; do
    obj="$TMP/$(basename "$unit").o"
    cc "${flags[@]}" "${vm_flags[@]}" -c "$unit" -o "$obj"
    objects+=("$obj")
done
cc "${flags[@]}" "${vm_flags[@]}" "$ROOT/tests/host_vm.c" "${objects[@]}" -lm -lz -o "$TMP/vm"
guest_objects=()
for obj in "${objects[@]}"; do
    if [[ $obj != */startup_probe.c.o ]]; then guest_objects+=("$obj"); fi
done
cc "${flags[@]}" "${vm_flags[@]}" "$ROOT/tests/test_guest.c" "${guest_objects[@]}" -lm -lz -o "$TMP/guest"
"$TMP/guest" "$TMP/window.dex" "$TMP/application.dex"
audio_src=(pcm_track.c android_audio.c audio_probe.c "$ROOT/tests/mock/audio_mock.c")
cc "${flags[@]}" "${vm_flags[@]}" -I"$ROOT/tests/mock" "$ROOT/tests/test_worker.c" "$ROOT/tests/mock/audio_mock.c" -o "$TMP/worker"
"$TMP/worker"
cc "${flags[@]}" "${vm_flags[@]}" -I"$ROOT/tests/mock" main.c "${audio_src[@]}" "${objects[@]}" -lm -lz -o "$TMP/console"
cc "${flags[@]}" "${vm_flags[@]}" -I"$ROOT/tests/mock" "$ROOT/tests/test_audio.c" "${audio_src[@]}" "${objects[@]}" -lm -lz -o "$TMP/audio"
cd "$TMP"
"$TMP/audio"
inputs=()
if (( $# )); then inputs+=("switch/lunaria-probe/apple/lib/arm64-v8a/libc++_shared.so"); fi
python3 "$ROOT/tests/test_image.py" "$TMP/image" "${inputs[@]}"
if (( $# )); then
    mv switch/lunaria-probe/apple "$TMP/loose"
    python3 "$ROOT/minimal.py" "$original" switch/lunaria-probe/apple
fi
"$TMP/vm" --startup > "$TMP/log"
grep -E '^(manifest_package|launcher_class|launcher_found|launcher_oncreate_found|package_mode|jni_registered_roundtrip|elf_steps|jni_arm64_dalvik|dex_execute|dex_native|java_load_library|native_inventory_valid|native_inventory_invalid|native_inventory_requires_platform)=' "$TMP/log" || true
grep -q "^jni_registered_roundtrip=pass$" "$TMP/log"
grep -q "^elf_steps=3$" "$TMP/log"
grep -q "^jni_arm64_dalvik=pass$" "$TMP/log"
grep -q '^java_load_library=pass$' "$TMP/log"
if (( $# )); then
    if grep -qx 'package_mode=apk_7_1_0' "$TMP/log"; then
        version=1635; dex_count=5; constructors=7; detail=qe8; origin='vk1.e(I)V'
        grep -qx 'support_11_resolved=33' "$TMP/log"
        grep -qx 'support_14_resolved=633' "$TMP/log"
    else
        grep -qx 'package_mode=apk_7_0_3' "$TMP/log"
        version=1626; dex_count=4; constructors=6; detail=R8/b; origin='H1/a.n(I)V'
    fi
    grep -Fxq "apple_dex_count=$dex_count" "$TMP/log"
    grep -q "^launcher_class=com/apple/android/music/common/MainActivity$" "$TMP/log"
    grep -q "^launcher_oncreate_found=yes$" "$TMP/log"
    grep -q "^window_presented=no$" "$TMP/log"
    grep -qx "window_views=0" "$TMP/log"
    grep -qx "window_content=no" "$TMP/log"
    grep -qx "window_rendered=no" "$TMP/log"
    grep -qx "app_directories=ready" "$TMP/log"
    grep -q "^native_inventory_valid=25$" "$TMP/log"
    grep -q '^apple_application_found=pass$' "$TMP/log"
    grep -q '^native_inventory=complete$' "$TMP/log"
    grep -q '^native_inventory_invalid=0$' "$TMP/log"
    grep -q '^ndk_stage=relocated$' "$TMP/log"
    grep -q '^ndk_import_test=pass$' "$TMP/log"
    grep -q '^ndk_native_host_execution=no$' "$TMP/log"
    grep -q '^load_library_request=c++_shared result=initialized_cxx$' "$TMP/log"
    grep -q '^ndk_completed=3$' "$TMP/log"
    grep -q '^ndk_missing_symbols=0$' "$TMP/log"
    grep -q '^xml_strlen=pass$' "$TMP/log"
    grep -q '^support_2_completed=2$' "$TMP/log"
    grep -q '^support_3_completed=3$' "$TMP/log"
    grep -q '^support_4_completed=2$' "$TMP/log"
    grep -q '^support_5_completed=3$' "$TMP/log"
    grep -q '^support_6_completed=3$' "$TMP/log"
    grep -q '^support_7_completed=9$' "$TMP/log"
    for i in 8 9 10 12 15 16; do
        grep -Eq "^support_${i}_jni_onload=returned version=0x10006 steps=[1-9][0-9]*$" "$TMP/log"
    done
    for i in 8 9 10 11 12 13 14 15 16; do
        grep -q "^support_${i}_missing=0$" "$TMP/log"
    done
    grep -q '^elf_dependency=libFPDIFor3P.so result=initialized$' "$TMP/log"
    grep -q '^apple_transitive_loaded=1$' "$TMP/log"
    grep -q '^support_12_completed=2$' "$TMP/log"
    grep -q '^support_12_resolved=94$' "$TMP/log"
    grep -q '^preferences_open=volatile$' "$TMP/log"
    grep -q '^guest_open=missing thread=worker$' "$TMP/log"
    grep -q '^support_13_completed=2$' "$TMP/log"
    grep -q '^support_14_completed=75$' "$TMP/log"
    grep -Fxq "support_15_completed=$constructors" "$TMP/log"
    grep -q '^apple_loads_returned=18$' "$TMP/log"
    grep -q '^apple_elf_inspected=17$' "$TMP/log"
    grep -q '^apple_elf_missing=0$' "$TMP/log"
    for lib in CoreADI CoreFP CoreLSKD daapkit medialibrarycore androidappmusic storeapi AMSKit; do
        grep -q "^load_library_request=$lib result=initialized_support$" "$TMP/log"
    done
    grep -q '^application_class_init=returned$' "$TMP/log"
    grep -Fqx 'lifecycle=com/apple/android/music/AppleMusicApplication.<init>()V result=returned' "$TMP/log"
    grep -q '^apple_oncreate_called=yes$' "$TMP/log"
    grep -Fqx 'lifecycle=com/apple/android/music/AppleMusicApplication.onCreate()V result=blocked' "$TMP/log"
    grep -q '^apple_startup=blocked_application_oncreate$' "$TMP/log"
    grep -q '^support_16_completed=2$' "$TMP/log"
    grep -q '^support_16_resolved=374$' "$TMP/log"
    grep -Fxq "package_version_code=$version" "$TMP/log"
    grep -q '^apple_external_unhandled=0$' "$TMP/log"
    grep -Fqx 'dex_jni=com/apple/android/music/foothill/javanative/ADIInterface$Companion.ADISetProvisioningPath result=returned' "$TMP/log"
    # This profile is a regression checkpoint. Changes require inspection, never
    # turn a different exception (or a real launch) into a passing old baseline.
    grep -Fqx 'dex_jni_path=directory' "$TMP/log"
    grep -Fqx 'guest_link=opens:3 missing:0 symbols:9 unresolved:0 closes:0' "$TMP/log"
    grep -qx 'jni_completed=16' "$TMP/log"
    diff <(sed -n 's/^native_enter=//p' "$TMP/log") <(sed -n 's/^dex_jni=\(.*\) result=returned$/\1/p' "$TMP/log")
    [[ $(grep -c '^dex_jni=.* result=returned$' "$TMP/log") == 16 ]]
    [[ $(grep -c '^dex_jni_steps=[1-9][0-9]*$' "$TMP/log") == 16 ]]
    [[ $(grep -c '^dex_jni_status=0$' "$TMP/log") == 10 ]]
    [[ $(grep -c '^dex_jni_status=' "$TMP/log") == 11 ]]
    if grep -Eq '^(ndk_stop_offset|ndk_step_limit|ndk_import_failed|jni_unimplemented_slot|unimplemented_external)=|^dex_jni=.* result=blocked' "$TMP/log"; then
        echo 'Unexpected native or JVM stop' >&2
        exit 1
    fi
    grep -Fqx 'dex_jni=org/bytedeco/javacpp/IntPointer.put result=returned' "$TMP/log"
    grep -Fqx 'dex_jni=com/apple/android/music/foothill/javanative/FootHillPublic$Companion.FairPlayInitContext result=returned' "$TMP/log"
    [[ $(grep '^dex_jni_status=' "$TMP/log" | tail -1) == dex_jni_status=-42032 ]]
    echo 'PASS 16 returned JNI calls. Launch still blocked at FairPlayInitContext (-42032).'
    grep -Fqx "apple_detail=$detail" "$TMP/log"
    grep -Fqx "guest_exception_at=$origin" "$TMP/log"
    grep -q '^apple_created=no$' "$TMP/log"
    grep -q '^launcher_oncreate_called=no$' "$TMP/log"
    grep -q '^launcher_created=no$' "$TMP/log"
    echo 'PASS 18 load requests, 17 direct libraries and one transitive library, Application class initialization and constructor. Application.onCreate entered, still blocked.'
else
    grep -q '^apple_startup=skip_missing_dex$' "$TMP/log"
fi
grep -E '^(native_enter|jni_completed|guest_link|dex_jni|guest_exception_at|package_version_code|elf_dependency|guest_open|preferences_open|worker_queued|application_class_init|unimplemented_external|lifecycle=|launcher_|app_directories|window_|ndk_|support_|xml_|apple_|load_library_request=)' "$TMP/log" | grep -Ev '^(ndk|support|xml)_(import|call)='
"$TMP/console" > "$TMP/mock-screen" 2> "$TMP/mock-errors" || { cat "$TMP/mock-errors"; exit 1; }
log=switch/lunaria-probe/probe.log
grep -qx "boot_worker=joined" "$log"
grep -qx "boot_cancelled=no" "$log"
if (( $# )); then
    grep -qx "boot_final_loads=18" "$log"
    grep -qx "boot_final_jni=16" "$log"
    total=$(awk -F= '/^dex_jni_steps=/{sum+=$2} END{print sum+0}' "$log")
    grep -qx "boot_jni_steps=$total" "$log"
    grep -q 'Libraries 18  JNI 16  ARM64 steps in JNI ' "$TMP/mock-screen"
    grep -q 'JNI FairPlayInitContext returned -42032' "$TMP/mock-screen"
fi
if (( $# )); then grep -q "^icon_frame=pass side=96$" "$log"; fi
for field in jni_registered_roundtrip nro_entry thread dex_parser dex_execute dex_native bionic_selftest java_load_library controller_a; do
    grep -q "^${field}=pass$" "$log"
done
# Per-call step counts vary with the VM-local profile. Compare ordered outcomes.
diff <(grep -E '^(native_enter|jni_completed|guest_link|dex_jni(=|_status=|_path=)|guest_exception_at|package_version_code|application_class_init|lifecycle=|launcher_|app_directories|window_|jni_arm64_dalvik|loader_missing|ndk_|apple_|xml_|support_|load_library_request=)' "$TMP/log") <(grep -E '^(native_enter|jni_completed|guest_link|dex_jni(=|_status=|_path=)|guest_exception_at|package_version_code|application_class_init|lifecycle=|launcher_|app_directories|window_|jni_arm64_dalvik|loader_missing|ndk_|apple_|xml_|support_|load_library_request=)' "$log")
grep '^pcm_' "$log"
grep -q '^pcm_result=drained$' "$log"
grep -q '^pcm_result=cancelled$' "$log"
grep -q '^pcm_output_frames=144000$' "$log"
grep -q '^pcm_transport=pause$' "$log"
grep -q '^pcm_transport=resume$' "$log"
echo 'PASS simulated main loop, controller and log consistency'
echo 'PASS host compatibility tests. No console, Apple login or streaming test.'
