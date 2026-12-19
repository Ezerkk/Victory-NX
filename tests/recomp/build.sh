#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The translator's tests, in out/recomp: translates our own programs and one case of each form of each instruction,
# compares them with this PC's CPU and keeps its answers (expected.inc) for the Switch. With --check, only says
# whether what it needs is here: clang and lld (any platform), Python with iced-x86, and a CPU with AVX.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
PY=${PYTHON:-python}
local_tools=$PWD/../ferramentas
command -v clang >/dev/null || PATH=$PATH:$local_tools/msys64/clang64/bin
if [[ -d $local_tools/python ]]; then
    PYTHONPATH=$(cygpath -m "$local_tools/python" 2>/dev/null || echo "$local_tools/python"); export PYTHONPATH
fi
export PYTHONIOENCODING=utf-8
missing=
for tool in clang ld.lld; do command -v "$tool" >/dev/null || missing+=" $tool"; done
"$PY" -c 'import iced_x86' 2>/dev/null || missing+=" iced-x86"
if [[ -n $missing ]]; then echo "tradutor: falta$missing (veja Desenvolver no README)"; exit 1; fi
[[ ${1:-} == --check ]] && exit

out=out/recomp
mkdir -p "$out"
rm -f "$out/expected.inc"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP
# The programs, as the PS4 would have them: System V calls, the instructions of its processor
clang --target=x86_64-unknown-linux-gnu -march=btver2 -std=c23 -O2 -ffreestanding -fno-math-errno -fPIC -fvisibility=hidden \
    -fasynchronous-unwind-tables -ffp-contract=off -Wall -Wextra -Werror -c tests/recomp/programs.c -o "$out/guest.o"
ld.lld -m elf_x86_64 -shared -z defs -Bsymbolic --eh-frame-hdr --hash-style=sysv -z norelro -o "$out/programs.so" "$out/guest.o"
"$PY" recomp/recomp.py "$out/programs.so" "$out/programs"
"$PY" tests/recomp/test_reader.py "$out/programs.so"
"$PY" tests/recomp/forms.py "$out"

flags=(-std=gnu11 -O2 -mavx -fwrapv -fno-strict-aliasing -ffp-contract=off -fno-math-errno -Wall -Wextra -Werror
       -Irecomp/runtime -Itests/recomp -I"$out/programs" -I"$out")
generated=(-Wno-unused-variable -Wno-unused-parameter)
pids=() shared=()
compile() { # source, more flags
    local object; object=$out/$(basename "${1%.c}").o
    shared+=("$object")
    clang "${flags[@]}" "${@:2}" -c "$1" -o "$object" & pids+=($!)
}
for source in "$out"/cases*.c "$out"/programs/*.c; do compile "$source" "${generated[@]}"; done
for source in recomp/runtime/x64ctx.c tests/recomp/runner.c; do compile "$source"; done
clang "${flags[@]}" -c tests/recomp/native.c -o "$out/native.o" & pids+=($!)
for pid in "${pids[@]}"; do wait "$pid"; done
clang -o "$out/native.exe" "$out/native.o" "${shared[@]}" -lm -pthread
"./$out/native.exe" "$out/expected.inc.new"
mv "$out/expected.inc.new" "$out/expected.inc"
# The same test that the Switch runs, in another process: nothing in the answers may depend on addresses
clang "${flags[@]}" -o "$out/test_recomp.exe" tests/recomp/test_recomp.c "${shared[@]}" -lm -pthread
"./$out/test_recomp.exe"
