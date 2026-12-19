# SPDX-License-Identifier: GPL-2.0-or-later
"""The x87 instructions, to calls of runtime/x64fpu.h: the stack of registers stays in the context.

Missing: FSIN and the others of its kind, FBLD, FBSTP, FNSAVE and FRSTOR.
"""
from iced_x86 import MemorySize, Mnemonic, OpKind, Register

M, SIZE = Mnemonic, MemorySize
HANDLERS = {}
POP = "x64_fpu_pop(ctx);"


def on(*mnemonics):
    def register(function):
        for mnemonic in mnemonics:
            HANDLERS[mnemonic] = function
        return function
    return register


def number(ins, i):
    """Of a register of the stack."""
    return ins.op_register(i) - Register.ST0


def st(i):
    return f"x64_st(ctx, {i})"


def integer(t, ins):
    bits = {SIZE.INT16: 16, SIZE.INT32: 32, SIZE.INT64: 64}[ins.memory_size]
    return f"x64_f80_integer((int{bits}_t){t.memory(ins, bits)})"


def operand(t, ins):
    """What an operation takes from memory."""
    bits = {SIZE.FLOAT32: 32, SIZE.FLOAT64: 64}.get(ins.memory_size)
    return f"x64_fpu_operand{bits}(ctx, {t.memory(ins, bits)})" if bits else integer(t, ins)


def arithmetic(op, reverse=False, pop=False):
    def handler(t, ins):
        if ins.op0_kind == OpKind.MEMORY:
            target, right = 0, operand(t, ins)
        else:
            target, right = number(ins, 0), st(number(ins, 1))
        left = st(target)
        if reverse:
            left, right = right, left
        return [f"x64_fpu_set(ctx, {target}, x64_fpu_arith(ctx, '{op}', {left}, {right}));", POP if pop else ""]
    return handler


for name, op in (("ADD", "+"), ("SUB", "-"), ("MUL", "*"), ("DIV", "/")):
    for reverse in (False, True) if op in "-/" else (False,):
        full = name + "R" * reverse
        HANDLERS[getattr(M, f"F{full}")] = HANDLERS[getattr(M, f"FI{full}")] = arithmetic(op, reverse)
        HANDLERS[getattr(M, f"F{full}P")] = arithmetic(op, reverse, pop=True)


def compare(quiet, pops):
    def handler(t, ins):
        right = st(1) if ins.op_count == 0 else operand(t, ins) if ins.op0_kind == OpKind.MEMORY else st(number(ins, ins.op_count - 1))
        return [f"x64_fpu_condition(ctx, x64_fpu_compare(ctx, {st(0)}, {right}, {quiet}));"] + [POP] * pops
    return handler


def compare_to_flags(quiet, pops):
    def handler(t, ins):
        flags = t.flags(cf="(r & X64_FPU_LESS) != 0", zf="(r & X64_FPU_EQUAL) != 0", pf="r == X64_FPU_UNORDERED", sf="0", of="0")
        # These leave C1 alone, although the manuals say that it becomes 0
        return [f"{{ const uint16_t c1 = ctx->fpu.status & X64_FPU_C1; const unsigned r = x64_fpu_compare(ctx, {st(0)}, {st(number(ins, 1))}, {quiet});",
                f"(void)r; ctx->fpu.status |= c1; {flags} }}"] + [POP] * pops
    return handler


for quiet, name in enumerate(("FCOM", "FUCOM")):
    for pops, suffix in enumerate(("", "P", "PP")):
        HANDLERS[getattr(M, name + suffix)] = compare(quiet, pops)
    HANDLERS[getattr(M, name + "I")] = compare_to_flags(quiet, 0)
    HANDLERS[getattr(M, name + "IP")] = compare_to_flags(quiet, 1)
HANDLERS[M.FICOM], HANDLERS[M.FICOMP] = compare(0, 0), compare(0, 1)


@on(M.FTST)
def ftst(t, ins):
    return f"x64_fpu_condition(ctx, x64_fpu_compare(ctx, {st(0)}, x64_f80(0, 0), 0));"


@on(M.FLD)
def fld(t, ins):
    if ins.op0_kind == OpKind.REGISTER:
        return f"x64_fpu_push(ctx, {st(number(ins, 0))});"
    if ins.memory_size == SIZE.FLOAT80:
        return f"x64_fpu_load80(ctx, {t.address(ins)});"
    bits = {SIZE.FLOAT32: 32, SIZE.FLOAT64: 64}[ins.memory_size]
    return f"x64_fpu_load{bits}(ctx, {t.memory(ins, bits)});"


