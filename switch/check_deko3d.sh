#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# video/commands.h knows where deko3d 0.5.0 keeps the pieces of a DkCmdBuf. Is this library that one? It looks at the
# instructions of CmdBuf::clear that use them.
#
# check_deko3d.sh LIBRARY.a
set -euo pipefail
DKP=${DEVKITPRO_DIR:-/c/devkitPro}
found=$("$DKP/devkitA64/bin/aarch64-none-elf-objdump" -d --no-show-raw-insn --disassemble=_ZN2dk6detail6CmdBuf5clearEv "$1" 2>/dev/null |
        sed -nE 's/^ +(0|4|8|c|10):\s+(.*)$/\2/p' | sed -E 's/\s+/ /g; s/ <.*//')
wanted='ldr x1, [x0, #32]
cbz x1, 14
ldr x2, [x0, #40]
str x2, [x1]
stp xzr, x1, [x0, #32]'
if [[ $found != "$wanted" ]]; then
    echo "$1 não é o deko3d 0.5.0 que video/commands.h conhece. Veja lá se a correção ainda é precisa, e se os blocos continuam no mesmo lugar."
    exit 1
fi
