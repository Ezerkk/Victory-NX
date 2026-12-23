#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Do all the shaders that MEDIR left in a folder still compile for the Switch with shaders/constants.h, and how much smaller
# are they? The folder is only read: both compilations are in OUTPUT/antes and OUTPUT/depois.
#
# convert.sh FOLDER OUTPUT
set -euo pipefail
from=$(cd -- "${1:?a pasta que MEDIR escreveu}" && pwd) out=${2:?a pasta para o resultado}
mkdir -p "$out/antes" "$out/depois"; out=$(cd -- "$out" && pwd)
cd -- "$(dirname -- "$0")/.."
command -v clang++ >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
TMP=$(cygpath -m "$out" 2>/dev/null || echo "$out"); export TMP TEMP=$TMP TMPDIR=$TMP
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ishaders shaders/convert.cpp -o "$out/convert.exe"
find "$from" -maxdepth 1 \( -name 'vs-*.glsl' -o -name 'ps-*.glsl' \) -exec cp {} "$out/antes/" \;
"$out/convert.exe" "$out/antes" "$out/depois"
status=0
for folder in antes depois; do
    echo "== $folder"
    bash shaders/compile.sh "$out/$folder" || status=1
    for stage in vs ps; do
        find "$out/$folder" -name "$stage-*.dksh" -printf '%s\n' | awk -v s="$stage" '{ n++; t += $1 } END { printf "%s: %d módulos, %d bytes\n", s, n, t }'
    done
done
exit $status
