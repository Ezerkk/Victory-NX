#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# FOLDER/NAME.nro, for boot/build.sh. The translated code is compiled by recomp/compile.sh, which only does what changed.
# While the program loads there is a drawing on the screen (boot/opening.h). OPENING=0: the text of the program instead.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
folder=$1 name=$2
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
source switch/flags.sh
bash switch/check_deko3d.sh "$DKP/libnx/lib/libdeko3d.a"
source switch/version.sh
[[ -z ${LDAR:-} ]] || version+=" ldar" # recomp/compile.sh
source boot/sources.sh
bash recomp/compile.sh "$folder" "$name"
bash shaders/build.sh switch
bash shaders/uam/build.sh switch
bash video/frames/build.sh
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
compile boot/switch/main.c "${translated[@]}" "${boot_flags[@]}" "${drawing[@]}" "-DGAME_IMAGE=${name}_image" "-DVERSION=\"$version\"" "-DNUMBER=\"$number\"" "-DOPENING=${OPENING:-1}"
for source in switch/{demand,demand_switch,page}.c switch/demand_entry.S; do compile "$source"; done
for pid in "${pids[@]}"; do wait "$pid"; done
for source in "$folder"/*.c recomp/runtime/*.c; do objects+=("$folder/obj/$(basename "${source%.c}").o"); done
printf '%s\n' "${objects[@]}" > "$out/objects.txt" # a game has too many for one command line
# The functions that work the most go together: they are spread among tens of megabytes, and the processor only remembers where a
# few of the pages with them are. Nothing else changes in them. Which ones: what a perfil.txt of the console, in FOLDER, says, or
# out/do-jogo/juntas.txt, that was made from one and is not in the repository. Without any of them, they stay where they are.
near=() known=out/do-jogo/juntas.txt
if [[ -f $folder/perfil.txt || ( $name == jogo && -f $known ) ]]; then
    { echo '.text : { KEEP (*(.crt0))' # the program starts at the first byte
      if [[ ! -f $folder/perfil.txt ]]; then sed -n "s/^[0-9a-f]\+$/*(.text.${name}_f_&)/p" "$known"; else awk -v name="$name" '$1 == "traduzido" { t = $5; for (i = 6; i <= NF; ++i) t = t " " $i; if (!(t in n)) { n[t] = ++many }
                                               if (!($2 in seen)) { seen[$2] = 1; print n[t], ++k, "*(.text." name "_f_" substr($2, 3) ")" } }' "$folder/perfil.txt" |
          sort -n -k1,1 -k2,2 | cut -d' ' -f3-; fi
      echo '}'; } > "$out/near.txt"
    near=(-Wl,--section-ordering-file="$out/near.txt")
    echo "juntas: $(($(wc -l < "$out/near.txt") - 2)) funções"
fi
# libdeko3d does not check how the API is used, thousands of times in a frame: switch/build.sh has the one that does.
"$cc" -specs="$DEVKITPRO/libnx/switch.specs" -Wl,--wrap=__libnx_exception_entry -Wl,--gc-sections "${near[@]}" "${arch[@]}" "@$out/objects.txt" \
    out/shaders/switch/libshaders.a out/frames/libframes.a out/uam/switch/libuam.a -L"$DEVKITPRO/libnx/lib" "${switch_films_libraries[@]}" -ldeko3d -lnx -lstdc++ -lm -o "$out/$name.elf"
start=$("$DKP/devkitA64/bin/aarch64-none-elf-nm" "$out/$name.elf" | awk '$3 == "_start" { print $1 }')
[[ $start =~ ^0+$ ]] || { echo "o programa não começa no primeiro byte: $start"; exit 1; }
cp "$folder/image.bin" "$out/romfs/image.bin"
title="Victory-Nx"; [[ $name == jogo ]] || title+=": $name"
"$DKP/tools/bin/nacptool" --create "$title" "Ezerkk" "$number" "$out/$name.nacp"
"$DKP/tools/bin/elf2nro" "$out/$name.elf" "$folder/$name.nro" --icon=docs/imagens/icone.jpg --nacp="$out/$name.nacp" --romfsdir="$out/romfs"
echo "Switch: $folder/$name.nro ($(stat -c %s "$folder/$name.nro") bytes)"
