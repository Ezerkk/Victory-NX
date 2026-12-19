# SPDX-License-Identifier: GPL-2.0-or-later
"""SSE and AVX to C.

Adapted from tools/x64recomp/simd.py of OlympusPort, by KaueSantosOFC. An instruction becomes
    { const X64Vec a = <first source>, b = <second source>; X64Vec r = <start>; <lanes of r>; <write r> }
with these rules taken care of here:
  * the width is 256 bits with a YMM register or a 32-byte memory operand, else 128;
  * VEX instructions clear bits 255:128 when they write an XMM register, the older ones keep them;
  * memory operands are read and written with their exact size;
  * shuffles and the like work on each 128-bit half separately.
"""
from iced_x86 import EncodingKind, MemorySizeExt, Mnemonic, OpKind, Register

XMM = {getattr(Register, f"XMM{i}"): i for i in range(16)}
YMM = {getattr(Register, f"YMM{i}"): i for i in range(16)}
MNEMONIC = {getattr(Mnemonic, k): k for k in dir(Mnemonic) if not k.startswith("_")}
IMMEDIATES = {getattr(OpKind, k) for k in dir(OpKind) if k.startswith("IMMEDIATE")}
BITS = {f"{kind}{bits}": bits for kind in "su" for bits in (8, 16, 32, 64)} | {"f32": 32, "f64": 64}


class Op:
    def __init__(self, t, ins):
        self.t, self.ins = t, ins
        name = MNEMONIC[ins.mnemonic]
        self.vex = ins.op_code().encoding == EncodingKind.VEX
        self.name = name[1:] if self.vex else name
        count = ins.op_count
        self.ops = [i for i in range(count) if ins.op_kind(i) not in IMMEDIATES]
        self.imm = ins.immediate(count - 1) & 255 if count > len(self.ops) else 0
        self.memory_size = MemorySizeExt.size(ins.memory_size) if any(self.is_memory(i) for i in self.ops) else 0
        wide = any(not self.is_memory(i) and ins.op_register(i) in YMM for i in self.ops) or self.memory_size == 32
        self.width = 256 if wide else 128

    def is_memory(self, i):
        return self.ins.op_kind(i) == OpKind.MEMORY

    def index(self, i):
        """Number of a vector register, or None."""
        if self.is_memory(i):
            return None
        register = self.ins.op_register(i)
        return XMM.get(register, YMM.get(register))

    def source(self, i, size=None):
        if self.is_memory(i):
            return f"xv_load({self.t.address(self.ins)}, {size or self.memory_size or self.width // 8})"
        return f"ctx->vec[{self.index(i)}]"

    @property
    def a(self):
        """First source: the destination itself in the older instructions."""
        return self.source(self.ops[1] if self.vex else self.ops[0])

    @property
    def second(self):
        return self.ops[2 if self.vex else 1]

    @property
    def b(self):
        return self.source(self.second)

    @property
    def only(self):
        return self.source(self.ops[-1])

    def lanes(self, kind):
        return self.width // BITS[kind]

    def write(self, size=None):
        target = self.ops[0]
        if self.is_memory(target):
            return [f"xv_store({self.t.address(self.ins)}, &r, {size or self.memory_size});"]
        i = self.index(target)
        if self.vex and self.width == 128:
            upper = ["r.u64[2] = r.u64[3] = 0;"]
        elif self.width == 128:
            upper = [f"r.u64[2] = ctx->vec[{i}].u64[2]; r.u64[3] = ctx->vec[{i}].u64[3];"]
        else:
            upper = []
        return upper + [f"ctx->vec[{i}] = r;"]


def block(op, body, a=None, b=None, start=None, size=None):
    sources = ", ".join(f"{name} = {value}" for name, value in (("a", a), ("b", b)) if value)
    lines = [f"const X64Vec {sources};"] if sources else []
    lines.append(f"X64Vec r = {start};" if start else "X64Vec r; memset(&r, 0, sizeof r);")
    return ["{"] + ["    " + line for line in lines + body + op.write(size)] + ["}"]


def each(count, statement):
    return [f"for (int i = 0; i < {count}; ++i) {statement}"]


