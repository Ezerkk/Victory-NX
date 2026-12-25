#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Programs made at random, on the CPU and translated, and once more with each register compared at each instruction. Called
# by build.sh: between.sh FOLDER [SEED]
set -euo pipefail
out=$1
"${PYTHON:-python}" tests/recomp/make_between.py "$out" "${@:2}"
for how in between between_watched; do
    flags=(-std=gnu11 -O1 -mavx -fwrapv -fno-strict-aliasing -fno-delete-null-pointer-checks -w -Irecomp/runtime -I"$out" -I"$out/$how")
    [[ $how == between ]] || flags+=(-DX64_WATCH)
    rm -rf "$out/$how/obj"
    mkdir -p "$out/$how/obj"
    printf '%s\n' "$out/$how"/*.c recomp/runtime/*.c tests/recomp/test_between.c |
        xargs -P 4 -I{} bash -c 'clang "${@:3}" -c "$1" -o "$2/$(basename "${1%.c}").o"' _ {} "$out/$how/obj" "${flags[@]}"
    clang -o "$out/$how/test.exe" "$out/$how"/obj/*.o -lm -pthread
    "./$out/$how/test.exe" "$out/$how/image.bin" 2> "$out/$how/watch.txt"
    if grep -v guardando "$out/$how/watch.txt"; then echo "registradores que chegam errados"; exit 1; fi
done