@on(M.FILD)
def fild(t, ins):
    return f"x64_fpu_push(ctx, {integer(t, ins)});"


@on(M.FST, M.FSTP, M.FSTPNCE)
def fst(t, ins):
    if ins.op0_kind == OpKind.REGISTER:
        store = f"x64_fpu_move(ctx, {number(ins, 0)});"
    elif ins.memory_size == SIZE.FLOAT80:
        store = f"x64_fpu_store80(ctx, {t.address(ins)});"
    else:
        bits = {SIZE.FLOAT32: 32, SIZE.FLOAT64: 64}[ins.memory_size]
        store = f"{t.memory(ins, bits)} = x64_fpu_to{bits}(ctx, {st(0)});"
    return [store, "" if ins.mnemonic == M.FST else POP]


@on(M.FIST, M.FISTP, M.FISTTP)
def fist(t, ins):
    bits = {SIZE.INT16: 16, SIZE.INT32: 32, SIZE.INT64: 64}[ins.memory_size]
    return [f"{t.memory(ins, bits)} = (uint{bits}_t)x64_fpu_to_integer(ctx, {st(0)}, {bits}, {int(ins.mnemonic == M.FISTTP)});",
            "" if ins.mnemonic == M.FIST else POP]


@on(M.FXCH)
def fxch(t, ins):
    i = number(ins, ins.op_count - 1)
    return f"{{ const X64F80 a = {st(0)}; x64_fpu_set(ctx, 0, {st(i)}); x64_fpu_set(ctx, {i}, a); x64_fpu_turn(ctx, 0); }}"


for name, condition in {"B": "cf", "E": "zf", "BE": "cf | zf", "U": "pf"}.items():
    def move(t, ins, condition=condition):
        return f"if ({condition}) x64_fpu_move_from(ctx, {number(ins, 1)});"

    def move_not(t, ins, condition=condition):
        return f"if (!({condition})) x64_fpu_move_from(ctx, {number(ins, 1)});"
    HANDLERS[getattr(M, f"FCMOV{name}")], HANDLERS[getattr(M, f"FCMOVN{name}")] = move, move_not


SIMPLE = {M.FABS: "x64_fpu_sign(ctx, 0, 0);", M.FCHS: "x64_fpu_sign(ctx, 1, 1);", M.FXAM: "x64_fpu_examine(ctx);",
          M.FSQRT: "x64_fpu_square_root(ctx);", M.FRNDINT: "x64_fpu_round(ctx);", M.FSCALE: "x64_fpu_scale(ctx);",
          M.FXTRACT: "x64_fpu_extract(ctx);", M.FPREM: "x64_fpu_remainder(ctx, 0);", M.FPREM1: "x64_fpu_remainder(ctx, 1);",
          M.FINCSTP: "x64_fpu_turn(ctx, 1);", M.FDECSTP: "x64_fpu_turn(ctx, -1);", M.FNINIT: "x64_fpu_reset(ctx);",
          M.FNCLEX: "ctx->fpu.status &= 0x7f00;", M.FNOP: "", M.WAIT: ""}
SIMPLE |= {getattr(M, name): f"x64_fpu_constant(ctx, {0xe8 + i:#x});" for i, name in enumerate(
    ("FLD1", "FLDL2T", "FLDL2E", "FLDPI", "FLDLG2", "FLDLN2", "FLDZ"))}


@on(*SIMPLE)
def simple(t, ins):
    return SIMPLE[ins.mnemonic]


@on(M.FFREE, M.FFREEP)
def ffree(t, ins):
    return [f"x64_fpu_free(ctx, {number(ins, 0)}); x64_fpu_turn(ctx, 0);", POP if ins.mnemonic == M.FFREEP else ""]


@on(M.FNSTSW)
def fnstsw(t, ins):
    return t.put(ins, 0, "x64_fpu_status(ctx)")


@on(M.FNSTCW)
def fnstcw(t, ins):
    return f"{t.memory(ins, 16)} = ctx->fpu.control;"


@on(M.FLDCW)
def fldcw(t, ins):
    return f"ctx->fpu.control = ({t.memory(ins, 16)} & 0x1f3f) | 0x40;"


@on(M.FNSTENV, M.FLDENV)
def environment(t, ins):
    if ins.memory_size != SIZE.FPU_ENV28:
        return None  # the 16-bit form
    return f"x64_fpu_{'store' if ins.mnemonic == M.FNSTENV else 'load'}_environment(ctx, {t.address(ins)});"
