#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds out/switch/victory-nx.nro. Needs devkitPro with devkitA64, libnx, deko3d and uam, and what tests/recomp/build.sh needs.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
source switch/flags.sh
out=out/switch
bash tests/recomp/build.sh # the translated programs, and the answers of this PC's CPU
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
for source in switch/*.c switch/*.S src/*.c; do compile "$source" "$(basename "${source%.*}")"; done
for test in event_flag offline imports; do compile "tests/test_$test.c" "test_$test" "-Dmain=test_$test"; done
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
for test in recomp order ps4; do compile "tests/recomp/test_$test.c" "test_$test" "${translated[@]}" "-Dmain=test_$test"; done
for pid in "${pids[@]}"; do wait "$pid"; done
# libdeko3dd checks how the API is used and stops with a message; the release library does not.
# The wrap puts demand_entry.S before libnx's exception entry.
"$cc" -specs="$DEVKITPRO/libnx/switch.specs" -Wl,--wrap=__libnx_exception_entry -g "${arch[@]}" "${objects[@]}" -L"$DEVKITPRO/libnx/lib" \
    -ldeko3dd -lnx -lm -o "$out/victory-nx.elf"
version=$(git describe --always --dirty 2>/dev/null || echo dev)
"$DKP/tools/bin/nacptool" --create "Victory-Nx" "Ezerkk" "$version" "$out/victory-nx.nacp"
"$DKP/tools/bin/elf2nro" "$out/victory-nx.elf" "$out/victory-nx.nro" --icon="$DEVKITPRO/libnx/default_icon.jpg" \
    --nacp="$out/victory-nx.nacp" --romfsdir="$out/romfs"
ls -l "$out/victory-nx.nro"
