#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# PC reference build (Windows, MSYS2 CLANG64). Arguments: the targets, default tlg-probe.
# MSYS2_ROOT says where MSYS2 is; the packages are in external/ps4_core/port/packaging/windows/README.md.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
core=$PWD/external/ps4_core/port
# Only the compilers: MSYS2's shell tools and the ones of Git for Windows cannot be mixed.
export PATH="${MSYS2_ROOT:-/c/msys64}/clang64/bin:$PATH"
for tool in clang cmake ninja pkg-config; do
    [[ $(command -v "$tool") == */clang64/bin/* ]] || { echo "Falta $tool do MSYS2 CLANG64; confira MSYS2_ROOT." >&2; exit 1; }
done
[[ -f $core/gpu/third_party/imgui/imgui.h ]] || git submodule update --init --recursive --depth 1
# The core's own changes to FSR-Vulkan, applied to the submodule's working tree once (as its build.sh does).
fsr=$core/gpu/third_party/fsr-vulkan
for patch in "$core"/gpu/patches/fsr-vulkan/*.patch; do
    git -C "$fsr" apply --reverse --check "$patch" 2>/dev/null || git -C "$fsr" apply "$patch"
done
TLG_BUILD_COMMIT=$(git -C "$core" rev-parse --short=12 HEAD); export TLG_BUILD_COMMIT
cmake -S pc -B out/pc -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DTLG_PGO=off -DTLG_LTO=OFF \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ > out/pc-configure.log
ninja -C out/pc -j "${JOBS:-8}" "${@:-tlg-probe}"
