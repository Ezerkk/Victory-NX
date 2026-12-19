#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Translates an x86-64 program to C, to be compiled for the Switch.

recomp.py INPUT.elf OUTPUT_FOLDER [--split N]
recomp.py INPUT.elf --check

Writes functions.h, functions_NN.c with N functions each, table.c (the functions by address) and image.inc (the
bytes of the program and what depends on its address). What comes out is derived from what went in: from a game,
it cannot be published. With --check nothing is written: it only says what is in the program, and takes the PS4's
format too.
"""
import argparse
import collections
import sys
from pathlib import Path

from iced_x86 import FlowControl

import order
from functions import Image, Program

INCLUDE = '#include "x64ctx.h"\n#include "functions.h"\n'


def write(folder, image, split):
    program = Program(image)
    starts = sorted(program.functions)
    folder.mkdir(parents=True, exist_ok=True)
    for old in folder.glob("functions_*.c"):
        old.unlink()
    (folder / "functions.h").write_text("".join(f"void f_{a:x}(X64Ctx *ctx);\n" for a in starts), "utf-8")
    for n in range(0, len(starts), split):
        text = "\n\n".join(program.translate(a) for a in starts[n:n + split])
        (folder / f"functions_{n // split:03}.c").write_text(INCLUDE + text + "\n", "utf-8")
    rows = "".join(f"    {{{a:#x}, f_{a:x}}},\n" for a in starts)
    (folder / "table.c").write_text(f"{INCLUDE}const X64Function x64_functions[] = {{\n{rows}}};\n"
                                    f"const size_t x64_function_count = {len(starts)};\n", "utf-8")
    words = ",".join(map(str, image.data))
    places = "".join(f"    {{{place:#x}, {value:#x}}},\n" for place, value in sorted(image.relocations.items()))
    names = "".join(f"#define RVA_{name} {value:#x}\n" for name, value in sorted(image.symbols.items()))
    (folder / "image.inc").write_text(
        f"{names}static const unsigned char image_bytes[] = {{{words}}};\n"
        f"static const struct {{ uint64_t place, value; }} image_relocations[] = {{\n{places}    {{0, 0}}\n}};\n", "utf-8")
    return program


def check(image):
    program = Program(image)
    for start in program.functions:
        program.translate(start)
    jumps = collections.Counter(
        "com tabela" if ins.ip in program.translator.jump_tables else "sem tabela (chamada final, import ou tabela não reconhecida)"
        for code in program.functions.values() for ins in code if ins.flow_control == FlowControl.INDIRECT_BRANCH)
    accesses = sum(1 for code in program.functions.values() for ins in code if ins.op_count and any(
        used.access not in order.NOT_AN_ACCESS for used in order.FACTORY.info(ins).used_memory()))
    print(f"instruções com memória: {accesses}; barreiras: {sum(program.barriers.values())} "
          f"({', '.join(f'{name} {count}' for name, count in sorted(program.barriers.items()))})")
    print("Só conferência: relocações e imports não foram lidos, e funções que só aparecem neles ficam de fora.")
    for kind, count in sorted(jumps.items()):
        print(f"saltos indiretos {kind}: {count}")
    return program


def main():
    parser = argparse.ArgumentParser(description="Traduz um programa x86-64 para C.")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    parser.add_argument("--split", type=int, default=300, help="funções por arquivo")
    parser.add_argument("--check", action="store_true", help="só confere, sem gerar código")
    arguments = parser.parse_args()
    if arguments.check == (arguments.output is not None):
        parser.error("indique a pasta de saída ou --check")
    try:
        image = Image.from_elf(arguments.input.read_bytes(), only_code=arguments.check)
    except ValueError as problem:
        sys.exit(f"{arguments.input.name}: {problem}")
    if arguments.check:
        program = check(image)
    else:
        program = write(arguments.output, image, arguments.split)
    instructions = sum(map(len, program.functions.values()))
    missing = program.translator.missing
    print(f"{len(program.functions)} funções, {instructions} instruções, {sum(missing.values())} sem tradução")
    for name, count in sorted(missing.items(), key=lambda item: -item[1]):
        print(f"  {name}: {count}")
    sys.exit(1 if missing else 0)


if __name__ == "__main__":
    main()
