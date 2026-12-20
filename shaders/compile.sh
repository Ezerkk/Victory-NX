#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Compiles for the video card of the Switch the shaders that MEDIR left in a folder: NAME.glsl into NAME.dksh. Says how
# many went well, and the errors of the others, each one once. They belong to who owns the program, like all that is there.
#
# compile.sh FOLDER
set -euo pipefail
folder=${1:?a pasta que MEDIR escreveu}
uam=${DEVKITPRO_DIR:-/c/devkitPro}/tools/bin/uam
cores=$(nproc)
export TMP=$(cygpath -m "$folder" 2>/dev/null || echo "$folder"); export TEMP=$TMP
count=0
for glsl in "$folder"/*.glsl; do
    [[ -f $glsl ]] || { echo "nenhum .glsl em $folder"; exit 2; }
    name=${glsl%.glsl}
    case ${name##*/} in vs-*) stage=vert;; ps-*) stage=frag;; cs-*) stage=comp;; *) continue;; esac
    count=$((count + 1))
    [[ $name.dksh -nt $glsl ]] && continue
    while (($(jobs -rp | wc -l) >= (cores > 3 ? cores * 2 / 3 : 1))); do wait -n || true; done
    rm -f "$name.dksh"
    (timeout 60 "$uam" -s "$stage" -o "$name.dksh" "$glsl" > "$name.txt" 2>&1 && [[ -s $name.dksh ]] && rm -f "$name.txt" ||
        { echo "saída $?" >> "$name.txt"; rm -f "$name.dksh"; }) &
done
wait
good=$(find "$folder" -name '*.dksh' | wc -l)
echo "shaders para a placa do Switch: $good de $count"
[[ $good != "$count" ]] || exit 0
echo "erros (shaders com cada um, o primeiro deles e a mensagem):"
grep -iE "error|unsupported|assert|saída 1(2|3)" "$folder"/*.txt | sed -E 's|^.*/([^/]*)\.txt:|\1\t|; s/\t[0-9]+:[0-9]+\([0-9]+\): /\t/' | sort -u |
    awk -F'\t' '{ n[$2]++; if (!($2 in f)) f[$2] = $1 } END { for (m in n) print n[m] "\t" f[m] "\t" substr(m, 1, 200) }' | sort -rn | head -40
exit 1
