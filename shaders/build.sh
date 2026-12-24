#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The translator of shaders, and what video/ has that needs the same sources: out/shaders/pc/libshaders.a and out/shaders/switch/libshaders.a. Only what changed.
#
# build.sh pc|switch
# build.sh --check      is all that here?
#
# The sources are OlympusPort's, which has shadPS4's recompiler, SPIRV-Cross and what they need. They are not
# copied here: external/OlympusPort, or ../referencias/OlympusPort, at the commit below.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
COMMIT=738638bb
olympus=${OLYMPUSPORT_DIR:-external/OlympusPort}
[[ -d $olympus/gpu ]] || olympus=../referencias/OlympusPort
if [[ ${1:-} == --check ]]; then [[ -d $olympus/gpu ]]; exit; fi
[[ -d $olympus/gpu ]] || { echo "falta o OlympusPort: git clone https://github.com/KaueSantosOFC/OlympusPort external/OlympusPort, e o commit $COMMIT"; exit 1; }
[[ $(git -C "$olympus" rev-parse HEAD) == "$COMMIT"* ]] || { echo "OlympusPort em outro commit, e não $COMMIT"; exit 1; }
where=${1:?pc ou switch}
cores=$(nproc)
JOBS=${JOBS:-$((cores > 3 ? cores * 2 / 3 : 1))}
out=out/shaders/$where
mkdir -p "$out"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP

gpu=$olympus/gpu third=$olympus/third_party shim=$olympus/switch/gpulib/shim
flags=(-std=c++23 -O2 -fno-strict-aliasing -ffunction-sections -DFMT_HEADER_ONLY -DNDEBUG -D__SWITCH__
       -DBOOST_CONTAINER_USER_DEFINED_THROW_CALLBACKS -Ishaders -Ivideo)
theirs=(-w)
if [[ $where == pc ]]; then
    command -v clang++ >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
    compiler=clang++ archiver=llvm-ar
    flags+=(-mavx -I"$olympus/tools/aot/include") # which makes x86 take the same paths as the Switch
    # This clang refuses what this version of fmt does while compiling: a copy that leaves it for later
    if [[ ! -f $out/fmt/fmt/base.h ]]; then
        mkdir -p "$out/fmt"
        cp -r "$third/fmt/include/fmt" "$out/fmt/"
        sed -i 's/define FMT_USE_CONSTEVAL 1/define FMT_USE_CONSTEVAL 0/' "$out/fmt/fmt/base.h"
    fi
    flags+=(-isystem "$out/fmt")
else
    DKP=${DEVKITPRO_DIR:-/c/devkitPro}
    source_flags=("${flags[@]}")
    source switch/flags.sh
    flags=("${source_flags[@]}" "${arch[@]}" -I"$DEVKITPRO/libnx/include" -I"$DEVKITPRO/portlibs/switch/include")
    compiler=$DKP/devkitA64/bin/aarch64-none-elf-g++ archiver=$DKP/devkitA64/bin/aarch64-none-elf-ar
fi
for folder in "$shim" "$gpu/shim" "$gpu/shadps4" "$gpu/third_party/"{gcn/include,sirit/include,sirit/src,sirit/externals/SPIRV-Headers/include,half/include} \
              "$third/"{magic_enum/include,boost,fmt/include,SPIRV-Cross}; do flags+=(-isystem "$folder"); done

sources=(shaders/*.cpp video/texture.cpp "$shim/xbyak_interp.cpp" "$gpu/shadps4/video_core/amdgpu/"{pixel_format,tiling}.cpp
         "$third/SPIRV-Cross/"{spirv_cross,spirv_parser,spirv_cross_parsed_ir,spirv_cfg,spirv_glsl}.cpp)
while IFS= read -r source; do sources+=("$source"); done < <(find "$gpu/shadps4/shader_recompiler" "$gpu/third_party/sirit/src" -name '*.cpp' | sort)

# Later corrections of shadPS4 and our own, in copies
patched=$out/patched
if [[ ! -f $patched/done || -n $(find shaders/patches video/texture.h -newer "$patched/done") ]]; then
    rm -rf "$patched"
    mkdir -p "$patched"
    for name in control_flow_graph structured_control_flow translate/vector_alu; do
        tr -d '\r' < "$gpu/shadps4/shader_recompiler/frontend/$name.cpp" > "$patched/${name##*/}.cpp"
    done
    tr -d '\r' < "$gpu/shadps4/shader_recompiler/ir/passes/resource_patching_pass.cpp" > "$patched/resource_patching_pass.cpp"
    tr -d '\r' < "$gpu/shadps4/shader_recompiler/backend/spirv/emit_spirv_context_get_set.cpp" > "$patched/emit_spirv_context_get_set.cpp"
    tr -d '\r' < "$shim/xbyak_interp.cpp" > "$patched/xbyak_interp.cpp"
    for change in shaders/patches/*.patch; do patch -s -p1 -d "$patched" < "$change"; done
    touch "$patched/done"
fi

# The translations that are in the card are good while nothing of this changes
made=$({ echo "$COMMIT"; cat shaders/build.sh shaders/*.cpp shaders/*.h shaders/patches/* video/glsl.h | tr -d '\r'; } | sha256sum | cut -c1-16)
[[ $(cat "$out/made.txt" 2>/dev/null) == "$made" ]] || echo "$made" > "$out/made.txt"

[[ $where == pc ]] || sources+=(video/draw.cpp)
objects=() built=0
for source in "${sources[@]}"; do
    name=${source#"$olympus"/}
    [[ ! -f $patched/${name##*/} ]] || source=$patched/${name##*/}
    object=$out/$(tr '/' '_' <<< "${name%.cpp}").o
    objects+=("$object")
    [[ $object -nt $source && ($source != shaders/saved.cpp || $object -nt $out/made.txt) && (($source != shaders/* && $source != video/*) || -z $(find shaders video -name '*.h' -newer "$object")) ]] && continue
    while (($(jobs -rp | wc -l) >= JOBS)); do wait -n || true; done
    rm -f "$object"
    extra=("${theirs[@]}")
    [[ $source == shaders/* || $source == video/* ]] && extra=(-Wall -Wextra -Werror)
    [[ $source != shaders/saved.cpp ]] || extra+=("-DSHADERS_MADE=0x${made}ull")
    "$compiler" "${flags[@]}" "${extra[@]}" -c "$source" -o "$object" 2> "${object%.o}.txt" &
    built=$((built + 1))
done
wait
bad=0
for object in "${objects[@]}"; do [[ -f $object ]] || { echo "não compilou: $object"; bad=1; }; done
[[ $bad == 0 ]] || grep -h "error" "$out"/*.txt | cut -c1-250 | sort | uniq -c | sort -rn | head -12
[[ $bad == 0 ]] || exit 1
if [[ $built != 0 || ! -f $out/libshaders.a ]]; then
    rm -f "$out/libshaders.a"
    "$archiver" rcs "$out/libshaders.a" "${objects[@]}"
fi
echo "tradutor de shaders ($where): $built de ${#objects[@]} arquivos compilados"
