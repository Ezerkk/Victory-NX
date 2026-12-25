#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Makes a program that runs, from what recomp.py wrote: FOLDER/NAME.nro for the Switch and FOLDER/NAME.exe for this PC.
#
# build.sh FOLDER NAME      NAME: the one given to recomp.py with --name
#
# PC_ONLY=1 or SWITCH_ONLY=1 leave the other one out. What comes out has the translated program inside: it belongs to who
# owns the program and must never be published.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
if [[ $# != 2 || ! -f ${1:-}/table.c || ! -f ${1:-}/image.bin ]]; then echo "uso: build.sh PASTA NOME (a pasta que o recomp.py escreveu)"; exit 2; fi
folder=$1 name=$2
source boot/sources.sh
cores=$(nproc)
JOBS=${JOBS:-$((cores > 3 ? cores * 2 / 3 : 1))}

pc() {
    command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
    local objects=$folder/pc source object pids=() list=() bad=0
    mkdir -p "$objects"
    TMP=$(cygpath -m "$PWD/$objects" 2>/dev/null || echo "$PWD/$objects"); export TMP TEMP=$TMP TMPDIR=$TMP
    local flags=(-std=gnu11 -O2 -mavx -Wall -Wextra -Werror)
    if grep -q X64_WATCH "$folder"/*functions.h; then flags+=(-DX64_WATCH); fi # recomp.py --watch
    local translated=(-fwrapv -fno-strict-aliasing -ffp-contract=off -fno-math-errno -fno-delete-null-pointer-checks
                      -w -Irecomp/runtime -I"$folder") # recomp/compile.sh is the one that looks at the warnings
    # With the translator of shaders, if it can be built: MEDIR uses it
    local linker=(clang) shaders=()
    if bash shaders/build.sh --check; then
        bash shaders/build.sh pc
        linker=(clang++ out/shaders/pc/libshaders.a) shaders=(-DSHADERS -Ishaders)
    fi
    if [[ ${FILMS:-} != "$(cat "$objects/films.txt" 2>/dev/null)" ]]; then rm -f "$objects"/{film,movie}.o; echo "${FILMS:-}" > "$objects/films.txt"; fi
    if [[ ${shaders[*]} != "$(cat "$objects/shaders.txt" 2>/dev/null)" ]]; then rm -f "$objects/census.o"; echo "${shaders[*]}" > "$objects/shaders.txt"; fi
    one() { # source, flags
        object=$objects/$(basename "${1%.c}").o
        list+=("$object")
        if [[ -f $object && $object -nt $1 && -z $(find "$folder"/*.h recomp/runtime boot src "$core/src" -name '*.[hi]*' -newer "$object" -print -quit) ]]; then return; fi
        while (($(jobs -rp | wc -l) >= JOBS)); do wait -n || bad=1; done
        rm -f "$object"
        clang "${flags[@]}" "${@:2}" -c "$1" -o "$object" &
    }
    for source in "$folder"/*.c recomp/runtime/*.c; do one "$source" "${translated[@]}"; done
    for source in "${boot_sources[@]}"; do one "$source" "${boot_flags[@]}" "${films_flags[@]}" "${shaders[@]}"; done
    one boot/pc.c "${boot_flags[@]}" "-DGAME_IMAGE=${name}_image"
    for source in "${core_sources[@]}" "$core/src/compat_win.c"; do one "$source" "${core_flags[@]}"; done
    wait
    for object in "${list[@]}"; do [[ -f $object ]] || { echo "não compilou: $(basename "$object")"; bad=1; }; done
    [[ $bad == 0 ]] || exit 1
    "${linker[0]}" -static -o "$folder/$name.exe" "${list[@]}" "${linker[@]:1}" "${films_libraries[@]}" -lm -pthread -lbcrypt -lws2_32
    echo "PC: $folder/$name.exe"
}

[[ -n ${SWITCH_ONLY:-} ]] || pc
[[ -n ${PC_ONLY:-} ]] || bash boot/switch/build.sh "$folder" "$name"
