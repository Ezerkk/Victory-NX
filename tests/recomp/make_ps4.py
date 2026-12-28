#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Puts a linked x86-64 ELF in the PS4's format, with names made up here, to test the reader without any file of a PS4.

make_ps4.py INPUT OUTPUT --name NAME (--program | --module) [--import NAME=LIBRARY.so]... [--header NAMES.h] [--real LIST.inc]

With --real, the functions of the system that are in the list (tests/all_imports.inc) have the names of the PS4.
"""
import argparse
import base64
import hashlib
import re
import struct
from pathlib import Path

ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"
PT_LOAD, PT_DYNAMIC, PT_GNU_STACK, PT_GNU_RELRO = 1, 2, 0x6474e551, 0x6474e552


real = {}


def nid(name):
    """Not the PS4's, unless --real has it: any 11 characters will do."""
    return real.get(name) or base64.b64encode(hashlib.sha256(name.encode()).digest()[:8], b"+-").decode()[:11]


def digits(value):
    return (digits(value // 64) if value > 63 else "") + ALPHABET[value % 64]


class Elf:
    def __init__(self, data):
        self.data = data
        self.headers, = struct.unpack_from("<Q", data, 0x20)
        count, = struct.unpack_from("<H", data, 0x38)
        self.segments = [list(struct.unpack_from("<IIQQQQQQ", data, self.headers + i * 56)) for i in range(count)]
        dynamic = next(s for s in self.segments if s[0] == PT_DYNAMIC)
        self.tags = {}
        for tag, value in struct.iter_unpack("<QQ", data[dynamic[2]:dynamic[2] + dynamic[5]]):
            if tag == 0:
                break
            self.tags[tag] = value
        count, = struct.unpack("<I", self.at(self.tags[4] + 4, 4))  # DT_HASH
        self.symbols = []
        for name, info, other, section, value, size in struct.iter_unpack("<IBBHQQ", self.at(self.tags[6], count * 24)):
            self.symbols.append((self.string(name), info, other, section, value, size))

    def at(self, address, size):
        offset = next(s[2] + address - s[3] for s in self.segments if s[0] == PT_LOAD and s[3] <= address < s[3] + s[5])
        return self.data[offset:offset + size]

    def string(self, name):
        text = self.at(self.tags[5] + name, 256)
        return text[:text.index(b"\0")].decode()

    def relocations(self, place, size):
        return self.at(self.tags[place], self.tags[size]) if place in self.tags else b""


def convert(elf, name, kind, libraries):
    """`libraries`: {name: names that it has}"""
    strings, dynamic = bytearray(b"\0"), []

    def string(text):
        strings.extend(text.encode() + b"\0")
        return len(strings) - len(text.encode()) - 1

    # Numbers of one digit and of two, not the same for a library and its module
    numbers = {library: (i * 67 + 2, i * 70 + 1) for i, library in enumerate(libraries)}
    dynamic.append((0x6100000d, string(name) | 1 << 32))
    dynamic.append((0x61000013, string(name) | 1 << 32 | 1 << 48))
    for library, (number, module) in numbers.items():
        dynamic.append((1, string(library + ".prx")))
        dynamic.append((0x6100000f, string(library) | 1 << 32 | module << 48))
        dynamic.append((0x61000015, string(library) | 1 << 32 | number << 48))
    symbols = bytearray()
    for symbol, info, other, section, value, size in elf.symbols:
        if symbol and section:
            symbol = f"{nid(symbol)}#{digits(1)}#{digits(0)}"
        elif symbol:
            number, module = numbers[next(library for library, names in libraries.items() if symbol in names)]
            symbol = f"{nid(symbol)}#{digits(number)}#{digits(module)}"
        symbols += struct.pack("<IBBHQQ", string(symbol) if symbol else 0, info, other, section, value, size)
    tables = bytearray(b"\0" * 16)
    for place, size, content in ((0x61000035, 0x61000037, strings), (0x61000039, 0x6100003f, symbols),
                                 (0x6100002f, 0x61000031, elf.relocations(7, 8)), (0x61000029, 0x6100002d, elf.relocations(23, 2))):
        dynamic += [(place, len(tables)), (size, len(content))]
        tables += content + b"\0" * (-len(content) % 16)
    dynamic += [(tag, elf.tags[tag]) for tag in (12, 13) if tag in elf.tags] + [(0x61000033, 24), (0x6100003b, 24), (0, 0)]

    data = bytearray(elf.data) + b"\0" * (-len(elf.data) % 16)
    packed = b"".join(struct.pack("<QQ", *entry) for entry in dynamic)
    places = {PT_DYNAMIC: (PT_DYNAMIC, len(data), packed), PT_GNU_STACK: (0x61000000, len(data) + len(packed), tables)}
    relro = next(s[3] for s in elf.segments if s[0] == PT_GNU_RELRO)
    address = {symbol[0]: symbol[4] for symbol in elf.symbols}.get("guest_parameters")
    for i, segment in enumerate(map(list, elf.segments)):
        if segment[0] in places:
            segment[0], segment[2], content = places[segment[0]]
            segment[3:7] = 0, 0, len(content), len(content)
        elif segment[0] == PT_LOAD and segment[3] == relro:
            segment[0] = 0x61000010
        elif segment[0] == PT_GNU_RELRO:
            segment[0] = 0
            if address is not None:
                segment[0], segment[3:7] = 0x61000001, (address, address, 16, 16)
        struct.pack_into("<IIQQQQQQ", data, elf.headers + i * 56, *segment)
    struct.pack_into("<H", data, 16, kind)
    if kind == 0xfe18:
        struct.pack_into("<Q", data, 24, 0)
    return bytes(data + packed + tables)


def pack(elf, flags=0):
    """The SELF of an eboot.bin or .prx, as readable dumps have it. `flags`: more of them, for the parts with content"""
    headers, = struct.unpack_from("<Q", elf, 32)
    count, = struct.unpack_from("<H", elf, 56)
    top = headers + count * 56
    segments = [struct.unpack_from("<IIQQQQQQ", elf, headers + i * 56) for i in range(count)]
    wanted = [i for i, s in enumerate(segments) if s[0] in (PT_LOAD, 0x61000010, 0x61000000, PT_DYNAMIC) and s[5]]
    parts, content = bytearray(), bytearray()
    at = (32 + len(wanted) * 64 + top + 64 + 15) & -16
    for n, i in enumerate(wanted):
        digests, data = bytes(32), elf[segments[i][2]:segments[i][2] + segments[i][5]]
        parts += struct.pack("<QQQQ", (n * 2 + 1) << 20 | 0x10005, at + len(content), len(digests), len(digests))
        content += digests
        parts += struct.pack("<QQQQ", i << 20 | 0x2800 | flags, at + len(content), len(data), len(data))
        content += data + bytes(-len(data) % 16)
    head = b"O\x15=\x1d" + struct.pack("<BBBBIHHQHHI", 0, 1, 1, 0x12, 0x101, at, 0, at + len(content), len(wanted) * 2, 0x22, 0)
    head += parts + elf[:top]
    return bytes(head + bytes(at - len(head)) + content)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--name", required=True)
    parser.add_argument("--program", action="store_const", const=0xfe10, dest="kind")
    parser.add_argument("--module", action="store_const", const=0xfe18, dest="kind")
    parser.add_argument("--import", action="append", default=[], dest="imports")
    parser.add_argument("--header", type=Path)
    parser.add_argument("--self", action="store_true", help="dentro de um SELF, como num eboot.bin")
    parser.add_argument("--real", type=Path)
    arguments = parser.parse_args()
    if arguments.real:
        real.update((name, code) for code, name in re.findall(r'X\("(.{11})#\w+", "(\w+)"', arguments.real.read_text("utf-8")))
    libraries = {}
    for item in arguments.imports:
        name, path = item.split("=", 1)
        libraries[name] = {symbol[0] for symbol in Elf(Path(path).read_bytes()).symbols if symbol[3]}
    elf = Elf(arguments.input.read_bytes())
    made = convert(elf, arguments.name, arguments.kind, libraries)
    arguments.output.write_bytes(pack(made) if arguments.self else made)
    if arguments.header:
        everything = {**libraries, arguments.name: {symbol[0] for symbol in elf.symbols if symbol[3]}}
        arguments.header.write_text("".join(f'#define NID_{symbol} "{nid(symbol)}#{library}"\n' for library, names in everything.items()
                                            for symbol in sorted(names)), "utf-8")


if __name__ == "__main__":
    main()
