# SPDX-License-Identifier: GPL-2.0-or-later
"""The PS4's executables: what their own dynamic table says, and how several of them become one image.

What is taken is a readable ELF (ET_SCE_EXEC, ET_SCE_DYNEXEC or ET_SCE_DYNAMIC), or the SELF that holds it in an
eboot.bin or .prx file when nothing in it is encrypted: there are no keys here, and nothing is decrypted. Every place
comes from the file and is checked before use.

The program goes first and each module after it. What a module exports is found by NID, library and module, as the
PS4 does. An import gets a slot after the modules: its address stands for the function, so the code can call it, keep
it and compare it. Who runs the image decides what is behind it (runtime/x64image.h). One difference from the PS4: a
module sees the real address of its own functions, so comparing it with what another module has for them says that
they are not the same.

Adapted from port/scripts/prepare.py, link_libc.py and link_modules.py of ps4_core, by HayatoG, with the rules for relocations and
thread-local storage of src/core/kernel/dynlib.cpp of shadPS4.
"""
import collections
import hashlib
import struct

PT_LOAD, PT_DYNAMIC, PT_TLS, PT_EH_FRAME = 1, 2, 7, 0x6474e550
PT_SCE_DYNLIBDATA, PT_SCE_PROCPARAM, PT_SCE_RELRO = 0x61000000, 0x61000001, 0x61000010
USED = {PT_LOAD, PT_DYNAMIC, PT_TLS, PT_EH_FRAME, PT_SCE_DYNLIBDATA, PT_SCE_PROCPARAM, PT_SCE_RELRO}
TYPES = {0xfe00: "programa", 0xfe10: "programa", 0xfe18: "módulo"}
DT_NEEDED, DT_INIT, DT_FINI = 1, 12, 13
DT_MODULE_INFO, DT_NEEDED_MODULE, DT_EXPORT_LIB, DT_IMPORT_LIB = 0x6100000d, 0x6100000f, 0x61000013, 0x61000015
DT_JMPREL, DT_PLTRELSZ, DT_RELA, DT_RELASZ = 0x61000029, 0x6100002d, 0x6100002f, 0x61000031
DT_STRTAB, DT_STRSZ, DT_SYMTAB, DT_SYMTABSZ = 0x61000035, 0x61000037, 0x61000039, 0x6100003f
RELOCATIONS = {0: "NONE", 1: "64", 2: "PC32", 5: "COPY", 6: "GLOB_DAT", 7: "JUMP_SLOT", 8: "RELATIVE", 16: "DTPMOD64",
               17: "DTPOFF64", 18: "TPOFF64", 21: "DTPOFF32", 23: "TPOFF32"}
STT_OBJECT, STT_FUNC, STT_TLS = 1, 2, 6
SHN_ABS, STB_WEAK = 0xfff1, 2
DIGITS = {c: i for i, c in enumerate("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-")}
SLOT, MODULE_ALIGN, LIMIT = 16, 1 << 16, 1 << 30

Segment = collections.namedtuple("Segment", "type flags offset address physical file_size size align")
Symbol = collections.namedtuple("Symbol", "name type binding section value size")
Relocation = collections.namedtuple("Relocation", "place kind symbol addend jump")


class Import:
    def __init__(self, name, is_object):
        self.name = name            # "NID#library"
        self.object = is_object     # data, not a function
        self.guest = None           # rva of the one that another module exports


def is_ps4(file):
    if file[:7] != b"\x7fELF\x02\x01\x01":
        return False
    headers, = struct.unpack_from("<Q", file, 0x20)
    count, = struct.unpack_from("<H", file, 0x38)
    return any(struct.unpack_from("<I", file, headers + i * 56)[0] == PT_SCE_DYNLIBDATA for i in range(count))


def part(data, offset, size, what):
    if offset < 0 or size < 0 or offset + size > len(data):
        raise ValueError(f"{what}: {offset:#x} com {size:#x} bytes passa do fim, {len(data):#x}")
    return data[offset:offset + size]


def is_self(file):
    return file[:4] == b"O\x15=\x1d"


