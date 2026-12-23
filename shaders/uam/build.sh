#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# UAM, which makes modules for deko3d from GLSL, to be linked to the program: out/uam/pc/libuam.a and
# out/uam/switch/libuam.a. Only what changed. From OlympusPort's third_party/uam, with the corrections that it has there and
# the ones of shaders/uam/patches, in copies.
#
# build.sh pc|switch
# build.sh --check      is all that here? Besides OlympusPort: flex, bison and Python's mako
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
PY=${PYTHON:-python}
tools=$PWD/../ferramentas
# flex calls m4 by its name, and it has to be the one that came with it
generators=$PATH
[[ ! -x $tools/msys64/usr/bin/flex.exe ]] || generators=$tools/msys64/usr/bin:$PATH
[[ ! -d $tools/python ]] || { PYTHONPATH=$(cygpath -m "$tools/python" 2>/dev/null || echo "$tools/python"); export PYTHONPATH; }
if [[ ${1:-} == --check ]]; then
    bash shaders/build.sh --check && PATH=$generators command -v bison >/dev/null && PATH=$generators command -v flex >/dev/null && "$PY" -c 'import mako' 2>/dev/null
    exit
fi
olympus=${OLYMPUSPORT_DIR:-external/OlympusPort}
[[ -d $olympus/gpu ]] || olympus=../referencias/OlympusPort
uam=$olympus/third_party/uam mesa=$olympus/third_party/uam/mesa-imported
where=${1:?pc ou switch}
cores=$(nproc)
JOBS=${JOBS:-$((cores > 3 ? cores * 2 / 3 : 1))}
out=out/uam/$where made=out/uam/made
mkdir -p "$out" "$made/glsl/glcpp"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP

# The parsers and the table of operations, as in UAM's meson.build
if [[ ! -f $made/done || shaders/uam/build.sh -nt $made/done ]]; then
    PATH=$generators bison -Wno-all -o "$made/glsl/glcpp/glcpp-parse.c" -p glcpp_parser_ --defines="$made/glsl/glcpp/glcpp-parse.h" "$mesa/glsl/glcpp/glcpp-parse.y"
    PATH=$generators bison -Wno-all -o "$made/glsl/glsl_parser.cpp" -p _mesa_glsl_ --defines="$made/glsl/glsl_parser.h" "$mesa/glsl/glsl_parser.yy"
    PATH=$generators flex -o "$made/glsl/glcpp/glcpp-lex.c" "$mesa/glsl/glcpp/glcpp-lex.l"
    PATH=$generators flex -o "$made/glsl/glsl_lexer.cpp" "$mesa/glsl/glsl_lexer.ll"
    "$PY" "$mesa/glsl/ir_expression_operation.py" enum > "$made/glsl/ir_expression_operation.h"
    "$PY" "$mesa/glsl/ir_expression_operation.py" constant > "$made/glsl/ir_expression_operation_constant.h"
    "$PY" "$mesa/glsl/ir_expression_operation.py" strings > "$made/glsl/ir_expression_operation_strings.h"
    touch "$made/done"
fi

patched=$made/patched
if [[ ! -f $patched/done || -n $(find shaders/uam/patches -newer "$patched/done") ]]; then
    rm -rf "$patched"
    mkdir -p "$patched"
    for name in from_tgsi peephole; do tr -d '\r' < "$mesa/codegen/nv50_ir_$name.cpp" > "$patched/nv50_ir_$name.cpp"; done
    for change in shaders/uam/patches/*.patch; do patch -s -p1 -d "$patched" < "$change"; done
    touch "$patched/done"
fi

flags=(-O2 -DNDEBUG '-DPACKAGE_STRING="uam"' -DDESKTOP -D_USE_MATH_DEFINES -ffunction-sections -fdata-sections
       -fno-strict-aliasing -include shaders/uam/messages.h -I"$made" -I"$made/glsl" -I"$mesa" -I"$mesa/glsl" -I"$mesa/glsl/glcpp" -I"$uam/source")
if [[ $where == pc ]]; then
    command -v clang >/dev/null || PATH=$PATH:$tools/msys64/clang64/bin
    cc=clang cxx=clang++ archiver=llvm-ar
    flags+=(-mno-ms-bitfields -D__STDC_FORMAT_MACROS -D__USE_MINGW_ANSI_STDIO=1)
else
    DKP=${DEVKITPRO_DIR:-/c/devkitPro}
    our_flags=("${flags[@]}")
    source switch/flags.sh
    flags=("${our_flags[@]}" "${arch[@]}" -D_GNU_SOURCE -D__SWITCH__ -I"$DEVKITPRO/libnx/include")
    cc=$DKP/devkitA64/bin/aarch64-none-elf-gcc cxx=$DKP/devkitA64/bin/aarch64-none-elf-g++ archiver=$DKP/devkitA64/bin/aarch64-none-elf-ar
fi

# The files that its meson.build files name
sources=("$made/glsl/glcpp/"*.c "$made/glsl/"*.cpp shaders/uam/uam.cpp)
while IFS= read -r recipe; do
    while IFS= read -r name; do sources+=("${recipe%/*}/$name"); done < <(sed -nE "s/^\s*'([A-Za-z0-9_-]+\.(c|cpp))',\s*$/\1/p" "$recipe" | grep -vE '^(main\.cpp|glcpp-lex\.c)$')
done < <(find "$uam/source" "$mesa" -name meson.build | sort)
objects=() built=0
for source in "${sources[@]}"; do
    [[ ! -f $patched/${source##*/} ]] || source=$patched/${source##*/}
    object=$out/$(basename "$source").o
    objects+=("$object")
    [[ $object -nt $source && $object -nt shaders/uam/messages.h && $object -nt shaders/shaders.h ]] && continue
    while (($(jobs -rp | wc -l) >= JOBS)); do wait -n || true; done
    rm -f "$object"
    case $source in
        shaders/*) command=("$cxx" -std=gnu++17 -Wall -Wextra -Werror -isystem "$mesa");;
        *.cpp) command=("$cxx" -std=gnu++11 -w);;
        *) command=("$cc" -std=gnu99 -w -Werror=implicit-function-declaration);;
    esac
    "${command[@]}" "${flags[@]}" -c "$source" -o "$object" 2> "${object%.o}.txt" &
    built=$((built + 1))
done
wait
bad=0
for object in "${objects[@]}"; do [[ -f $object ]] || { echo "não compilou: $object"; bad=1; }; done
[[ $bad == 0 ]] || { grep -h "error" "$out"/*.txt | cut -c1-250 | sort | uniq -c | sort -rn | head -12; exit 1; }
if [[ $built != 0 || ! -f $out/libuam.a ]]; then
    rm -f "$out/libuam.a"
    "$archiver" rcs "$out/libuam.a" "${objects[@]}"
fi
echo "compilador de shaders ($where): $built de ${#objects[@]} arquivos compilados"
