#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The reader of the PS4's format with files that are wrong: each one is refused and says why. test_reader.py FOLDER
(with the files of build.sh)"""
import random
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "recomp"))
import make_ps4
import ps4
import recomp
from iced_x86 import Decoder

PROGRAM, MODULE = ((Path(sys.argv[1]) / name).read_bytes() for name in ("ps4_program.elf", "ps4_module.elf"))
PT_SCE_DYNLIBDATA, RELA, RELASZ, STRSZ, SYMTABSZ, IMPORT_LIB = 0x61000000, 0x6100002f, 0x61000031, 0x61000037, 0x6100003f, 0x61000015


def segment(data, kind):
    """Where its header is, and its place in the file."""
    headers, = struct.unpack_from("<Q", data, 32)
    count, = struct.unpack_from("<H", data, 56)
    at = next(headers + i * 56 for i in range(count) if struct.unpack_from("<I", data, headers + i * 56)[0] == kind)
    return at, struct.unpack_from("<Q", data, at + 8)[0]


def tag(data, wanted):
    """Where its value is."""
    at = segment(data, 2)[1]
    while struct.unpack_from("<Q", data, at)[0] != wanted:
        at += 16
    return at + 8


def changed(data, at, value, form="<Q"):
    data = bytearray(data)
    struct.pack_into(form, data, at, value)
    return bytes(data)


def first_relocation(data, kind):
    at = segment(data, PT_SCE_DYNLIBDATA)[1] + struct.unpack_from("<Q", data, tag(data, RELA))[0]
    while struct.unpack_from("<I", data, at + 8)[0] != kind:
        at += 24
    return at


def refused(files, *words):
    try:
        ps4.Linked(files)
    except ValueError as problem:
        assert all(word in str(problem) for word in words), (words, str(problem))
    else:
        raise AssertionError(f"aceito: {words}")


def alone(data, *words):
    refused([("x", data)], *words)


both = [("program", PROGRAM), ("module", MODULE)]
linked = ps4.Linked(both)
assert [i.name.split("#")[1] for i in linked.imports].count("host") == len(linked.imports) - 7, [i.name for i in linked.imports]
assert all((i.guest is not None) == i.name.endswith("#module") for i in linked.imports)
assert linked.bases == [0, ps4.MODULE_ALIGN] and linked.modules[0].needed == ["host.prx", "module.prx"]

# The same two inside a SELF, as in an eboot.bin: nothing changes in what is read
boxed = [(name, make_ps4.pack(data)) for name, data in both]
opened = ps4.Linked(boxed)
assert opened.data == linked.data and opened.relocations == linked.relocations and opened.bases == linked.bases
assert [m.mark for m in opened.modules] == [m.mark for m in linked.modules] and len({m.mark for m in linked.modules}) == 2
byte = segment(MODULE, 1)[1] + 0x100
assert ps4.Module("x", changed(MODULE, byte, MODULE[byte] ^ 1, "<B")).mark != linked.modules[1].mark
assert ps4.Module("x", MODULE + b"anything").mark == linked.modules[1].mark
BOX = boxed[1][1]
parts, = struct.unpack_from("<H", BOX, 24)
inside = 32 + parts * 32
alone(b"O\x15=\x1d" + bytes(100), "SELF")
alone(BOX[:20], "SELF")
alone(BOX[:-40], "SELF", "passa do fim")
alone(make_ps4.pack(MODULE, 2), "SELF cifrado")
alone(make_ps4.pack(MODULE, 8), "SELF comprimido")
alone(changed(BOX, inside, 0, "<I"), "ainda está cifrado")
alone(changed(BOX, 32 + 32, 0x800 | 99 << 20), "segmento 99", "não existe")
alone(changed(BOX, 32 + 32, 0), "SELF incompleto")
alone(changed(BOX, 32 + 32 + 16, 5), "SELF: segmento")
alone(b"MZ" + bytes(100), "não é um ELF")
alone(changed(MODULE, 16, 3, "<H"), "nem um módulo do PS4")
no_relative = changed(changed(MODULE, tag(MODULE, RELASZ), 0), 16, 0xfe00, "<H")
alone(no_relative, "endereço fixo")
alone(MODULE[:200], "lista de segmentos", "passa do fim")
alone(MODULE[:-40], "tabelas do PS4", "passa do fim")
alone(changed(MODULE, segment(MODULE, 2)[0], 0, "<I"), "sem tabela dinâmica")
alone(changed(MODULE, segment(MODULE, 1)[0] + 40, 1 << 40), "ocuparia")
alone(changed(MODULE, segment(MODULE, 1)[0] + 40, 1), "mais bytes no arquivo")
alone(changed(MODULE, tag(MODULE, RELA), 1 << 32), "relocações", "passa do fim")
alone(changed(MODULE, tag(MODULE, RELASZ), 25), "relocações: tamanho")
alone(changed(MODULE, tag(MODULE, STRSZ), 10), "nome", "passa do fim")
alone(changed(MODULE, tag(MODULE, SYMTABSZ), 48), "símbolo", "não existe")
alone(changed(MODULE, tag(MODULE, IMPORT_LIB) + 6, 50, "<H"), "biblioteca ou módulo")
relative = first_relocation(MODULE, 8)
alone(changed(MODULE, relative, 0x5000), "fora da memória")
alone(changed(MODULE, relative, 0x2000), "fora da memória")  # between two segments
alone(changed(MODULE, relative + 16, 1 << 33), "para fora da imagem")
alone(changed(MODULE, relative + 8, 5, "<I"), "COPY", "ainda não é feita")
alone(changed(MODULE, relative + 8, 77, "<I"), "relocação 77")
alone(changed(MODULE, segment(MODULE, 7)[0], 0, "<I"), "variável de thread")
alone(PROGRAM, "variável de thread de outro módulo")
refused([both[0], ("outro.prx", MODULE[:-40])], "outro.prx: tabelas do PS4")

# The jumps of a switch, and not the ones of a list of functions or of an object
for code, expected in (("4863048e4801c8ffe0", True),            # movsxd rax, [rsi+rcx*4]; add rax, rcx; jmp rax
                       ("4863048e488d0d000000004801c8ffe0", True),  # with a lea of the table before the add
                       ("488b04ceffe0", False), ("488b07488b4010ffe0", False), ("ff24ce", False)):
    assert recomp.from_table(list(Decoder(64, bytes.fromhex(code)))) == expected, code

# module_stop of a module without one: a weak symbol with no NID is 0, and any other without a NID is refused
half = next(i for i, s in enumerate(linked.modules[1].symbols) if s.type == 2 and not s.section and s.name.split("#")[1:] == ["C", "B"])
blob = segment(MODULE, PT_SCE_DYNLIBDATA)[1]
at = blob + struct.unpack_from("<Q", MODULE, tag(MODULE, 0x61000039))[0] + half * 24
plain = changed(MODULE, at, struct.unpack_from("<Q", MODULE, tag(MODULE, IMPORT_LIB))[0] & 0xffffffff, "<I")  # its library's name
refused([both[0], ("module", plain)], "import sem NID", "'host'")
weak = ps4.Linked([both[0], ("module", changed(plain, at + 4, 0x22, "<B"))])
places = [weak.bases[1] + r.place for r in weak.modules[1].relocations if r.symbol == half and r.kind == 7]
assert places and all(weak.data[p:p + 8] == bytes(8) and p not in weak.relocations and p not in weak.fixed for p in places)

# What a module wants from the system's own libc comes from the game's, when it is there
here = Path(sys.argv[1])
host, module_so, program_so = (make_ps4.Elf((here / f"ps4_{name}.so").read_bytes()) for name in ("host", "module", "program"))
names = {name: {s[0] for s in elf.symbols if s[3]} for name, elf in (("host", host), ("libSceLibcInternal", module_so))}
system = make_ps4.convert(program_so, "program", 0xfe10, names)
libc, other = (make_ps4.convert(module_so, name, 0xfe18, {"host": names["host"]}) for name in ("libc", "other"))
assert sum(i.guest is not None for i in ps4.Linked([("program", system), ("libc", libc)]).imports) == 7
refused([("program", system), ("other", other)], "variável de thread de outro módulo")

# A table after a call that does not return is not code; after __stack_chk_fail there is never any
import functions
SWITCH = bytes.fromhex("4883ff03 7729 488d0527000000 48630cb8 4801c1 ffe1"  # cmp rdi, 3; ja; lea rax, [table]; ...; jmp rcx
                       "b801000000c3 b802000000c3 b803000000c3 b804000000c3 90 e810000000")  # 4 cases; a call
TABLE = struct.pack("<4i", *(22 + i * 6 - 52 for i in range(4)))
program = functions.Program(functions.Image(SWITCH + TABLE + b"\xc3", [(0, 69)], {0: 68, 68: 1}))
assert program.translator.jump_tables == {20: [22, 28, 34, 40]}, program.translator.jump_tables
assert [i.ip for i in program.functions[0]][-1] == 47 and set(program.functions) == {0, 68}, program.functions
LATER = bytes.fromhex("4883ff03 7603 752b c3 488d0528000000 48630cb8 4801c1 ffe1"  # here the call is read before the jump
                      "b801000000c3 b802000000c3 b803000000c3 b804000000c3 9090 e810000000")
program = functions.Program(functions.Image(LATER + struct.pack("<4i", *(i * 6 - 31 for i in range(4))) + b"\xc3", [(0, 73)], {0: 72, 72: 1}))
assert program.translator.jump_tables == {23: [25, 31, 37, 43]} and program.functions[0][-1].ip == 51, program.functions
# A case that ends with a jump to a method of an object, with the register of the switch: it is not one more switch
METHOD = bytes.fromhex("83fe01 771f 488d051c000000 48630cb0 4801c1 ffe1"  # cmp esi, 1; ja; lea rax, [table]; ...; jmp rcx
                       "488b0f 488b4940 ffe1 b801000000c3 c3 909090")  # mov rcx, [rdi]; mov rcx, [rcx+0x40]; jmp rcx; the other; the end
program = functions.Program(functions.Image(METHOD + struct.pack("<2i", 21 - 40, 30 - 40), [(0, 48)], {0: 37}))
assert program.translator.jump_tables == {19: [21, 30]}, program.translator.jump_tables
text = program.translate(0)
assert text.count("switch (") == text.count("salto fora da tabela") == 1 and text.count("x64_dispatch(ctx, target)") == 1, text
CALLS = bytes.fromhex("e80b000000 b801000000c3 9090909090 ff2500000000") + bytes(8)  # call stub; mov eax, 1; ret; stub: jmp [place]
for nid, last in (("Ou3iL1abvng", 0), ("AAAAAAAAAAA", 10)):
    image = functions.Image(CALLS + bytes(ps4.SLOT), [(0, 22)], {0: 16})
    image.imports, image.slots, image.fixed = [ps4.Import(nid + "#x", False)], 30, {22: 30}
    assert functions.Program(image).functions[0][-1].ip == last, nid

# Damaged anywhere in its tables: refused or read, but never anything else
random.seed(1)
places = [(*segment(MODULE, 1)[:1], 560)] + [(segment(MODULE, kind)[1], struct.unpack_from("<Q", MODULE, segment(MODULE, kind)[0] + 32)[0])
                                            for kind in (2, PT_SCE_DYNLIBDATA)]
said_no = 0
for _ in range(3000):
    start, size = random.choice(places)
    data = bytearray(MODULE)
    for _ in range(random.choice((1, 1, 4))):
        data[start + random.randrange(size)] = random.choice((0, 1, 0x7f, 0x80, 0xff, random.randrange(256)))
    try:
        ps4.Linked([both[0], ("module", bytes(data))])
    except ValueError:
        said_no += 1
assert 500 < said_no < 3000, said_no
for _ in range(3000):
    data = bytearray(BOX)
    for _ in range(random.choice((1, 1, 4))):
        data[4 + random.randrange(inside + 56 * 8)] = random.choice((0, 1, 0x7f, 0x80, 0xff, random.randrange(256)))
    try:
        ps4.Linked([both[0], ("module", bytes(data))])
    except ValueError:
        pass


def run(*arguments):
    done = subprocess.run([sys.executable, ROOT / "recomp/recomp.py", *arguments], capture_output=True, encoding="utf-8")
    assert "Traceback" not in done.stderr, done.stderr
    return done.returncode, done.stdout + done.stderr


with tempfile.TemporaryDirectory() as folder:
    folder = Path(folder)
    program, module, broken, output = (folder / name for name in ("program.elf", "module.elf", "broken.elf", "c"))
    program.write_bytes(PROGRAM), module.write_bytes(MODULE), broken.write_bytes(changed(MODULE, relative + 8, 5, "<I"))
    code, text = run(program, "--check", "--with", module)
    for wanted in (" 0 sem tradução", "module.elf: módulo do PS4 em 0x10000", "TPOFF64: 1", "imports: 15 (7 de um dos módulos, 3 de dados)",
                   "imports do sistema: host: 8", "segmento 0x61000000", "0x6100000f (2 vezes)",
                   "não são de funções: 2, 2 no meio do código\n",
                   "endereço guardado: 1\n", "nome sem tipo: 1", "nomes sem tipo que não são de funções: 1\n", "saltos indiretos de import: 13"):
        assert code == 0 and wanted in text, (wanted, text)
    code, text = run(broken, output)
    assert code and "ainda não é feita" in text and not output.exists(), text
    code, text = run(broken, "--check")  # the instructions do not depend on it
    assert code == 0 and "Só as instruções" in text and " 0 sem tradução" in text, text
    assert run(program, output, "--name", "1x")[0] == 2 and run(program)[0] == 2
print(f"leitor: ok, {said_no} de 3000 arquivos estragados recusados")
