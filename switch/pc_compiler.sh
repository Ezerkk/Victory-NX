# SPDX-License-Identifier: GPL-2.0-or-later
# The compiler for programs that run on this PC while others are made: `pc_cc` and `pc_cxx`. PC_CC=gcc asks for GCC; without
# Clang, it is GCC anyway, and on Windows the one of devkitPro's MSYS2. They set DKP and are in the project's folder.
[[ -n ${PC_CC:-} ]] || command -v clang >/dev/null || PATH=$PATH:$PWD/../ferramentas/msys64/clang64/bin
if [[ -z ${PC_CC:-} ]] && command -v clang >/dev/null; then
    pc_cc=clang pc_cxx=clang++ pc_archiver=llvm-ar
else
    [[ ! -x $DKP/msys2/usr/bin/gcc.exe ]] || PATH=$DKP/msys2/usr/bin:$PATH
    pc_cc=gcc pc_cxx=g++ pc_archiver=ar
fi
