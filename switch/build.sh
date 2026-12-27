#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds out/switch/victory-nx.nro. Needs devkitPro with devkitA64, libnx, deko3d and uam, and what tests/recomp/build.sh needs.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
source switch/flags.sh
bash switch/check_deko3d.sh "$DKP/libnx/lib/libdeko3dd.a"
version=$(git describe --always --dirty 2>/dev/null || echo dev)
out=out/switch
source boot/sources.sh
bash tests/recomp/build.sh & recomp=$! # the translated programs, and the answers of this PC's CPU
bash tests/boot/build.sh # the one that uses the system
wait "$recomp"
bash tests/shaders/build.sh
bash tests/film/build.sh --make
bash shaders/build.sh switch & translator=$!
bash shaders/uam/build.sh switch
bash video/frames/build.sh
wait "$translator"
mkdir -p "$out/obj" "$out/romfs/shaders"
# Compilers outside MSYS2 cannot use its /tmp.
TMP=$(cygpath -m "$PWD/$out/obj" 2>/dev/null || echo "$PWD/$out/obj"); export TMP TEMP=$TMP TMPDIR=$TMP
for shader in switch/shaders/*.glsl; do
    name=$(basename "$shader" .glsl)
    case $name in *_vsh) stage=vert;; *_fsh) stage=frag;; esac
    "$DKP/tools/bin/uam" -s "$stage" -o "$out/romfs/shaders/$name.dksh" "$shader"
done
objects=() pids=()
compile() { # source, name, more flags
    "$cc" "${flags[@]}" "${@:3}" -c "$1" -o "$out/obj/$2.o" & pids+=($!)
    objects+=("$out/obj/$2.o")
}
for source in switch/*.c switch/*.S; do compile "$source" "$(basename "${source%.*}")" -Ishaders -Ivideo -Iexternal/limitlessnx/include --embed-dir=out/shaders/test "-DVERSION=\"$version\""; done
compile tests/shaders/test_shaders.c test_shaders -Ishaders --embed-dir=out/shaders/test
for test in event_flag offline imports sync; do compile "tests/test_$test.c" "test_$test" "-Dmain=test_$test"; done
translated+=(-Itests/recomp -Iout/recomp --embed-dir=out/recomp)
for source in out/recomp/cases*.c out/recomp/{programs,ps4}/*.c; do
    folder=$(dirname "$source")
    compile "$source" "$(basename "$folder")_$(basename "${source%.c}")" "${translated[@]}" "${generated[@]}" -I"$folder"
done
for source in recomp/runtime/*.c tests/recomp/ps4_{program,module}.c; do compile "$source" "$(basename "${source%.c}")" "${translated[@]}"; done
compile tests/recomp/runner.c runner "${translated[@]}" -Iout/recomp/programs
for source in out/recomp/unordered_*.c; do
    compile "$source" "$(basename "${source%.c}")" "${translated[@]}" "${generated[@]}" -DX64_UNORDERED
done
for test in recomp order ps4; do compile "tests/recomp/test_$test.c" "test_$test" "${translated[@]}" "${switch_flags[@]}" "-Dmain=test_$test"; done
# The system around the program of tests/boot
for source in "${core_sources[@]}"; do compile "$source" "core_$(basename "${source%.c}")" "${switch_core_flags[@]}"; done
for source in "${boot_sources[@]}" "${switch_sources[@]}"; do
    compile "$source" "boot_$(basename "${source%.c}")" "${translated[@]}" "${boot_flags[@]}" "${switch_films_flags[@]}" "${switch_flags[@]}" -Dx64_trap=boot_trap
done
for source in out/boot/game/*.c; do compile "$source" "game_$(basename "${source%.c}")" "${translated[@]}" "${generated[@]}" -Iout/boot/game; done
compile tests/test_film.c test_film "${switch_films_flags[@]}" --embed-dir=out
compile tests/boot/test_boot.c test_boot "${translated[@]}" "${switch_flags[@]}" --embed-dir=out
for pid in "${pids[@]}"; do wait "$pid"; done
# libdeko3dd checks how the API is used and stops with a message; the release library does not.
# The wrap puts demand_entry.S before libnx's exception entry.
"$cc" -specs="$DEVKITPRO/libnx/switch.specs" -Wl,--wrap=__libnx_exception_entry -g "${arch[@]}" "${objects[@]}" -L"$DEVKITPRO/libnx/lib" \
    out/frames/libframes.a out/shaders/switch/libshaders.a out/uam/switch/libuam.a "${switch_films_libraries[@]}" -ldeko3dd -lnx -lstdc++ -lm -o "$out/victory-nx.elf"
"$DKP/tools/bin/nacptool" --create "Victory-Nx" "Ezerkk" "$version" "$out/victory-nx.nacp"
"$DKP/tools/bin/elf2nro" "$out/victory-nx.elf" "$out/victory-nx.nro" --icon="$DEVKITPRO/libnx/default_icon.jpg" \
    --nacp="$out/victory-nx.nacp" --romfsdir="$out/romfs"
ls -l "$out/victory-nx.nro"
