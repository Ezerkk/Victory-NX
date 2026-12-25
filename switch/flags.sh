# SPDX-License-Identifier: GPL-2.0-or-later
# How to compile for the Switch, for build.sh and recomp/compile.sh. They set DKP and are in the project's folder.
DEVKITPRO=$(cygpath -m "$DKP" 2>/dev/null || echo "$DKP"); export DEVKITPRO
cc=$DKP/devkitA64/bin/aarch64-none-elf-gcc
arch=(-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE)
flags=(-std=gnu11 -O2 -g -Wall -Wextra -Werror -ffunction-sections "${arch[@]}" -D__SWITCH__ -I"$DEVKITPRO/libnx/include")
# What is translated, or runs with it, has x86's arithmetic: no fused multiply-add, integers that wrap. And any number is
# an address: without the two last ones a path that writes to 0 becomes a BRK, and one that reads near it is refused.
translated=(-fwrapv -fno-strict-aliasing -ffp-contract=off -fno-math-errno -Irecomp/runtime
            -fno-delete-null-pointer-checks --param=min-pagesize=0)
generated=(-Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-but-set-parameter -Wno-unused-parameter)
