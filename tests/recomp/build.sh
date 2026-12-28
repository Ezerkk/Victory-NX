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
"$PY" recomp/recomp.py "$out/programs.so" "$out/watched" --watch > /dev/null & watched_ready=$!
bash tests/recomp/between.sh "$out" > "$out/between.txt" 2>&1 & between_ready=$!
# The same functions with other names, to be compiled without the barriers
rm -f "$out"/unordered_*
for source in "$out"/programs/{functions_*.c,functions.h,table.c}; do
    name=$(basename "$source")
    sed -E 's/\bf_([0-9a-f]+)/u_\1/g; s/x64_functions/x64_unordered_functions/; s/x64_function_count/x64_unordered_function_count/; s/"functions.h"/"unordered_functions.h"/' \
        "$source" > "$out/unordered_$name"
done
pids=()
"$PY" tests/recomp/test_order.py & pids+=($!)
"$PY" tests/recomp/test_decide.py & pids+=($!)
"$PY" tests/recomp/test_soon.py & pids+=($!)
"$PY" tests/recomp/test_registers.py & pids+=($!)
"$PY" tests/recomp/test_calls.py & pids+=($!)
"$PY" tests/recomp/forms.py "$out" & pids+=($!)
for pid in "${pids[@]}"; do wait "$pid"; done

# A program and a module in the PS4's format, with a system that only test_ps4.c knows
guest=(--target=x86_64-unknown-linux-gnu -march=btver2 -std=c23 -O2 -ffreestanding -fPIC -fvisibility=hidden -fasynchronous-unwind-tables
       -ffp-contract=off -Wall -Wextra -Werror -DGUEST)
link=(ld.lld -m elf_x86_64 --eh-frame-hdr --hash-style=sysv -z relro)
clang "${guest[@]}" -fvisibility=default -c tests/recomp/ps4_host.c -o "$out/ps4_host.o"
for part in module program; do clang "${guest[@]}" -c "tests/recomp/ps4_$part.c" -o "$out/ps4_$part.o"; done
"${link[@]}" -shared -o "$out/ps4_host.so" "$out/ps4_host.o"
"${link[@]}" -shared -z defs --no-rosegment -init=module_start -o "$out/ps4_module.so" "$out/ps4_module.o" "$out/ps4_host.so"
"${link[@]}" -pie --export-dynamic -e guest_start -o "$out/ps4_program.so" "$out/ps4_program.o" "$out/ps4_module.so" "$out/ps4_host.so"
"$PY" tests/recomp/make_ps4.py "$out/ps4_module.so" "$out/ps4_module.elf" --name module --module --import "host=$out/ps4_host.so"
"$PY" tests/recomp/make_ps4.py "$out/ps4_program.so" "$out/ps4_program.elf" --name program --program \
    --import "host=$out/ps4_host.so" --import "module=$out/ps4_module.so" --header "$out/ps4_names.h"
"$PY" recomp/recomp.py "$out/ps4_program.elf" "$out/ps4" --with "$out/ps4_module.elf" --name ps4

flags=(-std=gnu11 -O2 -mavx -fwrapv -fno-strict-aliasing -ffp-contract=off -fno-math-errno -fno-delete-null-pointer-checks -Wall -Wextra -Werror
       -Wno-c23-extensions "--embed-dir=$out" -Irecomp/runtime -Itests/recomp -I"$out/programs" -I"$out")
