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
cp tests/all_imports.inc "$out/names.inc"
echo 'X("RR4novUEENY#libScePad", "scePadSetLightBar", 0)' >> "$out/names.inc" # which does not exist here, for run.py
system=() imports=()
for library in libkernel libSceGnmDriver libSceVideoOut libSceAudioOut libScePad libSceAvPlayer; do
    sed -nE 's/^X\("[^#]*#'$library'", "(\w+)", 0\).*/void \1(void) {}/p; s/^X\("[^#]*#'$library'", "(\w+)", 1\).*/unsigned long long \1;/p' \
        "$out/names.inc" > "$out/$library.c"
    clang "${guest[@]}" -fvisibility=default -fno-builtin -w -c "$out/$library.c" -o "$out/$library.o"
    "${link[@]}" -shared -o "$out/$library.so" "$out/$library.o"
    system+=("$out/$library.so") imports+=(--import "$library=$out/$library.so")
done
for part in module game devices; do clang "${guest[@]}" -c "tests/boot/$part.c" -o "$out/$part.o"; done
"${link[@]}" -shared -z defs --no-rosegment -init=module_start -o "$out/module.so" "$out/module.o" "$out/libkernel.so"
"${link[@]}" -pie --export-dynamic -e game_entry -o "$out/game.so" "$out/game.o" "$out/devices.o" "$out/module.so" "${system[@]}"
"$PY" tests/recomp/make_ps4.py "$out/module.so" "$out/module.elf" --name module --module --import "libkernel=$out/libkernel.so" --real tests/all_imports.inc
"$PY" tests/recomp/make_ps4.py "$out/game.so" "$out/game.elf" --name game --program "${imports[@]}" \
    --import "module=$out/module.so" --real "$out/names.inc"
"$PY" recomp/recomp.py "$out/game.elf" "$out/game" --with "$out/module.elf" --name game

# With the films, if there is who decodes them
film=()
if bash tests/film/build.sh --check >/dev/null; then
    bash tests/film/build.sh --make
    export FILMS=1
    film=(out/film/filme.mp4)
    PATH=$(dirname -- "$(command -v ffmpeg || echo "$local_tools/msys64/clang64/bin/ffmpeg")"):$PATH # its libraries, before Git's
fi
clang -std=gnu11 -O2 -Wall -Wextra -Werror tests/boot/test_cores.c -o "$out/cores.exe"
"./$out/cores.exe"
clang -std=gnu11 -O2 -Wall -Wextra -Werror tests/boot/test_access.c -o "$out/access.exe"
"./$out/access.exe"
clang -std=gnu11 -O2 -Wall -Wextra -Werror tests/boot/test_pace.c -o "$out/pace.exe"
"./$out/pace.exe"
clang -std=gnu11 -O2 -Wall -Wextra -Werror tests/boot/test_fps.c -o "$out/fps.exe"
"./$out/fps.exe"
clang -std=gnu11 -O2 -Wall -Wextra -Werror -Irecomp/runtime -Isrc tests/boot/test_ahead.c -o "$out/ahead.exe"
"./$out/ahead.exe"
clang -std=gnu23 -O2 -Wall -Wextra -Werror -Iboot tests/boot/test_options.c boot/options.c boot/menu.c switch/page.c -o "$out/options.exe"
"./$out/options.exe" "$out/opcoes.txt"
PC_ONLY=1 bash boot/build.sh "$out/game" game
"$PY" -I tests/boot/run.py "$out/game/game.exe" "$out/game/image.bin" "$out/run" "${film[@]}"
