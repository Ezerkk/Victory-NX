#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The film of the tests, in out/film, and boot/film.c with it on this PC. Needs the FFmpeg of MSYS2's clang64.
#
# build.sh --check   only says if it can be built;   build.sh --make   only the film
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
ffmpeg=$(command -v ffmpeg || true)
PY=${PYTHON:-python}
if [[ -z $ffmpeg || ! -f $(dirname "$ffmpeg")/../lib/libavformat.dll.a ]]; then echo "filmes: falta o FFmpeg do MSYS2"; exit 1; fi
[[ ${1:-} != --check ]] || exit 0
out=out/film
mkdir -p "$out"
if [[ ! -f $out/filme.mp4 || tests/film/make.py -nt $out/filme.mp4 ]]; then "$PY" -I tests/film/make.py "$(cygpath -m "$ffmpeg")" "$out/filme.mp4"; fi
[[ ${1:-} != --make ]] || exit 0
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP
FILMS=1
source boot/sources.sh
clang -std=gnu11 -O2 -g -Wall -Wextra -Werror "${films_flags[@]}" "${boot_flags[@]}" -o "$out/film.exe" tests/test_film.c boot/film.c "${films_libraries[@]}" -pthread
# The libraries of the same place first: Git has others with some of their names
PATH=$(dirname "$ffmpeg"):$PATH timeout 100 "./$out/film.exe"
