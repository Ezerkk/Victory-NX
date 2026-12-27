#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What video/ does without a video card, on this PC. Needs what shaders/build.sh needs.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
bash shaders/build.sh pc
out=out/video
mkdir -p "$out"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP
clang -std=gnu23 -O2 -Wall -Wextra -Werror -c tests/video/test_textures.c -o "$out/test_textures.o"
clang++ -static -o "$out/textures.exe" "$out/test_textures.o" out/shaders/pc/libshaders.a
timeout 60 "$out/textures.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_outputs.cpp -o "$out/outputs.exe"
timeout 60 "$out/outputs.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_indices.cpp -o "$out/indices.exe"
timeout 60 "$out/indices.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_glsl.cpp -o "$out/glsl.exe"
timeout 60 "$out/glsl.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_kept.cpp -o "$out/kept.exe"
timeout 60 "$out/kept.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_looks.cpp -o "$out/looks.exe"
timeout 60 "$out/looks.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_once.cpp -o "$out/once.exe"
timeout 60 "$out/once.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_changes.cpp -o "$out/changes.exe"
timeout 60 "$out/changes.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_trial.cpp -o "$out/trial.exe"
timeout 60 "$out/trial.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_fill.cpp -o "$out/fill.exe"
timeout 60 "$out/fill.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_commands.cpp -o "$out/commands.exe"
timeout 60 "$out/commands.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_fault.cpp -o "$out/fault.exe"
timeout 60 "$out/fault.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_pack.cpp -o "$out/pack.exe"
timeout 60 "$out/pack.exe" "$TMP/test.pack"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_scale.cpp -o "$out/scale.exe"
timeout 60 "$out/scale.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_between.cpp -o "$out/between.exe"
timeout 60 "$out/between.exe"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_dds.cpp -o "$out/dds.exe"
timeout 60 "$out/dds.exe" "$TMP"
for kind in 8888 bc1 bc3; do # the first point has to be red, and the last one blue
    colors=$(ffmpeg -v error -i "$out/$kind.dds" -f rawvideo -pix_fmt rgba - | od -An -v -tx1 | tr -d ' \n')
    [[ ${#colors} == 256 && ${colors:0:8} == ff0000ff && ${colors: -8} == 0000ffff ]] || { echo "textura guardada ($kind): $colors"; exit 1; }
done
echo "texturas guardadas: ok"
clang++ -std=c++20 -O2 -static -Wall -Wextra -Werror -Ivideo tests/video/test_buttons.cpp -o "$out/buttons.exe"
timeout 60 "$out/buttons.exe"
