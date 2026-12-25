#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Translates an x86-64 program to C, to be compiled for the Switch.

recomp.py INPUT.elf OUTPUT_FOLDER [--with MODULE.elf]... [--name NAME] [--split N] [--watch]
recomp.py INPUT.elf --check [--with MODULE.elf]...

Writes functions.h, functions_NN.c with up to N functions each, table.c (the functions by address), image.c (the X64Image:
what depends on its address, imports and exports), image.inc (addresses by name) and image.bin (the bytes of the
program). What comes out is derived from what went in: from a game, it cannot be published. With --check nothing is
written: it only says what is in the program. --with links modules of the PS4 to a program of the PS4. --name goes
before every name in C, to have more than one program together. --watch is only to look for a mistake of calls.py: the
program says where a register is not what it would be in the CPU, and is much slower.
"""
import argparse
import collections
import sys
from pathlib import Path

from iced_x86 import FlowControl, Mnemonic, OpKind, Register, RegisterExt

import order
import ps4
from functions import Image, Program

NONE = (1 << 64) - 1
MOST_PLACES = 60
MOST_TEXT = 1 << 20  # of a C file: the compiler needs a lot of memory for the larger ones


def c_string(text):
    return '"' + text.encode("unicode_escape").decode().replace('"', '\\"') + '"'


def array(kind, name, rows, static=True):
    """An array in C, which cannot be empty."""
    return f"{'static ' * static}const {kind} {name}[] = {{\n" + "".join(f"    {row},\n" for row in rows or ["{0}"]) + "};\n"


def write_image(folder, image, name, prefix, functions):
    """image.c. `functions`: the addresses that have one"""
    linked, slot = image.ps4, lambda n: image.slots + n * ps4.SLOT
    modules, tls_size, tls_align = [], 0, 16
    for module, base, tls in zip(linked.modules, linked.bases, linked.tls) if linked else ():
        start, stop = (NONE if a is None else base + a for a in (module.start, module.stop))
        block = (base + tls[1].address, tls[1].file_size, tls[1].size, tls[0]) if tls else (0, 0, 0, 0)
        if tls:
            tls_size, tls_align = max(tls_size, tls[0]), max(tls_align, tls[1].align)
        modules.append(f"{{{c_string(module.name)}, {', '.join(f'{v:#x}' for v in (base, start, stop, *block))}}}")
    tls_size = (tls_size + tls_align - 1) // tls_align * tls_align
    imports = [f"{{{c_string(i.name)}, {f'{prefix}f_{i.guest:x}' if i.guest in functions and not i.object else 'NULL'}, {int(i.object)}, {int(i.guest is not None)}}}"
               for i in image.imports]
    tables = {"relocations": ("X64Place", [f"{{{a:#x}, {b:#x}}}" for a, b in sorted(image.relocations.items())]),
              "objects": ("X64ObjectPlace", [f"{{{a:#x}, {n}, {b}}}" for a, n, b in linked.objects] if linked else []),
              "imports": ("X64Import", imports), "modules": ("X64Module", modules),
              "exports": ("X64Export", [f"{{{c_string(n)}, {a:#x}}}" for n, a in sorted(image.symbols.items(), key=lambda s: s[0].encode())])}
    entry = linked.modules[0].entry if linked else 0
    parameters = linked.modules[0].parameters if linked else 0
    fields = {"name": c_string(name), "size": f"{len(image.data):#x}", "entry": f"{entry:#x}", "parameters": f"{parameters:#x}",
              "functions": f"{name}_functions", "function_count": f"&{name}_function_count", "natives": "natives",
              "tls_size": f"{tls_size:#x}", "tls_align": f"{tls_align:#x}"}
    for table, (_, rows) in tables.items():
        fields |= {table: table, f"{table[:-1]}_count": str(len(rows))}
    text = f'#include "x64image.h"\n#include "{name}_functions.h"\n' if prefix else '#include "x64image.h"\n#include "functions.h"\n'
    text += f"extern const X64Function {name}_functions[];\nextern const size_t {name}_function_count;\nextern const X64Image {name}_image;\n"
    text += "".join(array(kind, table, rows) for table, (kind, rows) in tables.items())
    text += f"static X64Native natives[{max(len(image.imports), 1)}];\n"
    text += f"const X64Image {name}_image = {{\n" + "".join(f"    .{k} = {v},\n" for k, v in fields.items()) + "};\n"
    text += "".join(f"void {prefix}f_{slot(n):x}(X64Ctx *ctx) {{ x64_call_import(ctx, &{name}_image, {n}); }}\n"
                    for n in range(len(image.imports)))
    (folder / "image.c").write_text(text, "utf-8")
    (folder / "image.bin").write_bytes(image.data)


def write(folder, image, split, name=None, watch=False):
    program = Program(image)
    program.watch = watch
    name, prefix = name or "x64", f"{name}_" if name else ""
    program.translator.prefix = prefix
    header = f"{prefix}functions.h"
    include = f'#include "x64ctx.h"\n#include "{header}"\n'
    starts = sorted(program.functions)
    everything = starts + [image.slots + n * ps4.SLOT for n in range(len(image.imports))]
    folder.mkdir(parents=True, exist_ok=True)
    for old in folder.glob("functions_*.c"):
        old.unlink()
    heads = [program.prepare().head(program.calls.functions[a])[0] for a in starts]
    (folder / header).write_text("/* X64_WATCH */\n" * watch + "".join(f"void {prefix}f_{a:x}(X64Ctx *ctx);\n" for a in everything) +
                                 "".join(f"{head};\n" for head in heads if "_in(" in head), "utf-8")
    files, texts = 0, []
    for start in starts:
        texts.append(program.translate(start))
        if len(texts) == split or sum(map(len, texts)) > MOST_TEXT or start == starts[-1]:
            (folder / f"functions_{files:03}.c").write_text(include + "\n\n".join(texts) + "\n", "utf-8")
            files, texts = files + 1, []
    direct = {f"{prefix}f_{a:x}" for a, head in zip(starts, heads) if "_in(" in head}
    rows = [f"{{{a:#x}, {name}, {'(const void *)' + name + '_in' if name in direct else name}}}" for a in everything for name in [f"{prefix}f_{a:x}"]]
    (folder / "table.c").write_text(include + array("X64Function", f"{name}_functions", rows, static=False) +
                                    f"const size_t {name}_function_count = {len(everything)};\n", "utf-8")
    write_image(folder, image, name, prefix, program.functions)
    (folder / "image.inc").write_text("".join(
        f"#define RVA_{symbol} {value:#x}\n" for symbol, value in sorted(image.symbols.items()) if symbol.isidentifier()), "utf-8")
    return program


def check(image):
    program = Program(image)
    for start in program.functions:
        program.translate(start)
    jumps, suspects = collections.Counter(), []
    for start, code in program.functions.items():
        for k, ins in enumerate(code):
            if ins.flow_control != FlowControl.INDIRECT_BRANCH:
                continue
            kind = "com tabela" if ins.ip in program.translator.jump_tables else "de import" if program.translator.pointed(ins) is not None \
                else "que parecem de tabela não reconhecida" if from_table(code[max(k - 8, 0):k + 1]) else "sem tabela (chamada final)"
            jumps[kind] += 1
            if kind.startswith("que"):
                suspects.append((start, ins.ip))
    accesses = sum(1 for code in program.functions.values() for ins in code if ins.op_count and any(
        used.access not in order.NOT_AN_ACCESS for used in order.FACTORY.info(ins).used_memory()))
    print(f"instruções com memória: {accesses}; barreiras e " + ", ".join(
        f"{name}: {count}" for name, count in sorted(program.barriers.items(), key=lambda item: item[0].islower())))
    print(program.prepare().summary())
    if image.ps4:
        report(image, program)
    for kind, count in sorted(jumps.items()):
        print(f"saltos indiretos {kind}: {count}")
    places("tabelas não reconhecidas", program, suspects)
    missing_places(program)
    return program


def from_table(code):
    """Whether the jump at the end takes its target from a list of 4-byte distances, as in jumptables.py. One of 8-byte
    addresses can be of functions; when it is not, report() counts addresses in the middle of functions."""
    if code[-1].op0_kind != OpKind.REGISTER:
        return False
    wanted = {code[-1].op0_register}
    for ins in reversed(code[:-1]):
        if not ins.op_count or ins.mnemonic == Mnemonic.LEA or ins.op0_kind != OpKind.REGISTER or RegisterExt.full_register(ins.op0_register) not in wanted:
            continue
        if ins.op_count > 1 and ins.op1_kind == OpKind.REGISTER:
            wanted.add(RegisterExt.full_register(ins.op1_register))
        elif ins.op_count > 1 and ins.op1_kind == OpKind.MEMORY:
            return ins.memory_index != Register.NONE and ins.memory_index_scale == 4
    return False


def places(title, program, found):
    """Where: only numbers, to look into a program without showing its code."""
    if found:
        print(f"{title}, por lugar (função, de onde ela veio: endereço):")
    for start, ip, *name in found[:MOST_PLACES]:
        print(f"  {start:#x}, {program.origin[start]}: {ip:#x}{''.join(' ' + n for n in name)}")
    if len(found) > MOST_PLACES:
        print(f"  e mais {len(found) - MOST_PLACES}")


def missing_places(program):
    """The instructions without a translation, by function."""
    found = {}
    for start, ip, name in program.missing:
        found.setdefault(start, []).append((ip, name))
    if found:
        print(f"instruções sem tradução, em {len(found)} funções (função, de onde ela veio: quantas, entre quais endereços, quais):")
    for start, rows in sorted(found.items())[:MOST_PLACES]:
        names = collections.Counter(name for _, name in rows).most_common()
        print(f"  {start:#x}, {program.origin[start]}: {len(rows)}, {rows[0][0]:#x} a {rows[-1][0]:#x}, " +
              ", ".join(f"{name} {count}" for name, count in names[:6]) + (" e outras" if len(names) > 6 else ""))
    if len(found) > MOST_PLACES:
        print(f"  e mais {len(found) - MOST_PLACES} funções")


def report(image, program):
    for module, base, tls in zip(image.ps4.modules, image.ps4.bases, image.ps4.tls):
        print(f"{module.name}: {ps4.TYPES[module.type]} do PS4 em {base:#x}, {module.size:#x} bytes"
              f"{f', {tls[1].size:#x} por thread' if tls else ''}; precisa de: {', '.join(module.needed) or 'nada'}")
        for s in module.segments:
            print(f"  segmento {s.type:#x}, permissões {s.flags:#x}: {s.address:#x}, {s.file_size:#x} no arquivo, {s.size:#x} na memória")
        tags = collections.Counter(tag for tag, _ in module.dynamic)
        print("  tabela dinâmica: " + ", ".join(f"{tag:#x}{f' ({count} vezes)' if count > 1 else ''}" for tag, count in sorted(tags.items())))
    print("relocações: " + (", ".join(f"{kind}: {count}" for kind, count in sorted(image.ps4.kinds.items())) or "nenhuma"))
    inside = sum(i.guest is not None for i in image.imports)
    print(f"imports: {len(image.imports)} ({inside} de um dos módulos, {sum(i.object for i in image.imports)} de dados)")
    outside = collections.Counter(i.name.split("#", 1)[1] for i in image.imports if i.guest is None)
    print("imports do sistema: " + (", ".join(f"{library}: {count}" for library, count in sorted(outside.items())) or "nenhum"))
    if program.not_functions:
        print(f"nomes sem tipo que não são de funções: {len(program.not_functions)}")
    if program.refused:
        among = sum(map(program.in_text, program.refused))
        print(f"endereços guardados que não são de funções: {len(program.refused)}, {among} no meio do código")
    middle = sum(program._inside_known(a) for a in image.relocations.values())
    if middle:
        print(f"endereços guardados que são do meio de uma função: {middle}")
    print("funções por origem: " + ", ".join(f"{origin}: {count}" for origin, count in collections.Counter(program.origin.values()).most_common()))


def main():
    parser = argparse.ArgumentParser(description="Traduz um programa x86-64 para C.")
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path, nargs="?")
    parser.add_argument("--with", type=Path, action="append", default=[], dest="modules", metavar="MODULE", help="módulo do PS4")
    parser.add_argument("--name", help="nome do programa no código C")
    parser.add_argument("--split", type=int, default=300, help="funções por arquivo")
    parser.add_argument("--watch", action="store_true", help="confere cada registrador enquanto o programa roda (só no PC, lento)")
    parser.add_argument("--check", action="store_true", help="só confere, sem gerar código")
    arguments = parser.parse_args()
    if arguments.check == (arguments.output is not None):
        parser.error("indique a pasta de saída ou --check")
    if arguments.name and not arguments.name.isidentifier():
        parser.error("--name tem que servir de nome em C")
    files = [(path.name, path.read_bytes()) for path in (arguments.input, *arguments.modules)]
    try:
        if arguments.modules or ps4.is_ps4(files[0][1]) or files[0][1][:4] == b"O\x15=\x1d":
            image = Image.from_ps4(files)
        else:
            image = Image.from_elf(files[0][1])
    except ValueError as problem:
        if not arguments.check or arguments.modules or files[0][1][:4] != b"\x7fELF":
            sys.exit(f"{arguments.input.name}: {problem}")
        image = Image.from_elf(files[0][1], only_code=True)
        print(f"{arguments.input.name}: {problem}\nSó as instruções foram conferidas: funções que só aparecem nas relocações ficam de fora.")
    if arguments.check:
        program = check(image)
    else:
        program = write(arguments.output, image, arguments.split, arguments.name, arguments.watch)
    instructions = sum(map(len, program.functions.values()))
    missing = program.translator.missing
    print(f"{len(program.functions)} funções, {instructions} instruções, {sum(missing.values())} sem tradução")
    for name, count in sorted(missing.items(), key=lambda item: -item[1]):
        print(f"  {name}: {count}")
    sys.exit(1 if missing else 0)


if __name__ == "__main__":
    main()
