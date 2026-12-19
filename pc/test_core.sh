#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Builds and runs PS4 Core's own tests plus ours against the PC build. Needs no game files.
# Every failure is listed; a test that did not build or did not run counts as one.
set -uo pipefail
cd -- "$(dirname -- "$0")/.."
root=$PWD
port=$root/external/ps4_core/port
export PATH="${MSYS2_ROOT:-/c/msys64}/clang64/bin:$PATH" # the DLLs the tests load
# Known: without SSE4A in the CPU (Intel), a trapped SSE4A instruction loses the red zone on Windows. This
# game has no SSE4A instructions.
# Left out: shader-replay needs the player's game, fsr4-bench is a benchmark.
mapfile -t tests < <({ echo all-imports-test
    grep -oE 'add_executable\([a-z0-9-]+-test EXCLUDE_FROM_ALL' "$port/gpu/CMakeLists.txt" | sed 's/add_executable(//; s/ .*//'; })
bash pc/build.sh -k 0 "${tests[@]}" > out/pc-tests-build.log 2>&1
work=$root/out/pc-tests; mkdir -p "$work"
run() {
    local name=$1 exe args=() code
    exe=$(find "$root/out/pc" -name "$name.exe" -print -quit)
    [[ -n $exe ]] || { echo "NAO COMPILOU  $name"; return; }
    case $name in
        mp3-test) args=("$port/tests/data/sine.mp3");;
        videodec-test) args=("$port/tests/data/tiny.h264");;
        isa-stub-test) args=("$port/tests/data/isa_fixture.bin");;
        motion-shader-test|loop-budget-test|recompiler-fixes-test) args=("$work/$name");;
    esac
    mkdir -p "$work/$name"
    (cd "$work/$name" && export TMP TEMP TMPDIR && TMP=$(cygpath -m "$PWD") TEMP=$TMP TMPDIR=$TMP && timeout 60 "$exe" "${args[@]}") > "$work/$name.log" 2>&1; code=$?
    if ((code == 0)); then echo "ok            $name"
    elif [[ $name == isa-sse4a-test ]] && grep -q 'red zone' "$work/$name.log"; then echo "conhecido     $name"
    else echo "FALHOU ($code)  $name"; fi
}
rm -f "$work"/*.result
for name in "${tests[@]}"; do
    while (($(jobs -rp | wc -l) >= 4)); do wait -n; done
    run "$name" > "$work/$name.result" &
done
wait
cat "$work"/*.result | sort
good=$(cat "$work"/*.result | grep -c '^ok ')
known=$(cat "$work"/*.result | grep -c '^conhecido ')
bad=$((${#tests[@]} - good - known)) # a test with no result counts as a failure
echo "${#tests[@]} testes, $good ok, $known conhecido, $bad com problema"
exit "$((bad > 0))"
