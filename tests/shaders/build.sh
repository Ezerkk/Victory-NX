#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The shaders of shaders.s, from the PS4's code to the Switch's: out/shaders/test/NAME.glsl and NAME.dksh. Needs clang
# (its assembler knows the PS4's video card), devkitPro's uam and what shaders/uam/build.sh needs.
#
# build.sh --check: is all that here?
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
if [[ ${1:-} == --check ]]; then
    command -v clang >/dev/null && clang -print-targets | grep -q amdgcn &&
        bash shaders/uam/build.sh --check
    exit
fi
bash shaders/build.sh pc & translator=$!
bash shaders/uam/build.sh pc
wait "$translator"
out=out/shaders/test
mkdir -p "$out"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP
clang -target amdgcn--amdhsa -mcpu=bonaire -c tests/shaders/shaders.s -o "$out/shaders.o"
llvm-objcopy -O binary -j .text "$out/shaders.o" "$out/shaders.bin"
flags=(-std=gnu23 -O2 -Wall -Wextra -Werror -Ishaders)
clang "${flags[@]}" --embed-dir="$out" -c tests/shaders/test_shaders.c -o "$out/test_shaders.o"
clang "${flags[@]}" -c tests/shaders/pc.c -o "$out/pc.o"
clang++ -static -o "$out/pc.exe" "$out/pc.o" "$out/test_shaders.o" out/shaders/pc/libshaders.a out/uam/pc/libuam.a
clang++ -std=c++20 -O2 -Wall -Wextra -Werror -Ishaders -Ivideo -c tests/shaders/test_corners.cpp -o "$out/test_corners.o"
clang++ -static -o "$out/corners.exe" "$out/test_corners.o" "$out/test_shaders.o" out/shaders/pc/libshaders.a out/uam/pc/libuam.a
timeout 60 "$out/corners.exe"
clang "${flags[@]}" -c tests/shaders/test_position.c -o "$out/test_position.o"
clang++ -static -o "$out/position.exe" "$out/test_position.o" "$out/test_shaders.o" out/shaders/pc/libshaders.a out/uam/pc/libuam.a
timeout 60 "$out/position.exe"
clang "${flags[@]}" -c tests/shaders/test_saved.c -o "$out/test_saved.o"
clang++ -static -o "$out/saved.exe" "$out/test_saved.o" "$out/test_shaders.o" out/shaders/pc/libshaders.a out/uam/pc/libuam.a
timeout 60 "$out/saved.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ishaders tests/shaders/test_constants.cpp -o "$out/constants.exe"
timeout 60 "$out/constants.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ishaders tests/shaders/test_bounds.cpp -o "$out/bounds.exe"
timeout 60 "$out/bounds.exe"
rm -f "$out"/*.glsl "$out"/*.dksh
"$out/pc.exe" "$out"
echo "shaders: $(ls "$out"/*.dksh | wc -l) traduzidos do PS4 para o Switch"