def plain(file):
    """The ELF that a SELF holds. Any other file as it is."""
    if not is_self(file):
        return file
    count, = struct.unpack("<H", part(file, 24, 2, "arquivo SELF"))
    pieces = part(file, 32, count * 32, "lista de partes do SELF")
    start = 32 + count * 32
    header = part(file, start, 64, "ELF dentro do SELF")
    if header[:4] != b"\x7fELF":
        raise ValueError("arquivo SELF sem um ELF legível dentro: ele ainda está cifrado")
    headers, = struct.unpack_from("<Q", header, 32)
    amount, = struct.unpack_from("<H", header, 56)
    top = headers + amount * 56
    if headers != 64:
        raise ValueError(f"SELF: lista de segmentos em {headers:#x}")
    segments = [Segment(*fields) for fields in struct.iter_unpack("<IIQQQQQQ", part(file, start + headers, amount * 56, "lista de segmentos"))]
    end = max([top] + [s.offset + s.file_size for s in segments])
    if end > LIMIT:
        raise ValueError(f"o ELF dentro do SELF teria {end:#x} bytes")
    whole, there = bytearray(end), [(0, top)]
    whole[:top] = part(file, start, top, "ELF dentro do SELF")
    for flags, offset, size, _ in struct.iter_unpack("<QQQQ", pieces):
        if not flags & 0x800:  # the digests of another part
            continue
        if flags & 2:
            raise ValueError("arquivo SELF cifrado: é preciso o dump já decifrado do seu próprio console")
        if flags & 8:
            raise ValueError("arquivo SELF comprimido, que ainda não é lido")
        index = flags >> 20 & 0xfff
        if index >= amount:
            raise ValueError(f"SELF: parte do segmento {index}, que não existe")
        s = segments[index]
        if size != s.file_size:
            raise ValueError(f"SELF: segmento {index} com {size:#x} bytes, e não {s.file_size:#x}")
        whole[s.offset:s.offset + size] = part(file, offset, size, f"segmento {index} do SELF")
        there.append((s.offset, s.offset + size))
    for i, s in enumerate(segments):
        if s.type in USED and s.file_size and not any(a <= s.offset and s.offset + s.file_size <= b for a, b in there):
            raise ValueError(f"SELF incompleto: falta o segmento {i}")
    return bytes(whole)


def number(text):
    """Of a library or module, as it is in the names of symbols."""
    value = 0
    for c in text:
        value = value * 64 + DIGITS[c]
    return value


