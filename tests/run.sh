#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Unit tests. CC picks the x86-64 compiler; with devkitA64 installed the sources are also compiled for the Switch.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
PY=${PYTHON:-python}
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
# Without a compiler on the PATH, use the x86-64 GCC that comes with devkitPro's MSYS2.
CC=${CC:-$(command -v clang || command -v gcc || echo "$DKP/msys2/usr/bin/gcc")}
cc_path=$(dirname -- "$CC"):$PATH
flags=(-std=c11 -O1 -g -Wall -Wextra -Werror)
mkdir -p out/tests
# Compilers outside MSYS2 cannot use its /tmp.
TMP=$(cygpath -m "$PWD/out/tests" 2>/dev/null || echo "$PWD/out/tests"); export TMP TEMP=$TMP TMPDIR=$TMP
! bash shaders/build.sh --check || bash shaders/build.sh pc # two of the next ones use it
! bash shaders/uam/build.sh --check || bash shaders/uam/build.sh pc # and this one
! bash tests/film/build.sh --check > /dev/null || bash tests/film/build.sh --make # and two of them this
# The slowest one, at the same time as the others
(if bash tests/recomp/build.sh --check; then bash tests/recomp/build.sh; else echo "tradutor: teste pulado"; fi) > out/tests/recomp.txt 2>&1 &
recomp=$!
(if bash tests/recomp/build.sh --check > /dev/null; then bash tests/boot/build.sh; else echo "sistema do jogo: teste pulado"; fi) > out/tests/boot.txt 2>&1 &
boot=$!
(if bash tests/shaders/build.sh --check; then bash tests/shaders/build.sh; else echo "shaders: teste pulado"; fi) > out/tests/shaders.txt 2>&1 &
shaders=$!
(if bash shaders/build.sh --check; then bash tests/video/build.sh; else echo "texturas: teste pulado"; fi) > out/tests/video.txt 2>&1 &
video=$!
(if bash shaders/uam/build.sh --check; then bash tests/uam/build.sh; else echo "compilador de shaders: teste pulado"; fi) > out/tests/uam.txt 2>&1 &
uam=$!
(if bash tests/film/build.sh --check; then bash tests/film/build.sh; else echo "filmes: teste pulado"; fi) > out/tests/film.txt 2>&1 &
film=$!
trap wait EXIT # they must not go on alone when another test fails
"$PY" -I tests/test_check_repo.py
for t in event_flag offline imports; do
    PATH=$cc_path "$CC" "${flags[@]}" -o "out/tests/$t.exe" "tests/test_$t.c" src/*.c -pthread
    PATH=$cc_path timeout 60 "./out/tests/$t.exe"
done
PATH=$cc_path "$CC" "${flags[@]}" -o out/tests/page.exe tests/test_page.c switch/page.c
PATH=$cc_path timeout 60 ./out/tests/page.exe
PATH=$cc_path "$CC" "${flags[@]}" -o out/tests/pages.exe tests/test_pages.c
PATH=$cc_path timeout 60 ./out/tests/pages.exe
PATH=$cc_path "$CC" "${flags[@]}" -o out/tests/memory.exe tests/test_memory.c
PATH=$cc_path timeout 60 ./out/tests/memory.exe
PATH=$cc_path "$CC" "${flags[@]}" -o out/tests/demand.exe tests/test_demand.c switch/demand.c -pthread
PATH=$cc_path timeout 60 ./out/tests/demand.exe
PATH=$cc_path "$CC" "${flags[@]}" -o out/tests/sync.exe tests/test_sync.c boot/sync.c -pthread
PATH=$cc_path timeout 60 ./out/tests/sync.exe
PATH=$cc_path "$CC" "${flags[@]}" -o out/tests/mix.exe tests/test_mix.c boot/mix.c -lm
PATH=$cc_path timeout 60 ./out/tests/mix.exe
echo "isto não é uma DLL" > out/tests/wrong.dll # what the frame generator takes from Lossless Scaling, from any other file
rm -f out/tests/wrong.pack
! PYTHONIOENCODING=utf-8 "$PY" video/frames/pack.py out/tests/wrong.dll nenhum out/tests/wrong.pack 2> out/tests/pack.txt && grep -q "^quadros: " out/tests/pack.txt && [[ ! -f out/tests/wrong.pack ]] ||
    { echo "gerador de quadros: um arquivo errado foi aceito, ou não foi explicado"; cat out/tests/pack.txt; exit 1; }
wait "$boot" || { cat out/tests/boot.txt; exit 1; }
tail -1 out/tests/boot.txt
wait "$film" || { cat out/tests/film.txt; exit 1; }
tail -1 out/tests/film.txt
wait "$shaders" || { cat out/tests/shaders.txt; exit 1; }
tail -1 out/tests/shaders.txt
wait "$uam" || { cat out/tests/uam.txt; exit 1; }
tail -1 out/tests/uam.txt
wait "$video" || { cat out/tests/video.txt; exit 1; }
tail -1 out/tests/video.txt
wait "$recomp" || { cat out/tests/recomp.txt; exit 1; }
cat out/tests/recomp.txt
A64=$DKP/devkitA64/bin/aarch64-none-elf-gcc
if [[ -x $A64 || -x $A64.exe ]]; then
    for s in src/*.c; do
        "$A64" -std=gnu11 -O2 -Wall -Wextra -Werror -march=armv8-a+crc+crypto -mtune=cortex-a57 -fPIE -D__SWITCH__ -isystem "$DKP/libnx/include" \
            -c "$s" -o "out/tests/$(basename "${s%.c}").a64.o"
    done
    if [[ -f out/recomp/ps4/table.c ]]; then
        bash recomp/compile.sh out/recomp/ps4 ps4 > out/tests/compile.txt 2>&1 || { cat out/tests/compile.txt; exit 1; }
        SWITCH_ONLY=1 bash boot/build.sh out/boot/game game > out/tests/nro.txt 2>&1 || { cat out/tests/nro.txt; exit 1; }
    fi
    ! bash shaders/uam/build.sh --check || bash video/frames/build.sh
    echo "switch: compila"
else
    echo "switch: devkitA64 nao encontrado, compilacao pulada"
fi
