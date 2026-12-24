#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# FOLDER/NAME.nro, for boot/build.sh. The translated code is compiled by recomp/compile.sh, which only does what changed.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
folder=$1 name=$2
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
source switch/flags.sh
bash switch/check_deko3d.sh "$DKP/libnx/lib/libdeko3d.a"
version=$(git describe --always --dirty 2>/dev/null || echo dev)
[[ -z ${LDAR:-} ]] || version+="-ldar" # recomp/compile.sh
source boot/sources.sh
bash recomp/compile.sh "$folder" "$name"
bash shaders/build.sh switch
bash shaders/uam/build.sh switch
out=$folder/switch
mkdir -p "$out/romfs"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP
objects=() pids=()
compile() { # source, more flags
    local object=$out/$(basename "${1%.*}").o
    "$cc" "${flags[@]}" "${@:2}" -c "$1" -o "$object" & pids+=($!)
    objects+=("$object")
}
for source in "${core_sources[@]}"; do compile "$source" "${switch_core_flags[@]}"; done
drawing=(-DDRAWING -Ivideo -Ishaders "${switch_films_flags[@]}")
for source in "${boot_sources[@]}" "${switch_sources[@]}" boot/switch/drawing.c; do compile "$source" "${translated[@]}" "${boot_flags[@]}" "${switch_flags[@]}" "${drawing[@]}"; done
compile boot/switch/main.c "${translated[@]}" "${boot_flags[@]}" "${drawing[@]}" "-DGAME_IMAGE=${name}_image" "-DVERSION=\"$version\""
for source in switch/{demand,demand_switch,page}.c switch/demand_entry.S; do compile "$source"; done
for pid in "${pids[@]}"; do wait "$pid"; done
for source in "$folder"/*.c recomp/runtime/*.c; do objects+=("$folder/obj/$(basename "${source%.c}").o"); done
printf '%s\n' "${objects[@]}" > "$out/objects.txt" # a game has too many for one command line
# libdeko3d does not check how the API is used, thousands of times in a frame: switch/build.sh has the one that does.
"$cc" -specs="$DEVKITPRO/libnx/switch.specs" -Wl,--wrap=__libnx_exception_entry -Wl,--gc-sections "${arch[@]}" "@$out/objects.txt" \
    out/shaders/switch/libshaders.a out/uam/switch/libuam.a -L"$DEVKITPRO/libnx/lib" "${switch_films_libraries[@]}" -ldeko3d -lnx -lstdc++ -lm -o "$out/$name.elf"
cp "$folder/image.bin" "$out/romfs/image.bin"
"$DKP/tools/bin/nacptool" --create "Victory-Nx: $name" "Ezerkk" "$version" "$out/$name.nacp"
"$DKP/tools/bin/elf2nro" "$out/$name.elf" "$folder/$name.nro" --icon="$DEVKITPRO/libnx/default_icon.jpg" --nacp="$out/$name.nacp" --romfsdir="$out/romfs"
echo "Switch: $folder/$name.nro ($(stat -c %s "$folder/$name.nro") bytes)"
