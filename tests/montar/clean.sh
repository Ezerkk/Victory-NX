#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# montar.py from the beginning, as who downloads the project: a copy of the repository in an empty folder, with a space and an accent
# in its name, and the test program of tests/boot (which has to be in out/boot) in the place of the game. It takes a few minutes and
# is not part of tests/run.sh.
#
# What it would download comes from what is already here, and what is missing in devkitPro from ../ferramentas and Git.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
PY=${PYTHON:-python}
here=$PWD tools=$PWD/../ferramentas place="$PWD/out/limpa é nova"
if [[ -d $place ]]; then echo "apague antes a pasta $place"; exit 2; fi
git clone -q --no-local -c core.autocrlf=true . "$place/victory-nx"
git ls-files -z -mo --exclude-standard | xargs -0 -I{} cp --parents {} "$place/victory-nx/" # what is not in a commit yet
game="$place/meu jogo" update="$place/meu update"
mkdir -p "$game"/{sce_module,data/PS4/movie} "$update"/{sce_module,data/PS4}
"$PY" -I - "$here" "$game" "$update" <<'P'
import sys
from pathlib import Path
here, game, update = map(Path, sys.argv[1:])
sys.path[:0] = [str(here / "tests/recomp"), str(here)]
import make_ps4, montar
program, module = ((here / "out/boot" / f"{name}.elf").read_bytes() for name in ("game", "module"))
(game / "eboot.bin").write_bytes(make_ps4.pack(program, 2))  # one that cannot be read, and the one of the update can
(update / "eboot.bin").write_bytes(make_ps4.pack(program))
(game / "sce_module/libc.prx").write_bytes(make_ps4.pack(module))
(game / "sce_module/libSceFios2.prx").write_bytes(module)
for name in montar.DATA:
    (update if "patch" in name else game).joinpath(name).write_bytes(name.encode() * 1000)
(update / "data/PS4/partition_op_game_ps4.cpk").write_bytes(b"do update")
P
olympus=external/OlympusPort; [[ -d $olympus/gpu ]] || olympus=../referencias/OlympusPort
olympus=$(cygpath -m "$(cd "$olympus" && pwd)") core=$(cygpath -m "$(git -C external/ps4_core rev-parse --absolute-git-dir)")
export GIT_CONFIG_KEY_0="url.$olympus.insteadOf" GIT_CONFIG_VALUE_0=https://github.com/KaueSantosOFC/OlympusPort
export GIT_CONFIG_KEY_1="url.$core.insteadOf" GIT_CONFIG_VALUE_1=https://github.com/HayatoG/ps4_core.git
export GIT_CONFIG_KEY_2=safe.directory GIT_CONFIG_VALUE_2='*' GIT_CONFIG_COUNT=3 PYTHONIOENCODING=utf-8
export PYTHONPATH; PYTHONPATH=$(cygpath -m "$tools/python")
# Programs of another MSYS2 do not start from devkitPro's: something of Windows has to be between them
borrowed=$place/emprestados theirs=$(cygpath -m "$tools/msys64/usr/bin")
mkdir "$borrowed"
for name in flex bison patch; do
    cat > "$borrowed/$name" <<P
#!/bin/bash
export M4=m4
exec "\$PYTHON" -c 'import os, subprocess, sys
os.environ["PATH"] = sys.argv[1] + ";" + os.environ["PATH"]
sys.exit(subprocess.call(sys.argv[2:]))' '$theirs' '$theirs/$name.exe' "\$@"
P
done
PATH=$PATH:$borrowed
cd "$place"
started=$SECONDS
"$PY" victory-nx/montar.py "meu jogo" "meu update" --sim
echo "montado do zero em $((SECONDS - started)) s"
card=victory-nx/out/cartao/switch/victory-nx
[[ $(head -c 20 "$card/jogo.nro" | tail -c 4) == NRO0 && $(< "$card/jogo/data/PS4/partition_op_game_ps4.cpk") == "do update" ]]
[[ $(find "$card" -type f | wc -l) == 8 ]] || { find "$card" -type f; exit 1; }
if grep -a -q "meu jogo" "$card/jogo.nro"; then echo "o programa diz em que pasta foi feito"; exit 1; fi
grep -a -q "Abrindo o jogo" "$card/jogo.nro" || { echo "sem a tela de abertura"; exit 1; }
started=$SECONDS
"$PY" victory-nx/montar.py "meu jogo" "meu update" --sim > de-novo.txt
grep -q "já estava pronta" de-novo.txt
echo "de novo, sem mudar nada, em $((SECONDS - started)) s: ok"
