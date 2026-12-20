#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Names of the functions at the places that a report gives as "código em" and "de".
#
# where.sh FOLDER/switch/NAME.elf PLACE...
set -euo pipefail
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
elf=$1; shift
"$DKP/devkitA64/bin/aarch64-none-elf-nm" -n "$elf" | awk '$2 ~ /[tTwW]/ && $3 !~ /^\$/ { print $1, $3 }' > "$elf.names"
start=$(awk '$2 == "_start" { print $1; exit }' "$elf.names")
for place in "$@"; do
    awk -v place="$(printf %016x $((place + 16#$start)))" -v asked="$place" '($1 "") > (place "") { exit } { name = $2 } END { print asked ": " name }' "$elf.names"
done
