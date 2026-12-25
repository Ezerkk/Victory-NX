#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# video/commands.h knows where deko3d 0.5.0 keeps the pieces of a DkCmdBuf, and video/draw.cpp where the channel of a DkQueue
# is. Is this library that one? It looks at the instructions of CmdBuf::clear and of Queue::checkError that use them.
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
channel=$("$DKP/devkitA64/bin/aarch64-none-elf-objdump" -d --no-show-raw-insn --disassemble=_ZN2dk6detail5Queue10checkErrorEv "$1" 2>/dev/null |
          sed -nE 's/.*\sadd\s+x[0-9]+, x0, #(0x[0-9a-f]+).*/\1/p' | head -1)
if [[ $channel != 0x18 ]]; then
    echo "$1: o canal da placa de vídeo não está onde video/draw.cpp o procura (0x18), e sim em ${channel:-lugar nenhum}"
    exit 1
fi