class Module:
    def __init__(self, name, file):
        self.name = name
        file = plain(file)
        if file[:7] != b"\x7fELF\x02\x01\x01" or len(file) < 64:
            raise ValueError("não é um ELF de 64 bits")
        self.type, machine = struct.unpack_from("<HH", file, 16)
        if self.type not in TYPES or machine != 62:
            raise ValueError(f"não é um programa nem um módulo do PS4: tipo {self.type:#x}, processador {machine}")
        self.entry, headers = struct.unpack_from("<QQ", file, 24)
        count, = struct.unpack_from("<H", file, 56)
        table = part(file, headers, count * 56, "lista de segmentos")
        self.segments = [Segment(*fields) for fields in struct.iter_unpack("<IIQQQQQQ", table)]
        self.loads = [s for s in self.segments if s.type in (PT_LOAD, PT_SCE_RELRO) and s.size]
        if not self.loads:
            raise ValueError("sem segmentos para carregar")
        self.size = max(s.address + s.size for s in self.loads)
        if self.size > LIMIT:
            raise ValueError(f"ocuparia {self.size:#x} bytes")
        self.data = bytearray(self.size)
        for s in self.loads:
            if s.file_size > s.size:
                raise ValueError(f"segmento em {s.address:#x} com mais bytes no arquivo do que na memória")
            self.data[s.address:s.address + s.file_size] = part(file, s.offset, s.file_size, f"segmento em {s.address:#x}")
        self.tls = self.one(PT_TLS)
        parameters = self.one(PT_SCE_PROCPARAM)
        self.parameters = parameters.address if parameters else 0
        self.unwind = self.one(PT_EH_FRAME)
        self.read_dynamic(file)
        # The same for the same module, whoever made the file: a SELF, or an ELF with other things around
        mark = hashlib.sha256(struct.pack("<HQ", self.type, self.entry))
        for s in sorted(s for s in self.segments if s.type in USED and s.size):
            mark.update(struct.pack("<IIQQQ", s.type, s.flags, s.address, s.file_size, s.size) + part(file, s.offset, s.file_size, "segmento"))
        self.mark = mark.hexdigest()

    def one(self, kind):
        return next((s for s in self.segments if s.type == kind and s.size), None)

    def mapped(self, address, size):
        return any(s.address <= address and address + size <= s.address + s.size for s in self.loads)

    def read_dynamic(self, file):
        dynamic, own = self.one(PT_DYNAMIC), next((s for s in self.segments if s.type == PT_SCE_DYNLIBDATA), None)
        if dynamic is None or own is None:
            raise ValueError("sem tabela dinâmica do PS4")
        self.dynamic = []
        entries = part(file, dynamic.offset, dynamic.file_size, "tabela dinâmica")
        for tag, value in struct.iter_unpack("<QQ", entries[:len(entries) // 16 * 16]):
            if tag == 0:
                break
            self.dynamic.append((tag, value))
        tags = dict(self.dynamic)
        tables = part(file, own.offset, own.file_size, "tabelas do PS4")

        def table(place, size, what, item=1):
            if tags.get(size, 0) % item:
                raise ValueError(f"{what}: tamanho {tags[size]:#x}")
            return part(tables, tags.get(place, 0), tags.get(size, 0), what)

        strings = table(DT_STRTAB, DT_STRSZ, "nomes")

        def string(at):
            end = strings.find(b"\0", at)
            if end < 0:
                raise ValueError(f"nome em {at:#x} passa do fim")
            return strings[at:end].decode("utf-8", "replace")

        def names(*kinds):
            return {value >> 48: string(value & 0xffffffff) for tag, value in self.dynamic if tag in kinds}

        self.libraries = names(DT_EXPORT_LIB, DT_IMPORT_LIB)
        self.modules = names(DT_MODULE_INFO, DT_NEEDED_MODULE)
        self.needed = [string(value) for tag, value in self.dynamic if tag == DT_NEEDED]
        self.start, self.stop = tags.get(DT_INIT), tags.get(DT_FINI)
        self.symbols = [Symbol(string(name), info & 15, info >> 4, section, value, size) for name, info, _, section, value, size
                        in struct.iter_unpack("<IBBHQQ", table(DT_SYMTAB, DT_SYMTABSZ, "símbolos", 24))]
        self.relocations = []
        for place, size, jump in ((DT_RELA, DT_RELASZ, False), (DT_JMPREL, DT_PLTRELSZ, True)):
            for where, info, addend in struct.iter_unpack("<QQq", table(place, size, "relocações", 24)):
                kind, symbol = info & 0xffffffff, info >> 32
                if symbol >= max(len(self.symbols), 1):
                    raise ValueError(f"relocação em {where:#x}: símbolo {symbol} não existe")
                if kind and not self.mapped(where, 4 if kind in (2, 21, 23) else 8):
                    raise ValueError(f"relocação em {where:#x}: fora da memória do módulo")
                self.relocations.append(Relocation(where, kind, symbol, addend, jump))

        if self.type == 0xfe00 and not any(r.kind == 8 for r in self.relocations):
            raise ValueError("programa de endereço fixo: não diz onde guarda endereços, e aqui ele fica em outro lugar")

    def identity(self, symbol):
        """(NID, library, module), or None for a symbol without them."""
        parts = symbol.name.split("#")
        if len(parts) != 3 or not set(parts[1] + parts[2]) <= DIGITS.keys():
            return None
        library, module = self.libraries.get(number(parts[1])), self.modules.get(number(parts[2]))
        if library is None or module is None:
            raise ValueError(f"símbolo {symbol.name}: biblioteca ou módulo que a tabela não traz")
        return parts[0], library, module


class Linked:
    """`files`: [(name, bytes)], the program first. What Image needs, with each address already in the whole image."""

    def __init__(self, files):
        self.modules, self.bases, size, kinds = [], [], 0, collections.Counter()
        for name, file in files:
            try:
                module = Module(name, file)
            except (ValueError, struct.error) as problem:
                raise ValueError(f"{name}: {problem}" if len(files) > 1 else str(problem)) from problem
            self.modules.append(module)
            self.bases.append(size)
            size = (size + module.size + MODULE_ALIGN - 1) & -MODULE_ALIGN
        self.data = bytearray(size)
        self.imports, self.relocations, self.objects, self.fixed, self.symbols = [], {}, [], {}, {}
        self.functions, self.untyped = set(), set()  # exported ones, and what does not say whether it is one
        self.tls = []  # for each module: (distance from its block to the thread pointer, its segment) or None
        self.kinds = kinds
        self.slots = size
        distance, exports = 0, {}
        for module, base in zip(self.modules, self.bases):
            self.data[base:base + module.size] = module.data
            if module.tls:
                align = max(module.tls.align, 1)
                distance = (distance + module.tls.size + align - 1) // align * align
            self.tls.append((distance, module.tls) if module.tls else None)
            for symbol in module.symbols:
                identity = module.identity(symbol) if symbol.section and symbol.binding else None
                if identity:
                    exports.setdefault(identity, (module, symbol))
                    if symbol.type != STT_TLS and symbol.section != SHN_ABS:
                        self.symbols.setdefault("#".join(identity[:2]), base + symbol.value)
                    if symbol.type not in (STT_TLS, STT_OBJECT) and symbol.section != SHN_ABS:
                        (self.functions if symbol.type == STT_FUNC else self.untyped).add(base + symbol.value)
        index = {}

        def exported(identity):
            if identity and identity not in exports and identity[1] == "libSceLibcInternal":
                identity = identity[0], "libc", "libc"  # the system's own libc, which the game's can replace
            return exports.get(identity)

        def imported(module, symbol):
            identity = module.identity(symbol)
            if identity is None:
                raise ValueError(f"{module.name}: import sem NID: {symbol.name!r}")
            if identity not in index:
                index[identity] = len(self.imports)
                found = exported(identity)
                self.imports.append(Import("#".join(identity[:2]), (found[1] if found else symbol).type == STT_OBJECT))
                if found:
                    self.imports[-1].guest = self.bases[self.modules.index(found[0])] + found[1].value
            return index[identity]

        for number_of, (module, base) in enumerate(zip(self.modules, self.bases)):
            for r in module.relocations:
                kinds[RELOCATIONS.get(r.kind, str(r.kind))] += 1
                symbol = module.symbols[r.symbol] if module.symbols else None
                addend, place = 0 if r.kind in (6, 7) else r.addend, base + r.place
                if r.kind == 0:
                    continue
                if r.kind == 8:
                    self.point(place, base + r.addend)
                elif r.kind in (1, 6, 7) and symbol.section == SHN_ABS:
                    self.write(place, symbol.value + addend)
                elif r.kind in (1, 6, 7) and symbol.section:
                    self.point(place, base + symbol.value + addend, fixed=r.jump)
                elif r.kind in (1, 6, 7) and symbol.binding == STB_WEAK and module.identity(symbol) is None:
                    self.write(place, 0)  # module_start and module_stop of a module that does not have them
                elif r.kind in (1, 6, 7) and (found := exported(module.identity(symbol))) and found[1].section == SHN_ABS:
                    self.write(place, found[1].value + addend)
                elif r.kind in (1, 6, 7):
                    n = imported(module, symbol)
                    if not self.imports[n].object:
                        self.point(place, self.slot(n) + addend, fixed=r.jump)
                    elif self.imports[n].guest is not None:
                        self.point(place, self.imports[n].guest + addend)
                    else:
                        self.objects.append((place, n, addend))
                elif r.kind in (16, 17, 18):
                    owner, value = number_of, symbol.value
                    if symbol.name and not symbol.section:
                        found = exported(module.identity(symbol))
                        if not found:
                            raise ValueError(f"{module.name}: variável de thread de outro módulo: {symbol.name}")
                        owner, value = self.modules.index(found[0]), found[1].value
                    if self.tls[owner] is None:
                        raise ValueError(f"{module.name}: variável de thread em {r.place:#x}, mas o módulo não tem essa memória")
                    before, = struct.unpack_from("<Q", self.data, place)
                    self.write(place, {16: before + owner + 1, 17: before + value + r.addend,
                                       18: value + r.addend - self.tls[owner][0]}[r.kind])
                else:
                    raise ValueError(f"{module.name}: relocação {RELOCATIONS.get(r.kind, r.kind)} em {r.place:#x}, que ainda não é feita")
        self.data += b"\xcc" * (SLOT * len(self.imports))

    def slot(self, n):
        return self.slots + SLOT * n

    def write(self, place, value):
        struct.pack_into("<Q", self.data, place, value & (1 << 64) - 1)

    def point(self, place, target, fixed=False):
        """The address of `target` goes to `place`. `fixed`: nothing else is ever written there."""
        if not 0 <= target <= self.slots + SLOT * len(self.imports):
            raise ValueError(f"relocação em {place:#x} para fora da imagem: {target:#x}")
        self.relocations[place] = target
        self.write(place, target)
        if fixed:
            self.fixed[place] = target
