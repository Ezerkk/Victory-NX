#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Do the optimizations of the shader compiler keep the answers (same.c)? On the PC, with the shaders of this folder.
# build.sh [FOLDER]    also with the .glsl that are there. Only numbers are said of them.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
bash shaders/uam/build.sh pc > /dev/null
out=out/uam/test
mkdir -p "$out"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP
clang -std=c23 -O2 -ffp-contract=off -Wall -Wextra -Werror -c tests/uam/same.c -o "$out/same.o"
clang++ -static -o "$out/same.exe" "$out/same.o" out/uam/pc/libuam.a
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo -Ishaders tests/video/test_filter.cpp out/uam/pc/libuam.a -o "$out/filter.exe"
timeout 60 "$out/filter.exe"
printf '%s\n' tests/uam/*.glsl > "$out/ours.txt"
seq -f '#%g' 1 400 >> "$out/ours.txt"
split -n r/4 "$out/ours.txt" "$out/ours."
pids=()
for part in "$out"/ours.a?; do "$out/same.exe" "$part" 300 > "$part.said" & pids+=($!); done
good=1
for pid in "${pids[@]}"; do wait "$pid" || good=0; done
((good)) || { cat "$out"/ours.a?.said; exit 1; }
awk '{shaders += $7; answers += $8} END {print "compilador de shaders: " shaders " shaders com e sem as otimizações, " answers " respostas iguais"}' "$out"/ours.a?.said
echo tests/uam/ps-inputs.glsl > "$out/one.txt"
! "$out/same.exe" "$out/one.txt" 2000 tests/uam/ps-wrong.txt > /dev/null || { echo "a diferença de propósito não foi vista"; exit 1; }
[[ -n ${1:-} ]] || exit 0
find "$1" -name '*.glsl' | sort > "$out/all.txt"
split -n r/6 "$out/all.txt" "$out/part."
for part in "$out"/part.??; do "$out/same.exe" "$part" 64 > "$part.said" & done
wait
cat "$out"/part.??.said
