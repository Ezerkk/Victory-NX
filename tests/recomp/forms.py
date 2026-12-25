#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Writes cases*.c: one small test for each form of each instruction the translator knows.

forms.py OUTPUT_FOLDER

The instructions are assembled here, from the list of forms of iced-x86: nothing comes from any program. Each case has
the bytes, for the real CPU, and the translation, for the test. The idea of comparing the two one form at a time is
from tools/x64recomp/tests/difftest.py of OlympusPort, by KaueSantosOFC.
"""
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
from iced_x86 import (CpuidFeature, Decoder, Encoder, EncodingKind, Instruction, InstructionInfoFactory, Mnemonic, OpAccess,  # noqa: E402
                      OpCodeInfo, OpCodeOperandKind, OpKind, Register, RflagsBits)
import fpu  # noqa: E402
import instructions as integer  # noqa: E402
import order  # noqa: E402
import registers  # noqa: E402
import simd  # noqa: E402

M, K = Mnemonic, OpCodeOperandKind
FLAG_BITS = {RflagsBits.CF: 0x1, RflagsBits.PF: 0x4, RflagsBits.ZF: 0x40, RflagsBits.SF: 0x80, RflagsBits.DF: 0x400, RflagsBits.OF: 0x800}
ALL_FLAGS = 0xcc5
PARTS = 6
LEGACY = "RAX RCX RDX RBX RBP RSI RDI".split()
NEW = [f"R{i}" for i in range(8, 16)]


def by_size(bits):
    if bits == 64:
        return [getattr(Register, n) for n in LEGACY + NEW]
    if bits == 32:
        return [getattr(Register, n) for n in ["E" + n[1:] for n in LEGACY] + [n + "D" for n in NEW]]
    if bits == 16:
        return [getattr(Register, n) for n in [n[1:] for n in LEGACY] + [n + "W" for n in NEW]]
    return [getattr(Register, n) for n in "AL CL DL BL BPL SIL DIL".split() + [n + "L" for n in NEW]]


HIGH = [Register.AH, Register.CH, Register.DH, Register.BH]
POOL = {8: by_size(8), 16: by_size(16), 32: by_size(32), 64: by_size(64),
        "x": list(simd.XMM), "y": list(simd.YMM)}
BASES = [getattr(Register, n) for n in "RBX RBP RSI RDI R8 R9 R12 R13 R14 R15".split()]
FIXED = {K.AL: Register.AL, K.AX: Register.AX, K.EAX: Register.EAX, K.RAX: Register.RAX, K.CL: Register.CL}
IMMEDIATE = {K.IMM8: OpKind.IMMEDIATE8, K.IMM8_CONST_1: OpKind.IMMEDIATE8, K.IMM16: OpKind.IMMEDIATE16, K.IMM32: OpKind.IMMEDIATE32,
             K.IMM64: OpKind.IMMEDIATE64, K.IMM8SEX16: OpKind.IMMEDIATE8TO16, K.IMM8SEX32: OpKind.IMMEDIATE8TO32,
             K.IMM8SEX64: OpKind.IMMEDIATE8TO64, K.IMM32SEX64: OpKind.IMMEDIATE32TO64}


def pool_of(kind):
    name = integer.names(K)[kind]
    for prefix, pool in (("R8_", 8), ("R16_", 16), ("R32_", 32), ("R64_", 64), ("XMM_", "x"), ("YMM_", "y")):
        if name.startswith(prefix):
            return pool
    return None


KIND_NAME = integer.names(K)
MEMORY_KINDS = {k for k, n in KIND_NAME.items() if n.endswith("_OR_MEM") or n == "MEM"}

# Not here: control flow and the stack pointer are in programs.c; the others have no result to compare
SKIP = {M.JMP, M.CALL, M.RET, M.LOOP, M.LOOPE, M.LOOPNE, M.JRCXZ, M.JECXZ, M.POPFQ, M.STMXCSR, M.VSTMXCSR, M.LDMXCSR, M.VLDMXCSR,
        M.PAUSE, *integer.STOPS, *integer.NOTHING, *integer.FENCES}
SHIFTS = {M.SHL, M.SAL, M.SHR, M.SAR, M.ROL, M.ROR, M.RCL, M.RCR, M.SHLD, M.SHRD}
APPROXIMATE = {"RCPPS", "RCPSS", "RSQRTPS", "RSQRTSS"}
NAN_MAKERS = ("ADD", "SUB", "MUL", "DIV", "SQRT", "HADD", "HSUB", "CVT", "ROUND", "MIN", "MAX")
UNTRANSLATED = set()  # forms that this makes of instructions that have a translation, without one
NONE, COUNT, REPEAT, ALIGNED, DIVIDE, DIVIDE_SIGNED, REMAINDER = range(7)  # `prepare` of runner.h


def memory_operand(ins, rng, base, index, aligned):
    ins.memory_base = base
    displacement = rng.randrange(-3, 4) * 32 + (0 if aligned else rng.randrange(32))
    if index is not None:
        ins.memory_index, ins.memory_index_scale = index, rng.choice((1, 2, 4, 8))
    ins.memory_displacement = displacement & (1 << 64) - 1
    ins.memory_displ_size = 1 if displacement and -128 <= displacement < 128 else 0 if not displacement else 8
    if not displacement and base in (Register.RBP, Register.R13):
        ins.memory_displ_size = 1


def immediates(mnemonic, name, kind, width, rng):
    if kind == K.IMM8_CONST_1:
        return [1]
    if mnemonic in SHIFTS:
        return [0, 1, 3, width - 1] + ([width] if width < 32 else [])
    if kind != K.IMM8:
        bits = {K.IMM16: 16, K.IMM32: 32, K.IMM64: 64, K.IMM32SEX64: 32}.get(kind, 8)
        values = [rng.getrandbits(bits), 1]
        return [v - (1 << bits) if kind in (K.IMM8SEX16, K.IMM8SEX32, K.IMM8SEX64, K.IMM32SEX64) and v >> (bits - 1) else v for v in values]
    if name.lstrip("V").startswith("CMP") and name[-2:] in ("PS", "PD", "SS", "SD"):
        return range(32 if name[0] == "V" else 8)
    if "ROUND" in name:
        return [8, 9, 10, 11, 12, 0]
    return [rng.getrandbits(8), rng.getrandbits(8), 5]


def forms(code, rng, factory):
    """(instruction, aligned memory?) for the ways to fill the operands of a form."""
    info = OpCodeInfo(code)
    kinds = info.op_kinds()
    if any(pool_of(k) is None and k not in FIXED and k not in IMMEDIATE and k != K.MEM for k in kinds):
        return
    mnemonic, name = info.mnemonic, integer.MNEMONIC[info.mnemonic]
    memory = next((i for i, k in enumerate(kinds) if k in MEMORY_KINDS), None)
    shapes = ["different", "same", "high"] if memory is None or kinds[memory] != K.MEM else []
    shapes += ["memory", "indexed", "onto base"] if memory is not None else []
    width = {8: 8, 16: 16, 32: 32, 64: 64}.get(pool_of(kinds[0]) if kinds else 0, 0)
    immediate = next((k for k in kinds if k in IMMEDIATE), None)
    values = immediates(mnemonic, name, immediate, width, rng) if immediate is not None else [None]
    for number, value in enumerate(values):
        for shape in shapes:
            if number > 2 and shape != "different":
                continue
            ins, used = Instruction.create(code), []
            implicit = {Register.RAX, Register.RCX, Register.RDX, Register.RBX} if mnemonic in (
                M.DIV, M.IDIV, M.CMPXCHG16B, M.CMPXCHG) else {Register.RCX} if K.CL in kinds else set()
            base, index = rng.sample([b for b in BASES if b not in implicit], 2)
            family = {integer.GPR[r][0] for r in (base, index)}
            same = {}
            for i, kind in enumerate(kinds):
                if kind in IMMEDIATE:
                    ins.set_op_kind(i, IMMEDIATE[kind])
                    if kind == K.IMM64:
                        ins.set_immediate_i64(i, value - (1 << 64) if value >> 63 else value)
                    elif value < 0:
                        ins.set_immediate_i32(i, value)
                    else:
                        ins.set_immediate_u32(i, value)
                    continue
                if i == memory and shape in ("memory", "indexed", "onto base"):
                    ins.set_op_kind(i, OpKind.MEMORY)
                    sse = info.encoding == EncodingKind.LEGACY and mnemonic in simd.HANDLERS or pool_of(kinds[0]) in ("x", "y") \
                        or any(pool_of(k) in ("x", "y") for k in kinds) or mnemonic == M.CMPXCHG16B
                    memory_operand(ins, rng, base, index if shape == "indexed" else None, sse)
                    if shape == "indexed" and sse:
                        ins.memory_index_scale = 1
                    continue
                ins.set_op_kind(i, OpKind.REGISTER)
                if kind in FIXED:
                    register = FIXED[kind]
                else:
                    pool = pool_of(kind)
                    choices = [r for r in POOL[pool] if r not in used]
                    if pool in (8, 16, 32, 64):
                        choices = [r for r in choices if integer.GPR[r][0] not in family]
                        if mnemonic in (M.DIV, M.IDIV):
                            choices = [r for r in choices if integer.GPR[r][0] not in ("rax", "rdx")]
                    register = rng.choice(choices)
                    if shape == "same":
                        register = same.setdefault(pool, register)
                    elif shape == "high" and pool == 8:
                        register = rng.choice([r for r in HIGH if r not in used])
                        if mnemonic in (M.DIV, M.IDIV):
                            register = rng.choice([Register.CH, Register.BH])
                    elif shape == "high" and pool in (16, 32):
                        register = rng.choice(POOL[pool][:4])
                    elif shape == "onto base" and pool in (32, 64) and i == 0 < memory:
                        register = POOL[pool][POOL[64].index(base)]
                used.append(register)
                ins.set_op_register(i, register)
            if shape == "high" and 8 not in [pool_of(k) for k in kinds]:
                continue
            if shape == "onto base" and not any(r in integer.GPR and integer.GPR[r][0] == integer.GPR[base][0] for r in used):
                continue
            if shape == "same" and len(used) < 2:
                continue
            if shape == "onto base" and (factory.info(ins).op0_access != OpAccess.WRITE or width < 32 or mnemonic in (M.BSF, M.BSR)):
                continue  # part of the address would stay in the result: different in each run
            yield ins


def x87():
    """Each one with a few registers of its stack or places in memory, some times over: what it calculates depends on the
    numbers, which are others each time."""
    for code, name in integer.CODE.items():
        info = OpCodeInfo(code)
        if not (info.is_instruction and info.mode64 and info.mnemonic in fpu.HANDLERS and info.encoding == EncodingKind.LEGACY):
            continue
        if name in ("FNSTENV_M14BYTE", "FLDENV_M14BYTE"):
            continue
        kinds = info.op_kinds()
        memory = K.MEM in kinds
        for n in range(4 if kinds or info.mnemonic in (M.FSQRT, M.FSCALE, M.FPREM, M.FPREM1, M.FRNDINT, M.FXTRACT) else 1):
            ins = Instruction.create(code)
            for i, kind in enumerate(kinds):
                ins.set_op_kind(i, OpKind.MEMORY if kind == K.MEM else OpKind.REGISTER)
                if kind == K.AX:
                    ins.set_op_register(i, Register.AX)
                elif kind != K.MEM:
                    ins.set_op_register(i, Register.ST0 + (0 if kind == K.ST0 else (1, 2, 5, 0)[n]))
            if memory:
                ins.memory_base, ins.memory_displacement = (Register.RBX, Register.RSI, Register.R12, Register.R13)[n], n * 12
                ins.memory_displ_size = 1
            yield ins, name


def indivisible(ins):
    """ARM only takes multiples of the size in these."""
    return ins.has_lock_prefix or ins.mnemonic in (M.XCHG, M.XADD, M.CMPXCHG, M.CMPXCHG16B) and OpKind.MEMORY in (ins.op0_kind, ins.op1_kind)


def strings():
    """String instructions have no operands to choose: prefix, size and repetition."""
    for opcode in (0xa4, 0xaa, 0xac, 0xae, 0xa6):
        for prefix, wide in (("", 0), ("66", 1), ("", 1), ("48", 1)):
            for repeat in ("", "f3", "f2") if opcode in (0xae, 0xa6) else ("", "f3"):
                size = bytes.fromhex(prefix)
                yield (size if prefix == "66" else b"") + bytes.fromhex(repeat) + (size if prefix == "48" else b"") + bytes([opcode + wide])


def case(raw, factory, empty=None):
    """(what goes in the table, translation), or None when it cannot be tested alone."""
    ins = next(iter(Decoder(64, raw, ip=0)))
    assert ins.len == len(raw) and not ins.is_invalid, raw.hex()
    t, name = integer.Translator(), integer.MNEMONIC[ins.mnemonic]
    body = t.translate(ins)
    if t.missing:
        if not ins.has_lock_prefix and integer.CODE[ins.code] not in ("BSWAP_R16", "LEAVEW"):  # no compiler makes these two
            UNTRANSLATED.add(integer.CODE[ins.code])
        return None
    if order.small_load(ins) and order.accesses(ins, order.Stack([ins], [[]], 0), None, lambda rva: False)[0]:
        body = order.order_load(body)  # the other kind of load is in the programs
    pointers = small = written = 0
    prepare, argument, displacement = NONE, 0, 0
    info = factory.info(ins)
    for used in info.used_registers():
        if used.register in integer.GPR and used.access in (OpAccess.WRITE, OpAccess.READ_WRITE, OpAccess.COND_WRITE, OpAccess.READ_COND_WRITE):
            written |= 1 << integer.NAMES.index(integer.GPR[used.register][0])
    string = integer.HANDLERS.get(ins.mnemonic) is integer.string and ins.mnemonic not in simd.HANDLERS or ins.is_string_instruction
    if string:
        pointers, written = 1 << 6 | 1 << 7, 0
        if ins.has_rep_prefix or ins.has_repne_prefix:
            prepare = REPEAT
    elif ins.mnemonic == M.LEAVE:
        pointers = 1 << 5
    elif ins.memory_base != Register.NONE and ins.mnemonic != M.LEA:
        pointers = 1 << integer.NAMES.index(integer.GPR[ins.memory_base][0])
        if ins.memory_index != Register.NONE:
            small |= 1 << integer.NAMES.index(integer.GPR[ins.memory_index][0])
            if ins.mnemonic in simd.HANDLERS or ins.mnemonic == M.CMPXCHG16B:
                prepare, argument = ALIGNED, 32
            elif indivisible(ins):
                prepare, argument = ALIGNED, 8
        if ins.mnemonic in (M.BT, M.BTS, M.BTR, M.BTC) and ins.op1_kind == OpKind.REGISTER:
            small |= 1 << integer.NAMES.index(integer.GPR[ins.op1_register][0])
    if pointers & small:
        return None
    undefined = sum(bit for flag, bit in FLAG_BITS.items() if ins.rflags_undefined & flag)
    if ins.mnemonic in SHIFTS:  # OF only means something when the count is 1
        width, i = t.width(ins, 0), ins.op_count - 1
        constant = ins.immediate(i) & 31 if ins.op_kind(i) in integer.IMMEDIATES else None
        undefined = 0 if constant is not None and constant < 2 else 0x800
        if constant is None and width < 32:
            prepare, argument = COUNT, width
    if ins.mnemonic in (M.FPREM, M.FPREM1):
        prepare = REMAINDER
    if ins.mnemonic in (M.DIV, M.IDIV):
        prepare, argument, undefined = DIVIDE_SIGNED if ins.mnemonic == M.IDIV else DIVIDE, t.width(ins, 0), ALL_FLAGS
        if ins.op0_kind == OpKind.MEMORY:
            if small:
                return None
            displacement = ins.memory_displacement
            displacement -= (1 << 64) if displacement >> 63 else 0
            argument |= 0x80
        else:
            where, _, high = integer.GPR[ins.op0_register]
            displacement = integer.NAMES.index(where) | (0x100 if high else 0)
    plain = name[1:] if name[0] == "V" else name
    approximate = plain in APPROXIMATE
    nan = ins.mnemonic in simd.HANDLERS and plain.startswith(NAN_MAKERS) and not plain.endswith(("SI", "DQ"))
    compare = 3 if approximate else 0 if not nan else 2 if plain.endswith(("PD", "SD")) else 1  # of runner.h
    unit = 0 if empty is None else empty + 1
    row = (f'{{"{integer.CODE[ins.code]}: {ins}", {{{",".join(map(str, raw))}}}, {len(raw)}, {{}}, {pointers:#x}, {pointers & ~written:#x}, '
           f"{small:#x}, {ALL_FLAGS & ~undefined:#x}, {prepare}, {argument}, {displacement}, {compare}, {unit}}}")
    return row, body


def every(use):
    """Calls use(bytes, row, translation) with each case, and says how many forms they are."""
    rng, factory, seen = random.Random(1), InstructionInfoFactory(), set()
    codes = 0

    def add(raw, empty=None):
        made = case(raw, factory, empty) if empty is not None or raw not in seen else None
        seen.add(raw)
        if made is None:
            return False
        use(raw, *made)
        return True

    for code, name in integer.CODE.items():
        info = OpCodeInfo(code)
        if not (info.is_instruction and info.mode64 and info.encoding in (EncodingKind.LEGACY, EncodingKind.VEX)):
            continue
        if info.mnemonic in SKIP or info.mnemonic in fpu.HANDLERS or info.mnemonic not in integer.HANDLERS and info.mnemonic not in simd.HANDLERS:
            continue
        if {CpuidFeature.MMX, CpuidFeature.KNC} & set(Instruction.create(code).cpuid_features()):
            continue
        any_made = False
        for ins in forms(code, rng, factory):
            for lock in (False, True) if info.can_use_lock_prefix else (False,):
                if lock and not any(ins.op_kind(i) == OpKind.MEMORY for i in range(ins.op_count)):
                    continue
                ins.has_lock_prefix = lock
                if indivisible(ins):
                    ins.memory_displacement &= ~7 & (1 << 64) - 1
                encoder = Encoder(64)
                try:
                    encoder.encode(ins, 0)
                except ValueError:
                    continue
                any_made |= add(encoder.take_buffer())
        codes += any_made
    for raw in strings():
        add(raw)
    last = None
    for ins, name in x87():
        encoder = Encoder(64)
        encoder.encode(ins, 0)
        # The ones that fill a register need an empty one; FLDENV takes whatever is in memory, as do the others
        fills = name.startswith(("FLD", "FILD", "FXTRACT")) and not name.startswith(("FLDCW", "FLDENV"))
        raw = encoder.take_buffer()
        for _ in range(3 if ins.op_count or name in ("FSQRT", "FSCALE", "FPREM", "FPREM1", "FRNDINT", "FXTRACT") else 1):
            assert add(raw, int(fills)), name
        codes += name != last
        last = name
    assert not UNTRANSLATED, f"sem tradução: {sorted(UNTRANSLATED)}"
    return codes


def main():
    rows, functions = [], []

    def use(_, row, body):
        n = len(rows)
        rows.append(row.replace("{}", f"t{n}"))
        functions.append(registers.function(f"t{n}", [body, ["@leave return;"]], [[1], []], {}) + "\n")

    codes = every(use)
    folder, start = Path(sys.argv[1]), '/* Written by tests/recomp/forms.py */\n#include "runner.h"\n'
    for old in folder.glob("cases*.c"):
        old.unlink()
    for part in range(PARTS):  # compiled at the same time
        (folder / f"cases_{part}.c").write_text(start + "\n".join(functions[part::PARTS]), "utf-8")
    (folder / "cases.c").write_text(
        start + "".join(f"void t{n}(X64Ctx *ctx);\n" for n in range(len(rows))) + "const Case cases[] = {\n    " +
        ",\n    ".join(rows) + f"\n}};\nconst int case_count = {len(rows)};\n", "utf-8")
    print(f"{codes} formatos de instrução, {len(rows)} casos")


if __name__ == "__main__":
    main()
