#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Compiles for the Switch what recomp.py wrote, and checks that nothing is missing to link it.
#
# compile.sh FOLDER NAME      NAME: the one given to recomp.py with --name
#
# LDAR=1 orders every load by itself, without the chains of recomp/order.py: slower, to compare.
# UNORDERED=1 leaves the order of the memory out, only to measure what it costs: threads may see things too early.
# NOT_SOON=1 leaves out what recomp/soon.py says, only to measure what it gives.
# The objects stay in FOLDER/obj: running it again only compiles what changed. JOBS says how many at the same time.
# It only shows file names, numbers and what the compiler says, without lines of the code.
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
if [[ $# != 2 || ! -f ${1:-}/table.c ]]; then echo "uso: compile.sh PASTA NOME (a pasta que o recomp.py escreveu)"; exit 2; fi
folder=$1 name=$2 objects=$1/obj
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
source switch/flags.sh
[[ -x $cc || -x $cc.exe ]] || { echo "falta o devkitA64 em $DKP"; exit 1; }
cores=$(nproc)
JOBS=${JOBS:-$((cores > 3 ? cores * 2 / 3 : 1))} # the rest is for who is using the PC
mkdir -p "$objects"
TMP=$(cygpath -m "$PWD/$objects" 2>/dev/null || echo "$PWD/$objects"); export TMP TEMP=$TMP TMPDIR=$TMP

# No debug information: for a whole game it would be several times larger than the code
options=("${flags[@]/#-g/-g0}" "${translated[@]}" "${generated[@]}" -fno-diagnostics-show-caret -I"$folder")
[[ -z ${LDAR:-} ]] || options+=(-DX64_LDAR)
[[ -z ${UNORDERED:-} ]] || options+=(-DX64_UNORDERED)
[[ -z ${NOT_SOON:-} ]] || options+=(-DX64_NOT_SOON)
printf '%s\n' "${options[@]}" > "$objects/options.new"
cmp -s "$objects/options.new" "$objects/options" || cp "$objects/options.new" "$objects/options"

one() { # source
    local object started status=0
    object=$objects/$(basename "${1%.c}").o
    if [[ -f $object && $object -nt $1 && $object -nt $objects/options ]] &&
       [[ -z $(find "$folder"/*.h recomp/runtime -newer "$object" -print -quit) ]]; then return; fi
    started=$(date +%s%N)
    rm -f "$object"
    "$cc" "${options[@]}" -c "$1" -o "$object.new" > "$object.txt" 2>&1 || status=$?
    if [[ $status == 0 ]]; then mv "$object.new" "$object"; else echo "falhou" >> "$objects/failed"; fi
    echo "$(($(($(date +%s%N) - started)) / 1000000)) $(stat -c %s "$1") $(basename "$1") $status" >> "$objects/times"
}

rm -f "$objects"/{times,failed} "$objects"/*.o.new
touch "$objects/times"
start=$SECONDS
sources=("$folder"/*.c recomp/runtime/*.c)
for source in $(ls -S "${sources[@]}"); do # the largest first, so that none is left alone at the end
    while (($(jobs -rp | wc -l) >= JOBS)); do wait -n || true; done
    one "$source" &
done
wait
echo "compilados: $(wc -l < "$objects/times") de ${#sources[@]} arquivos em $((SECONDS - start)) s, $JOBS por vez"
echo "os mais demorados (ms, bytes, arquivo, resultado):"
sort -rn "$objects/times" | head -5 | sed 's/^/  /'
if [[ -f $objects/failed ]]; then
    echo "falharam: $(wc -l < "$objects/failed")"
    awk '$4 != 0 { print $3 }' "$objects/times" | sort | while read -r source; do
        echo "  $source:"
        head -5 "$objects/${source%.c}.o.txt" | sed 's/^/    /'
    done
    exit 1
fi

# One object with everything: what it still asks for has to come from the program around it
list=()
for source in "${sources[@]}"; do list+=("$objects/$(basename "${source%.c}").o"); done
"$DKP/devkitA64/bin/aarch64-none-elf-ld" -r -o "$objects/whole.o" "${list[@]}"
"$DKP/devkitA64/bin/aarch64-none-elf-size" "$objects/whole.o" | awk 'NR == 2 { printf "código e constantes: %d bytes, dados: %d, zerados: %d\n", $1, $2, $3 }'
"$DKP/devkitA64/bin/aarch64-none-elf-nm" -u "$objects/whole.o" | awk '{ print $2 }' | sort > "$objects/wanted"
rm "$objects/whole.o"
echo "pede de fora: $(tr '\n' ' ' < "$objects/wanted")"
if grep -q "^${name}_" "$objects/wanted"; then echo "falta no código traduzido: $(grep -c "^${name}_" "$objects/wanted")"; exit 1; fi
echo "compilação: ok"
