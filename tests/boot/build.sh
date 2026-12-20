#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A program that uses the system as a game does (game.c): translated, linked to PS4 Core and to boot/, and run on this PC.
# It stays in out/boot/game for switch/build.sh. Needs what tests/recomp/build.sh needs.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
PY=${PYTHON:-python}
local_tools=$PWD/../ferramentas
command -v clang >/dev/null || PATH=$PATH:$local_tools/msys64/clang64/bin
if [[ -d $local_tools/python ]]; then
    PYTHONPATH=$(cygpath -m "$local_tools/python" 2>/dev/null || echo "$local_tools/python"); export PYTHONPATH
fi
export PYTHONIOENCODING=utf-8
out=out/boot
mkdir -p "$out"
TMP=$(cygpath -m "$PWD/$out" 2>/dev/null || echo "$PWD/$out"); export TMP TEMP=$TMP TMPDIR=$TMP

# The program and its module, in the PS4's format. The linker needs a library with the names of the system.
guest=(--target=x86_64-unknown-linux-gnu -march=btver2 -std=c23 -O2 -ffreestanding -fPIC -fvisibility=hidden -fasynchronous-unwind-tables
       -ffp-contract=off -fno-vectorize -fno-slp-vectorize -Wall -Wextra -Werror) # vectors: instructions that the game does not have
link=(ld.lld -m elf_x86_64 --eh-frame-hdr --hash-style=sysv -z relro)
sed -nE 's/^X\("[^#]*#libkernel", "(\w+)", 0\).*/void \1(void) {}/p; s/^X\("[^#]*#libkernel", "(\w+)", 1\).*/unsigned long long \1;/p' \
    tests/all_imports.inc > "$out/system.c"
clang "${guest[@]}" -fvisibility=default -fno-builtin -w -c "$out/system.c" -o "$out/system.o"
for part in module game; do clang "${guest[@]}" -c "tests/boot/$part.c" -o "$out/$part.o"; done
"${link[@]}" -shared -o "$out/system.so" "$out/system.o"
"${link[@]}" -shared -z defs --no-rosegment -init=module_start -o "$out/module.so" "$out/module.o" "$out/system.so"
"${link[@]}" -pie --export-dynamic -e game_entry -o "$out/game.so" "$out/game.o" "$out/module.so" "$out/system.so"
"$PY" tests/recomp/make_ps4.py "$out/module.so" "$out/module.elf" --name module --module --import "libkernel=$out/system.so" --real tests/all_imports.inc
"$PY" tests/recomp/make_ps4.py "$out/game.so" "$out/game.elf" --name game --program --import "libkernel=$out/system.so" \
    --import "module=$out/module.so" --real tests/all_imports.inc
"$PY" recomp/recomp.py "$out/game.elf" "$out/game" --with "$out/module.elf" --name game

PC_ONLY=1 bash boot/build.sh "$out/game" game
"$PY" -I tests/boot/run.py "$out/game/game.exe" "$out/game/image.bin" "$out/run"
