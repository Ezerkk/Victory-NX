#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The frame generator, limitlessNX (external/limitlessnx, MIT), for the Switch: out/frames/libframes.a. Only what changed.
#
# build.sh
# build.sh --pack LOSSLESS.DLL     out/frames/limitlessnx-network.pack, which goes to the card, in switch/victory-nx.
#                                  It is made of your own copy of Lossless Scaling: do not share it.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
PY=${PYTHON:-python}
from=external/limitlessnx out=out/frames
mkdir -p "$out"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP PYTHONDONTWRITEBYTECODE=1 PYTHONIOENCODING=utf-8
command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
bash shaders/uam/build.sh pc > /dev/null
uam=$out/uam.exe
if [[ ! $uam -nt out/uam/pc/libuam.a || ! $uam -nt video/frames/uam.c ]]; then
    clang -std=c23 -O2 -Wall -Wextra -Werror -c video/frames/uam.c -o "$out/uam.o"
    clang++ -static -o "$uam" "$out/uam.o" out/uam/pc/libuam.a
fi
if [[ ${1:-} == --pack ]]; then exec "$PY" video/frames/pack.py "${2:?a Lossless.dll}" "$uam" "$out/limitlessnx-network.pack"; fi

if [[ $out/libframes.a -nt $uam && $out/libframes.a -nt video/frames/build.sh && -z $(find "$from" -newer "$out/libframes.a" -type f) ]]; then exit; fi
names=()
for glsl in "$from"/src/shaders/*.comp.glsl; do
    name=$(basename "$glsl" .comp.glsl)
    "$uam" -s comp -o "$out/$name.dksh" "$glsl"
    names+=("$out/$name.dksh")
done
"$PY" "$from/tools/embed_shaders.py" --files "${names[@]}" --out-cpp "$out/limitless_shader_blobs.cpp" --out-hpp "$out/limitless_shader_blobs.hpp"
"$PY" "$from/tools/lsfg_convert/abi.py" --header "$out/limitless_network_abi.h"
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
source switch/flags.sh
for source in "$from/src/fg.cpp" "$out/limitless_shader_blobs.cpp"; do
    "${cc%gcc}g++" -std=gnu++20 -O2 -g -Wall -fno-exceptions -fno-rtti -ffunction-sections "${arch[@]}" -D__SWITCH__ -I"$DEVKITPRO/libnx/include" \
        -I"$from/include" -I"$out" -c "$source" -o "$out/$(basename "${source%.cpp}").o"
done
rm -f "$out/libframes.a"
"${cc%gcc}ar" rcs "$out/libframes.a" "$out/fg.o" "$out/limitless_shader_blobs.o"
echo "gerador de quadros: ${#names[@]} shaders e a biblioteca prontos"