generated=(-Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-but-set-parameter -Wno-self-assign -Wno-unused-parameter)
pids=() shared=()
compile() { # source, more flags
    local object; object=$out/$(basename "$(dirname "$1")")_$(basename "${1%.c}").o
    shared+=("$object")
    clang "${flags[@]}" "${@:2}" -c "$1" -o "$object" & pids+=($!)
}
for source in "$out"/cases*.c "$out"/programs/*.c; do compile "$source" "${generated[@]}"; done
for source in "$out"/unordered_*.c; do compile "$source" "${generated[@]}" -DX64_UNORDERED; done
for source in recomp/runtime/*.c tests/recomp/runner.c; do compile "$source"; done
clang "${flags[@]}" -c tests/recomp/native.c -o "$out/native.o" & pids+=($!)
clang "${flags[@]}" -o "$out/test_fpu.exe" tests/recomp/test_fpu.c recomp/runtime/x64fpu.c & pids+=($!)
for pid in "${pids[@]}"; do wait "$pid"; done
clang -o "$out/native.exe" "$out/native.o" "${shared[@]}" -lm -pthread
"./$out/test_fpu.exe" > "$out/test_fpu.txt" & pids=($!)
"./$out/native.exe" "$out/expected.inc.new"
mv "$out/expected.inc.new" "$out/expected.inc"
# The same test that the Switch runs, in another process: nothing in the answers may depend on addresses
clang "${flags[@]}" -o "$out/test_recomp.exe" tests/recomp/test_recomp.c "${shared[@]}" -lm -pthread
"./$out/test_recomp.exe"
wait "${pids[0]}" || { cat "$out/test_fpu.txt"; exit 1; }
cat "$out/test_fpu.txt"
# The registers, compared with what the CPU would have at each instruction
wait "$watched_ready"
clang "${flags[@]/$out\/programs/$out/watched}" -w -DX64_WATCH -o "$out/test_watch.exe" tests/recomp/{test_watch,runner}.c "$out"/watched/{functions_*,table,image}.c \
    recomp/runtime/*.c -lm -pthread
"./$out/test_watch.exe" 2> "$out/watch.txt"
if grep -vE ' v[0-9]+: | r[89]: |guardando|em 0x1234 ' "$out/watch.txt"; then echo "registradores que chegam errados"; exit 1; fi # what a function with "..." saves
wait "$between_ready" || { cat "$out/between.txt"; exit 1; }
cat "$out/between.txt"
pids=()
# On Windows the threads library goes inside: the first DLL on the PATH may be an older one
static=(); [[ $OSTYPE == msys* || $OSTYPE == cygwin* ]] && static=(-static)
clang "${flags[@]}" "${static[@]}" -o "$out/test_order.exe" tests/recomp/test_order.c "${shared[@]}" -lm -pthread
"./$out/test_order.exe"
for source in "$out"/ps4/*.c; do clang "${flags[@]}" "${generated[@]}" -I"$out/ps4" -c "$source" -o "$out/ps4_$(basename "${source%.c}").o" & pids+=($!); done
for pid in "${pids[@]}"; do wait "$pid"; done
clang "${flags[@]}" -o "$out/test_ps4.exe" tests/recomp/test_ps4.c tests/recomp/ps4_{program,module}.c "$out"/ps4_{functions_*,table,image}.o \
    "$out"/runtime_*.o -lm -pthread
"./$out/test_ps4.exe"
"$PY" tests/recomp/test_reader.py "$out"
"$PY" tests/test_montar.py "$out"

# The barriers: every access of the programs is watched
watched=()
pids=()
for source in "$out"/programs/functions_*.c; do
    object=$out/watch_$(basename "${source%.c}").o
    watched+=("$object")
    clang "${flags[@]}" "${generated[@]}" -DX64_ORDER_WATCH -Xclang -fsanitize=thread -mllvm -tsan-instrument-read-before-write=1 \
        -mllvm -tsan-instrument-func-entry-exit=0 -c "$source" -o "$object" & pids+=($!)
done
clang "${flags[@]}" -c tests/recomp/order_watch.c -o "$out/order_watch.o" & pids+=($!)
for pid in "${pids[@]}"; do wait "$pid"; done
clang -o "$out/order_watch.exe" "$out/order_watch.o" "${watched[@]}" "$out"/programs_{table,image}.o "$out"/runtime_*.o "$out/recomp_runner.o" -lm -pthread
"./$out/order_watch.exe"