def halves(op, function):
    """function(half) gives statements, for each 128-bit half."""
    return [line for half in range(op.width // 128) for line in function(half)]


HANDLERS = {}


def on(*names):
    def register(function):
        for name in names:
            for full in (name, "V" + name):
                if hasattr(Mnemonic, full):
                    HANDLERS[getattr(Mnemonic, full)] = function
        return function
    return register


def kinds(name, *suffixes):
    return [name + suffix for suffix in suffixes or ("PS", "PD", "SS", "SD")]


def float_of(op):
    """(type of a lane, is it only the lowest lane)"""
    return ("f32" if op.name[-1] == "S" else "f64"), op.name[-2] == "S"


# Float arithmetic

FLOAT = {"ADD": "{a} + {b}", "SUB": "{a} - {b}", "MUL": "{a} * {b}", "DIV": "{a} / {b}",
         # With NaN or two zeros the answer is b
         "MIN": "{a} < {b} ? {a} : {b}", "MAX": "{a} > {b} ? {a} : {b}"}


@on(*[k for name in FLOAT for k in kinds(name)])
def float_binary(op):
    kind, scalar = float_of(op)
    i = "0" if scalar else "i"
    target, value = f"r.{kind}[{i}]", FLOAT[op.name[:-2]].format(a=f"a.{kind}[{i}]", b=f"b.{kind}[{i}]")
    if op.name[:3] in ("MIN", "MAX"):
        target, value = f"r.{kind.replace('f', 'u')}[{i}]", f"xv_flush{BITS[kind]}({value})"
    statement = f"{target} = {value};"
    return block(op, [statement] if scalar else each(op.lanes(kind), statement), op.a, op.b, "a" if scalar else None)


@on(*kinds("SQRT"), "RCPPS", "RCPSS", "RSQRTPS", "RSQRTSS")
def float_unary(op):
    """RCP and RSQRT are approximations (up to 1.5 * 2^-12 off, different in each CPU): these are the exact values."""
    kind, scalar = float_of(op)
    i, value = ("0", "b") if scalar else ("i", "a")
    root = f"sqrt{'f' if kind == 'f32' else ''}({value}.{kind}[{i}])"
    result = {"SQRT": root, "RCP": f"1.0f / {value}.f32[{i}]", "RSQRT": f"1.0f / {root}"}[op.name[:-2]]
    if scalar:
        return block(op, [f"r.{kind}[0] = {result};"], op.a, op.b, "a")
    return block(op, each(op.lanes(kind), f"r.{kind}[i] = {result};"), op.only)


@on(*kinds("CMP"))
def float_compare(op):
    kind, scalar = float_of(op)
    i, mask, ones = "0" if scalar else "i", kind.replace("f", "u"), "~0u" if kind == "f32" else "~0ull"
    statement = f"r.{mask}[{i}] = xv_compare(a.{kind}[{i}], b.{kind}[{i}], {op.imm}) ? {ones} : 0;"
    return block(op, [statement] if scalar else each(op.lanes(kind), statement), op.a, op.b, "a" if scalar else None)


@on("UCOMISS", "UCOMISD", "COMISS", "COMISD")
def float_flags(op):
    kind, _ = float_of(op)
    flags = op.t.flags(cf="!(a >= b)", zf="!(a < b) && !(a > b)", pf="a != a || b != b", sf="0", of="0")
    if not flags:
        return []
    name = "float" if kind == "f32" else "double"
    return ["{", f"    const {name} a = {op.source(op.ops[0])}.{kind}[0], b = {op.source(op.ops[1])}.{kind}[0];", "    " + flags, "}"]


@on("HADDPS", "HSUBPS", "HADDPD", "HSUBPD", "PHADDD")
def horizontal(op):
    kind = "u32" if op.name == "PHADDD" else float_of(op)[0]
    n, sign = 128 // BITS[kind], "-" if "SUB" in op.name else "+"
    return block(op, halves(op, lambda h: [
        f"r.{kind}[{h * n + i + (n // 2 if s == 'b' else 0)}] = {s}.{kind}[{h * n + 2 * i}] {sign} {s}.{kind}[{h * n + 2 * i + 1}];"
        for s in "ab" for i in range(n // 2)]), op.a, op.b)


@on(*kinds("ROUND"))
def float_round(op):
    kind, scalar = float_of(op)
    function = "xv_roundf" if kind == "f32" else "xv_round"
    if scalar:
        return block(op, [f"r.{kind}[0] = {function}(b.{kind}[0], {op.imm});"], op.a, op.b, "a")
    return block(op, each(op.lanes(kind), f"r.{kind}[i] = {function}(a.{kind}[i], {op.imm});"), op.only)


# Conversions

@on("CVTDQ2PS")
def int_to_float(op):
    return block(op, each(op.lanes("f32"), "r.f32[i] = (float)a.s32[i];"), op.only)


@on("CVTPS2DQ", "CVTTPS2DQ")
def float_to_int(op):
    return block(op, each(op.lanes("s32"), f"r.s32[i] = xv_to_i32(a.f32[i], {int('TT' in op.name)});"), op.only)


@on("CVTPS2PD")
def float_to_double(op):
    return block(op, each(op.lanes("f64"), "r.f64[i] = a.f32[i];"), op.source(op.ops[-1], op.width // 16))


@on("CVTSS2SD", "CVTSD2SS")
def scalar_float(op):
    statement = "r.f64[0] = b.f32[0];" if op.name == "CVTSS2SD" else "r.f32[0] = (float)b.f64[0];"
    return block(op, [statement], op.a, op.b, "a")


@on("CVTSI2SS", "CVTSI2SD")
def scalar_from_int(op):
    bits = op.t.width(op.ins, op.second)
    value = f"(int{bits}_t)({op.t.get(op.ins, op.second)})"
    statement = f"r.f32[0] = (float){value};" if op.name[-2:] == "SS" else f"r.f64[0] = (double){value};"
    return block(op, [statement], start=op.a)


@on("CVTTSS2SI", "CVTTSD2SI", "CVTSS2SI", "CVTSD2SI")
def scalar_to_int(op):
    kind = "f32" if "SS2" in op.name else "f64"
    function = f"xv_to_i{op.t.width(op.ins, 0)}"
    return [op.t.put(op.ins, 0, f"{function}({op.only}.{kind}[0], {int('TT' in op.name)})")]


# Moves

@on("MOVAPS", "MOVUPS", "MOVAPD", "MOVUPD", "MOVDQA", "MOVDQU", "LDDQU", "MOVNTPS", "MOVNTPD", "MOVNTDQ", "MOVNTDQA")
def move(op):
    return block(op, [], start=op.source(op.ops[1]))


@on("MOVSS", "MOVSD")
def move_scalar(op):
    kind, _ = float_of(op)
    if len(op.ops) == 2 and (op.is_memory(op.ops[0]) or op.is_memory(op.ops[1])):  # a load clears the rest
        return block(op, [], start=op.source(op.ops[1]))
    kind = kind.replace("f", "u")  # as integers: a float register of the host could change a signaling NaN
    return block(op, [f"r.{kind}[0] = b.{kind}[0];"], b=op.b, start=op.a)


@on("MOVD", "MOVQ")
def move_integer(op):
    target, source = op.ops
    bits = 64 if op.name == "MOVQ" else 32
    if op.index(target) is None:
        return [op.t.put(op.ins, target, f"ctx->vec[{op.index(source)}].u{bits}[0]")]
    value = f"ctx->vec[{op.index(source)}].u64[0]" if op.index(source) is not None else op.t.get(op.ins, source)
    return block(op, [f"r.u{bits}[0] = {value};"])


@on("MOVHPS", "MOVHPD", "MOVLPS", "MOVLPD")
def move_half(op):
    half = int(op.name[3] == "H")
    if op.is_memory(op.ops[0]):
        return [f"X64_M64({op.t.address(op.ins)}) = ctx->vec[{op.index(op.ops[1])}].u64[{half}];"]
    return block(op, [f"r.u64[{half}] = b.u64[0];"], b=op.b, start=op.a)


@on("MOVHLPS", "MOVLHPS")
def move_between_halves(op):
    body = "r.u64[0] = b.u64[1];" if op.name == "MOVHLPS" else "r.u64[1] = b.u64[0];"
    return block(op, [body], b=op.b, start=op.a)


@on("MOVSHDUP", "MOVSLDUP", "MOVDDUP")
def duplicate(op):
    kind, pick = {"MOVSHDUP": ("u32", "i | 1"), "MOVSLDUP": ("u32", "i & ~1"), "MOVDDUP": ("u64", "i & ~1")}[op.name]
    return block(op, each(op.lanes(kind), f"r.{kind}[i] = a.{kind}[{pick}];"), op.only)


@on("MOVMSKPS", "MOVMSKPD", "PMOVMSKB")
def mask_to_int(op):
    kind = {"MOVMSKPS": "u32", "MOVMSKPD": "u64", "PMOVMSKB": "u8"}[op.name]
    return ["{", f"    uint32_t r = 0; for (int i = 0; i < {op.lanes(kind)}; ++i) "
            f"r |= (uint32_t)({op.source(op.ops[1])}.{kind}[i] >> {BITS[kind] - 1}) << i;",
            "    " + op.t.put(op.ins, 0, "r"), "}"]


@on("ZEROUPPER")
def zero_upper(op):
    return ["for (int i = 0; i < 16; ++i) ctx->vec[i].u64[2] = ctx->vec[i].u64[3] = 0;"]


# Shuffles

@on("UNPCKLPS", "UNPCKHPS", "UNPCKLPD", "UNPCKHPD", "PUNPCKLBW", "PUNPCKHBW", "PUNPCKLWD", "PUNPCKHWD", "PUNPCKLDQ",
    "PUNPCKHDQ", "PUNPCKLQDQ", "PUNPCKHQDQ")
def unpack(op):
    high, suffix = op.name.removeprefix("P")[5] == "H", op.name.removeprefix("P")[6:]
    kind = {"PS": "u32", "PD": "u64", "BW": "u8", "WD": "u16", "DQ": "u32", "QDQ": "u64"}[suffix]
    n = 128 // BITS[kind]
    return block(op, halves(op, lambda h: [
        f"r.{kind}[{h * n + 2 * i + (s == 'b')}] = {s}.{kind}[{h * n + i + (n // 2 if high else 0)}];"
        for i in range(n // 2) for s in "ab"]), op.a, op.b)


@on("SHUFPS")
def shufps(op):
    return block(op, halves(op, lambda h: [
        f"r.u32[{h * 4 + i}] = {'ab'[i // 2]}.u32[{h * 4 + (op.imm >> 2 * i & 3)}];" for i in range(4)]), op.a, op.b)


@on("SHUFPD")
def shufpd(op):
    return block(op, halves(op, lambda h: [
        f"r.u64[{h * 2 + i}] = {'ab'[i]}.u64[{h * 2 + (op.imm >> (h * 2 + i) & 1)}];" for i in range(2)]), op.a, op.b)


@on("PSHUFD")
def pshufd(op):
    return block(op, halves(op, lambda h: [
        f"r.u32[{h * 4 + i}] = a.u32[{h * 4 + (op.imm >> 2 * i & 3)}];" for i in range(4)]), op.only)


@on("PSHUFLW", "PSHUFHW")
def pshufw(op):
    first = 4 if op.name == "PSHUFHW" else 0
    return block(op, halves(op, lambda h: [
        f"r.u16[{h * 8 + first + i}] = a.u16[{h * 8 + first + (op.imm >> 2 * i & 3)}];" for i in range(4)]), op.only, start="a")


@on("PSHUFB")
def pshufb(op):
    return block(op, each(op.lanes("u8"), "r.u8[i] = b.u8[i] & 128 ? 0 : a.u8[(i & ~15) + (b.u8[i] & 15)];"), op.a, op.b)


@on("PERMILPS", "PERMILPD")
def permute(op):
    kind = "u32" if op.name[-1] == "S" else "u64"
    n = 128 // BITS[kind]
    if len(op.ops) == 2:  # positions in the immediate
        body = [f"r.{kind}[{i}] = a.{kind}[{i // n * n + (op.imm >> 2 * (i % 4) & 3 if n == 4 else op.imm >> i & 1)}];"
                for i in range(op.lanes(kind))]
        return block(op, body, op.only)
    pick = "b.u32[i] & 3" if n == 4 else "b.u64[i] >> 1 & 1"
    return block(op, each(op.lanes(kind), f"r.{kind}[i] = a.{kind}[(i & ~{n - 1}) + ({pick})];"), op.a, op.b)


@on("INSERTPS")
def insertps(op):
    lane = 0 if op.is_memory(op.second) else op.imm >> 6
    body = [f"r.u32[{op.imm >> 4 & 3}] = b.u32[{lane}];"] + [f"r.u32[{i}] = 0;" for i in range(4) if op.imm >> i & 1]
    return block(op, body, b=op.b, start=op.a)


@on("BLENDPS", "BLENDPD")
def blend(op):
    kind = "u32" if op.name[-1] == "S" else "u64"
    return block(op, [f"r.{kind}[{i}] = b.{kind}[{i}];" for i in range(op.lanes(kind)) if op.imm >> i & 1], b=op.b, start=op.a)


@on("BLENDVPS", "BLENDVPD", "PBLENDVB")
def blend_mask(op):
    kind = {"BLENDVPS": "u32", "BLENDVPD": "u64", "PBLENDVB": "u8"}[op.name]
    mask = op.source(op.ops[3]) if op.vex else "ctx->vec[0]"
    return block(op, [f"const X64Vec m = {mask};"] + each(
        op.lanes(kind), f"r.{kind}[i] = m.{kind}[i] >> {BITS[kind] - 1} ? b.{kind}[i] : a.{kind}[i];"), op.a, op.b)


@on("BROADCASTSS")
def broadcast(op):
    return block(op, each(op.lanes("u32"), "r.u32[i] = a.u32[0];"), op.only)


@on("INSERTF128")
def insertf128(op):
    half = (op.imm & 1) * 2
    return block(op, [f"r.u64[{half}] = b.u64[0]; r.u64[{half + 1}] = b.u64[1];"], b=op.b, start=op.a)


@on("EXTRACTF128")
def extractf128(op):
    half = (op.imm & 1) * 2
    op.width = 128
    return block(op, [f"r.u64[0] = a.u64[{half}]; r.u64[1] = a.u64[{half + 1}];"], op.only)


@on("PERM2F128")
def perm2f128(op):
    """Each half of the result is any half of a or b, or zero."""
    body = []
    for half in (0, 1):
        pick = op.imm >> 4 * half & 15
        if not pick & 8:
            body += [f"r.u64[{half * 2 + i}] = {'ab'[pick >> 1 & 1]}.u64[{(pick & 1) * 2 + i}];" for i in (0, 1)]
    return block(op, body, op.a, op.b)


@on("BROADCASTF128")
def broadcastf128(op):
    return block(op, each(4, "r.u64[i] = a.u64[i & 1];"), op.source(op.ops[-1], 16))


@on("PINSRB", "PINSRW", "PINSRD", "PINSRQ")
def insert(op):
    bits = {"B": 8, "W": 16, "D": 32, "Q": 64}[op.name[-1]]
    return block(op, [f"r.u{bits}[{op.imm % (128 // bits)}] = {op.t.get(op.ins, op.second)};"], start=op.a)


@on("PEXTRB", "PEXTRW", "PEXTRD", "PEXTRQ", "EXTRACTPS")
def extract(op):
    bits = {"B": 8, "W": 16, "D": 32, "Q": 64, "S": 32}[op.name[-1]]
    return [op.t.put(op.ins, 0, f"ctx->vec[{op.index(op.ops[1])}].u{bits}[{op.imm % (128 // bits)}]")]


# Integers

INTEGER = {
    **{f"PADD{k}": (b, "{a} + {b}") for k, b in zip("BWDQ", ("u8", "u16", "u32", "u64"))},
    **{f"PSUB{k}": (b, "{a} - {b}") for k, b in zip("BWDQ", ("u8", "u16", "u32", "u64"))},
    **{f"PCMPEQ{k}": (b, "{a} == {b} ? -1 : 0") for k, b in zip("BWDQ", ("s8", "s16", "s32", "s64"))},
    **{f"PCMPGT{k}": (b, "{a} > {b} ? -1 : 0") for k, b in zip("BWDQ", ("s8", "s16", "s32", "s64"))},
    **{f"PMIN{k}": (b, "{a} < {b} ? {a} : {b}") for k, b in {"SB": "s8", "SW": "s16", "SD": "s32", "UB": "u8", "UW": "u16", "UD": "u32"}.items()},
    **{f"PMAX{k}": (b, "{a} > {b} ? {a} : {b}") for k, b in {"SB": "s8", "SW": "s16", "SD": "s32", "UB": "u8", "UW": "u16", "UD": "u32"}.items()},
    "PMULLD": ("u32", "{a} * {b}"), "PMULLW": ("u16", "(uint32_t){a} * {b}"),
    "PAND": ("u64", "{a} & {b}"), "POR": ("u64", "{a} | {b}"), "PXOR": ("u64", "{a} ^ {b}"), "PANDN": ("u64", "~{a} & {b}"),
    "PAVGB": ("u8", "({a} + {b} + 1) >> 1"), "PAVGW": ("u16", "({a} + {b} + 1) >> 1"),
    "PMULHRSW": ("s16", "(({a} * {b} >> 14) + 1) >> 1"),
    "PSIGNW": ("s16", "{b} < 0 ? -{a} : {b} == 0 ? 0 : {a}"),
}
for name, same in (("AND", "PAND"), ("OR", "POR"), ("XOR", "PXOR"), ("ANDN", "PANDN")):
    INTEGER[name + "PS"] = INTEGER[name + "PD"] = INTEGER[same]


@on(*INTEGER)
def integer_binary(op):
    kind, expression = INTEGER[op.name]
    value = expression.format(a=f"a.{kind}[i]", b=f"b.{kind}[i]")
    return block(op, each(op.lanes(kind), f"r.{kind}[i] = {value};"), op.a, op.b)


@on("PMADDWD")
def pmaddwd(op):
    product = "(uint32_t)(a.s16[{0}] * b.s16[{0}])"
    return block(op, each(op.lanes("u32"), f"r.u32[i] = {product.format('2 * i')} + {product.format('2 * i + 1')};"), op.a, op.b)


@on("PACKSSDW")
def packssdw(op):
    return block(op, halves(op, lambda h: [
        f"r.s16[{h * 8 + i}] = xv_sat16({'ab'[i // 4]}.s32[{h * 4 + i % 4}]);" for i in range(8)]), op.a, op.b)


@on(*[f"P{kind}{size}" for kind in ("SLL", "SRL", "SRA") for size in "WDQ"])
def shift(op):
    bits = {"W": 16, "D": 32, "Q": 64}[op.name[-1]]
    arithmetic, sign = op.name[:4] == "PSRA", "<<" if op.name[:4] == "PSLL" else ">>"
    if len(op.ops) < (3 if op.vex else 2):
        source, b = op.only, None
        if arithmetic:
            value = f"a.s{bits}[i] >> {min(op.imm, bits - 1)}"
        else:
            value = f"a.u{bits}[i] {sign} {op.imm}" if op.imm < bits else "0"
    else:
        source, b = op.a, op.b
        if arithmetic:
            value = f"a.s{bits}[i] >> (b.u64[0] < {bits} ? b.u64[0] : {bits - 1})"
        else:
            value = f"b.u64[0] < {bits} ? (uint64_t)a.u{bits}[i] {sign} b.u64[0] : 0"
    return block(op, each(op.lanes(f"u{bits}"), f"r.u{bits}[i] = {value};"), source, b)


@on("PSLLDQ", "PSRLDQ")
def shift_bytes(op):
    n = min(op.imm, 16)
    start, pick = (n, f"i - {n}") if op.name == "PSLLDQ" else (0, f"i + {n}")
    end = 16 if op.name == "PSLLDQ" else 16 - n
    return block(op, halves(op, lambda h: [f"for (int i = {start}; i < {end}; ++i) r.u8[{h * 16} + i] = a.u8[{h * 16} + {pick}];"]), op.only)


@on("PALIGNR")
def palignr(op):
    n = op.imm
    return block(op, halves(op, lambda h: [
        f"r.u8[{h * 16 + i}] = {'b' if i + n < 16 else 'a'}.u8[{h * 16 + (i + n) % 16}];" for i in range(16) if i + n < 32]), op.a, op.b)


@on(*[f"PMOV{sign}X{pair}" for sign in "SZ" for pair in ("BW", "BD", "BQ", "WD", "WQ", "DQ")])
def extend(op):
    size = {"B": 8, "W": 16, "D": 32, "Q": 64}
    sign = "s" if op.name[4] == "S" else "u"
    narrow, wide = (f"{sign}{size[k]}" for k in op.name[-2:])
    lanes = op.lanes(wide)
    return block(op, each(lanes, f"r.{wide}[i] = a.{narrow}[i];"), op.source(op.ops[-1], lanes * BITS[narrow] // 8))


# Control register

@on("STMXCSR", "LDMXCSR")
def mxcsr(op):
    place = op.t.memory(op.ins, 32)
    return [f"{place} = ctx->mxcsr;" if op.name == "STMXCSR" else f"x64_set_mxcsr(ctx, {place});"]


def translate_simd(t, ins):
    """The C lines, or None when the instruction is not one of these."""
    handler = HANDLERS.get(ins.mnemonic)
    if handler is None or ins.op_code().encoding not in (EncodingKind.LEGACY, EncodingKind.VEX):
        return None
    # MOVSD and CMPSD are also string instructions, and MMX has some of these names: XMM or YMM must be there
    if handler not in (mxcsr, zero_upper) and not any(
            ins.op_kind(i) == OpKind.REGISTER and (ins.op_register(i) in XMM or ins.op_register(i) in YMM) for i in range(ins.op_count)):
        return None
    return handler(Op(t, ins))
