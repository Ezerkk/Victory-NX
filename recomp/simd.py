# SPDX-License-Identifier: GPL-2.0-or-later
"""SSE and AVX to C.

Adapted from tools/x64recomp/simd.py of OlympusPort, by KaueSantosOFC. An instruction becomes
    { const X64Half a = <first source>, b = <second source>; X64Half r = <start>; <lanes of r>; <write r> }
with these rules taken care of here:
  * the width is 256 bits with a YMM register or a 32-byte memory operand, else 128;
  * register n is in two variables, v<n> with bits 127:0 and h<n> with 255:128. With 256 bits nearly every instruction
    does the same to each half: the sources are then A and B, the result R, and the lines above are there twice;
  * VEX instructions clear bits 255:128 when they write an XMM register, the older ones keep them;
  * memory operands are read and written with their exact size;
  * shuffles and the like work on each 128-bit half separately.
"""
from iced_x86 import EncodingKind, MemorySizeExt, Mnemonic, OpKind, Register

XMM = {getattr(Register, f"XMM{i}"): i for i in range(16)}
YMM = {getattr(Register, f"YMM{i}"): i for i in range(16)}
MMX = {getattr(Register, f"MM{i}") for i in range(8)}
MNEMONIC = {getattr(Mnemonic, k): k for k in dir(Mnemonic) if not k.startswith("_")}
IMMEDIATES = {getattr(OpKind, k) for k in dir(OpKind) if k.startswith("IMMEDIATE")}
BITS = {f"{kind}{bits}": bits for kind in "su" for bits in (8, 16, 32, 64)} | {"f32": 32, "f64": 64}


ZEROS = {"PXOR", "XORPS", "XORPD", "PSUBB", "PSUBW", "PSUBD", "PSUBQ"}  # of a register with itself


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
        sources = [self.index(i) for i in self.ops[1 if self.vex else 0:]]
        self.zero = self.name in ZEROS and None not in sources and len(set(sources)) == 1  # it does not depend on what was there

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
            return f"{'xv' if self.width == 256 else 'xh'}_load({self.t.address(self.ins)}, {size or self.memory_size or self.width // 8})"
        n = self.index(i)
        if self.zero:
            return "xv((x64_half){0}, (x64_half){0})" if self.width == 256 else "xh((x64_half){0})"
        return f"xv(v{n}, h{n})" if self.width == 256 else f"xh(v{n})"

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

    def write(self, size=None):
        """Of r, or of R when the width is 256."""
        target = self.ops[0]
        if self.is_memory(target):
            address = self.t.address(self.ins)
            return [f"xv_store({address}, R);" if self.width == 256 else f"xh_store({address}, r, {size or self.memory_size});"]
        n = self.index(target)
        if self.width == 256:
            return [f"v{n} = R.half[0].v; h{n} = R.half[1].v;"]
        return [f"v{n} = r.v;"] + ([f"h{n} = (x64_half){{0}};"] if self.vex else [])


def block(op, body, a=None, b=None, start=None, size=None):
    """`body`: the lines for 128 bits, or a function that gives the ones of half 0 or 1. `start`: "a", another source,
    or None for zero."""
    lines_of = body if callable(body) else lambda half: body
    sources = [(name, value) for name, value in (("a", a), ("b", b)) if value]
    if start not in (None, "a"):
        sources.append(("s", start))
    first = "{.v = {0}}" if start is None else "a" if start == "a" else "s"
    if op.width == 128:
        lines = [f"const X64Half {', '.join(f'{name} = {value}' for name, value in sources)};"] if sources else []
        return ["{"] + ["    " + line for line in lines + [f"X64Half r = {first};", *lines_of(0), *op.write(size)]] + ["}"]
    lines = [f"const X64Vec {', '.join(f'{name.upper()} = {value}' for name, value in sources)};"] if sources else []
    lines.append("X64Vec R;")
    for half in (0, 1):
        lines.append("{")
        if sources:
            lines.append(f"    const X64Half {', '.join(f'{name} = {name.upper()}.half[{half}]' for name, _ in sources)};")
        lines += ["    " + line for line in [f"X64Half r = {first};", *lines_of(half), f"R.half[{half}] = r;"]] + ["}"]
    return ["{"] + ["    " + line for line in lines + op.write(size)] + ["}"]


def both_halves(op, values, a, b=None):
    """256 bits made of whole halves: `values` are the two of R."""
    sources = ", ".join(f"{name} = {value}" for name, value in (("A", a), ("B", b)) if value)
    return ["{", f"    const X64Vec {sources};", f"    const X64Vec R = {{.half = {{{', '.join(values)}}}}};",
            *("    " + line for line in op.write()), "}"]


def each(kind, statement):
    return [f"for (int i = 0; i < {128 // BITS[kind]}; ++i) {statement}"]


def pick(kind, lanes):
    """r is these lanes of a, or of b when past the end of a."""
    other = "b" if max(lanes) >= 128 // BITS[kind] else "a"
    return [f"r.{kind} = __builtin_shufflevector(a.{kind}, {other}.{kind}, {', '.join(map(str, lanes))});"]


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
    elif not scalar:
        return block(op, [f"r.{kind} = {FLOAT[op.name[:-2]].format(a=f'a.{kind}', b=f'b.{kind}')};"], op.a, op.b)
    statement = f"{target} = {value};"
    return block(op, [statement] if scalar else each(kind, statement), op.a, op.b, "a" if scalar else None)


@on(*kinds("SQRT"), "RCPPS", "RCPSS", "RSQRTPS", "RSQRTSS")
def float_unary(op):
    """RCP and RSQRT are approximations (up to 1.5 * 2^-12 off, different in each CPU): these are the exact values."""
    kind, scalar = float_of(op)
    i, value = ("0", "b") if scalar else ("i", "a")
    root = f"sqrt{'f' if kind == 'f32' else ''}({value}.{kind}[{i}])"
    result = {"SQRT": root, "RCP": f"1.0f / {value}.f32[{i}]", "RSQRT": f"1.0f / {root}"}[op.name[:-2]]
    if scalar:
        return block(op, [f"r.{kind}[0] = {result};"], op.a, op.b, "a")
    return block(op, each(kind, f"r.{kind}[i] = {result};"), op.only)


@on(*kinds("CMP"))
def float_compare(op):
    kind, scalar = float_of(op)
    i, mask, ones = "0" if scalar else "i", kind.replace("f", "u"), "~0u" if kind == "f32" else "~0ull"
    statement = f"r.{mask}[{i}] = xv_compare(a.{kind}[{i}], b.{kind}[{i}], {op.imm}) ? {ones} : 0;"
    return block(op, [statement] if scalar else each(kind, statement), op.a, op.b, "a" if scalar else None)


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
    sign, n = "-" if "SUB" in op.name else "+", 128 // BITS[kind]
    even, odd = (f"__builtin_shufflevector(a.{kind}, b.{kind}, {', '.join(str(2 * i + first) for i in range(n))})" for first in (0, 1))
    return block(op, [f"r.{kind} = {even} {sign} {odd};"], op.a, op.b)


@on(*kinds("ROUND"))
def float_round(op):
    kind, scalar = float_of(op)
    function = "xv_roundf" if kind == "f32" else "xv_round"
    if scalar:
        return block(op, [f"r.{kind}[0] = {function}(b.{kind}[0], {op.imm});"], op.a, op.b, "a")
    return block(op, each(kind, f"r.{kind}[i] = {function}(a.{kind}[i], {op.imm});"), op.only)


# Conversions

@on("CVTDQ2PS")
def int_to_float(op):
    return block(op, each("f32", "r.f32[i] = (float)a.s32[i];"), op.only)


@on("CVTPS2DQ", "CVTTPS2DQ")
def float_to_int(op):
    return block(op, each("s32", f"r.s32[i] = xv_to_i32(a.f32[i], {int('TT' in op.name)});"), op.only)


@on("CVTPS2PD")
def float_to_double(op):
    if op.width == 128:
        return block(op, each("f64", "r.f64[i] = a.f32[i];"), op.source(op.ops[-1], 8))
    values = [f"{{.f64 = {{A.half[0].f32[{i}], A.half[0].f32[{i + 1}]}}}}" for i in (0, 2)]
    return both_halves(op, values, op.source(op.ops[-1], 16))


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
        return [op.t.put(op.ins, target, f"xh(v{op.index(source)}).u{bits}[0]")]
    value = f"xh(v{op.index(source)}).u64[0]" if op.index(source) is not None else op.t.get(op.ins, source)
    return block(op, [f"r.u{bits}[0] = {value};"])


@on("MOVHPS", "MOVHPD", "MOVLPS", "MOVLPD")
def move_half(op):
    half = int(op.name[3] == "H")
    if op.is_memory(op.ops[0]):
        return [f"X64_M64({op.t.address(op.ins)}) = xh(v{op.index(op.ops[1])}).u64[{half}];"]
    return block(op, [f"r.u64[{half}] = b.u64[0];"], b=op.b, start=op.a)


@on("MOVHLPS", "MOVLHPS")
def move_between_halves(op):
    body = "r.u64[0] = b.u64[1];" if op.name == "MOVHLPS" else "r.u64[1] = b.u64[0];"
    return block(op, [body], b=op.b, start=op.a)


@on("MOVSHDUP", "MOVSLDUP", "MOVDDUP")
def duplicate(op):
    kind, lanes = {"MOVSHDUP": ("u32", (1, 1, 3, 3)), "MOVSLDUP": ("u32", (0, 0, 2, 2)), "MOVDDUP": ("u64", (0, 0))}[op.name]
    return block(op, pick(kind, lanes), op.only)


@on("MOVMSKPS", "MOVMSKPD", "PMOVMSKB")
def mask_to_int(op):
    kind = {"MOVMSKPS": "u32", "MOVMSKPD": "u64", "PMOVMSKB": "u8"}[op.name]
    return ["{", f"    uint32_t r = 0; for (int i = 0; i < {op.width // BITS[kind]}; ++i) "
            f"r |= (uint32_t)({op.source(op.ops[1])}.{kind}[i] >> {BITS[kind] - 1}) << i;",
            "    " + op.t.put(op.ins, 0, "r"), "}"]


@on("ZEROUPPER")
def zero_upper(op):
    return ["@zero_upper"]


# Shuffles

@on("UNPCKLPS", "UNPCKHPS", "UNPCKLPD", "UNPCKHPD", "PUNPCKLBW", "PUNPCKHBW", "PUNPCKLWD", "PUNPCKHWD", "PUNPCKLDQ",
    "PUNPCKHDQ", "PUNPCKLQDQ", "PUNPCKHQDQ")
def unpack(op):
    high, suffix = op.name.removeprefix("P")[5] == "H", op.name.removeprefix("P")[6:]
    kind = {"PS": "u32", "PD": "u64", "BW": "u8", "WD": "u16", "DQ": "u32", "QDQ": "u64"}[suffix]
    n = 128 // BITS[kind]
    return block(op, pick(kind, [i + (n // 2 if high else 0) + (n if s == "b" else 0) for i in range(n // 2) for s in "ab"]), op.a, op.b)


@on("SHUFPS")
def shufps(op):
    return block(op, pick("u32", [(op.imm >> 2 * i & 3) + i // 2 * 4 for i in range(4)]), op.a, op.b)


@on("SHUFPD")
def shufpd(op):
    return block(op, lambda h: pick("u64", [(op.imm >> (h * 2 + i) & 1) + i * 2 for i in range(2)]), op.a, op.b)


@on("PSHUFD")
def pshufd(op):
    return block(op, pick("u32", [op.imm >> 2 * i & 3 for i in range(4)]), op.only)


@on("PSHUFLW", "PSHUFHW")
def pshufw(op):
    moved = [op.imm >> 2 * i & 3 for i in range(4)]
    lanes = [0, 1, 2, 3, *(4 + i for i in moved)] if op.name == "PSHUFHW" else [*moved, 4, 5, 6, 7]
    return block(op, pick("u16", lanes), op.only)


@on("PSHUFB")
def pshufb(op):
    return block(op, each("u8", "r.u8[i] = b.u8[i] & 128 ? 0 : a.u8[b.u8[i] & 15];"), op.a, op.b)


@on("PERMILPS", "PERMILPD")
def permute(op):
    kind = "u32" if op.name[-1] == "S" else "u64"
    n = 128 // BITS[kind]
    if len(op.ops) == 2:  # positions in the immediate
        return block(op, lambda h: pick(kind, [op.imm >> 2 * i & 3 if n == 4 else op.imm >> (h * 2 + i) & 1 for i in range(n)]), op.only)
    lane = "b.u32[i] & 3" if n == 4 else "b.u64[i] >> 1 & 1"
    return block(op, each(kind, f"r.{kind}[i] = a.{kind}[{lane}];"), op.a, op.b)


@on("INSERTPS")
def insertps(op):
    lane = 0 if op.is_memory(op.second) else op.imm >> 6
    body = [f"r.u32[{op.imm >> 4 & 3}] = b.u32[{lane}];"] + [f"r.u32[{i}] = 0;" for i in range(4) if op.imm >> i & 1]
    return block(op, body, b=op.b, start=op.a)


@on("BLENDPS", "BLENDPD")
def blend(op):
    kind = "u32" if op.name[-1] == "S" else "u64"
    n = 128 // BITS[kind]
    return block(op, lambda h: pick(kind, [i + (n if op.imm >> (h * n + i) & 1 else 0) for i in range(n)]), op.a, op.b)


@on("BLENDVPS", "BLENDVPD", "PBLENDVB")
def blend_mask(op):
    kind = {"BLENDVPS": "u32", "BLENDVPD": "u64", "PBLENDVB": "u8"}[op.name]
    if op.vex and op.width == 256:
        mask = [f"const X64Half m = xh({half}{op.index(op.ops[3])});" for half in "vh"]
    else:
        mask = [f"const X64Half m = xh(v{op.index(op.ops[3]) if op.vex else 0});"]
    return block(op, lambda h: [mask[h]] + each(
        kind, f"r.{kind}[i] = m.{kind}[i] >> {BITS[kind] - 1} ? b.{kind}[i] : a.{kind}[i];"), op.a, op.b)


@on("BROADCASTSS")
def broadcast(op):
    if op.width == 128:
        return block(op, pick("u32", [0] * 4), op.only)
    lanes = "{.u32 = __builtin_shufflevector(A.half[0].u32, A.half[0].u32, 0, 0, 0, 0)}"
    return both_halves(op, [lanes, lanes], op.only)


@on("INSERTF128")
def insertf128(op):
    return both_halves(op, ["B.half[0]", "A.half[1]"] if op.imm & 1 == 0 else ["A.half[0]", "B.half[0]"], op.a, op.b)


@on("EXTRACTF128")
def extractf128(op):
    source = f"xh({'vh'[op.imm & 1]}{op.index(op.ops[1])})"
    op.width = 128
    return block(op, [], start=source)


@on("PERM2F128")
def perm2f128(op):
    """Each half of the result is any half of a or b, or zero."""
    picks = [op.imm >> 4 * half & 15 for half in (0, 1)]
    return both_halves(op, ["{.v = {0}}" if p & 8 else f"{'AB'[p >> 1 & 1]}.half[{p & 1}]" for p in picks], op.a, op.b)


@on("BROADCASTF128")
def broadcastf128(op):
    return both_halves(op, ["A.half[0]", "A.half[0]"], op.source(op.ops[-1], 16))


@on("PINSRB", "PINSRW", "PINSRD", "PINSRQ")
def insert(op):
    bits = {"B": 8, "W": 16, "D": 32, "Q": 64}[op.name[-1]]
    return block(op, [f"r.u{bits}[{op.imm % (128 // bits)}] = {op.t.get(op.ins, op.second)};"], start=op.a)


@on("PEXTRB", "PEXTRW", "PEXTRD", "PEXTRQ", "EXTRACTPS")
def extract(op):
    bits = {"B": 8, "W": 16, "D": 32, "Q": 64, "S": 32}[op.name[-1]]
    return [op.t.put(op.ins, 0, f"xh(v{op.index(op.ops[1])}).u{bits}[{op.imm % (128 // bits)}]")]


# Integers

INTEGER = {
    **{f"PADD{k}": (b, "{a} + {b}") for k, b in zip("BWDQ", ("u8", "u16", "u32", "u64"))},
    **{f"PSUB{k}": (b, "{a} - {b}") for k, b in zip("BWDQ", ("u8", "u16", "u32", "u64"))},
    **{f"PCMPEQ{k}": (b, "{a} == {b}") for k, b in zip("BWDQ", ("s8", "s16", "s32", "s64"))},
    **{f"PCMPGT{k}": (b, "{a} > {b}") for k, b in zip("BWDQ", ("s8", "s16", "s32", "s64"))},
    **{f"PMIN{k}": (b, "{a} < {b} ? {a} : {b}") for k, b in {"SB": "s8", "SW": "s16", "SD": "s32", "UB": "u8", "UW": "u16", "UD": "u32"}.items()},
    **{f"PMAX{k}": (b, "{a} > {b} ? {a} : {b}") for k, b in {"SB": "s8", "SW": "s16", "SD": "s32", "UB": "u8", "UW": "u16", "UD": "u32"}.items()},
    "PMULLD": ("u32", "{a} * {b}"), "PMULLW": ("u16", "{a} * {b}"),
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
    if "?" not in expression and "(" not in expression:
        return block(op, [f"r.{kind} = {expression.format(a=f'a.{kind}', b=f'b.{kind}')};"], op.a, op.b)
    value = expression.format(a=f"a.{kind}[i]", b=f"b.{kind}[i]")
    return block(op, each(kind, f"r.{kind}[i] = {value};"), op.a, op.b)


@on("PMADDWD")
def pmaddwd(op):
    product = "(uint32_t)(a.s16[{0}] * b.s16[{0}])"
    return block(op, each("u32", f"r.u32[i] = {product.format('2 * i')} + {product.format('2 * i + 1')};"), op.a, op.b)


@on("PACKSSDW")
def packssdw(op):
    return block(op, [f"r.s16[{i}] = xv_sat16({'ab'[i // 4]}.s32[{i % 4}]);" for i in range(8)], op.a, op.b)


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
        source, b, n = op.a, op.b, "b.u64[0]" if op.width == 128 else "B.half[0].u64[0]"
        if arithmetic:
            value = f"a.s{bits}[i] >> ({n} < {bits} ? {n} : {bits - 1})"
        else:
            value = f"{n} < {bits} ? (uint64_t)a.u{bits}[i] {sign} {n} : 0"
    return block(op, each(f"u{bits}", f"r.u{bits}[i] = {value};"), source, b)


@on("PSLLDQ", "PSRLDQ")
def shift_bytes(op):
    n = min(op.imm, 16)
    lanes = [16 + i - n if i >= n else i for i in range(16)] if op.name == "PSLLDQ" else [i + n for i in range(16)]
    zero = "xh((x64_half){0})" if op.width == 128 else "xv((x64_half){0}, (x64_half){0})"
    if op.name == "PSLLDQ":  # lanes of zero, then of the source
        return block(op, pick("u8", lanes), zero, op.only)
    return block(op, pick("u8", lanes), op.only, zero)


@on("PALIGNR")
def palignr(op):
    n = op.imm
    if n > 16:
        return block(op, [f"r.u8[{i}] = a.u8[{i + n - 16}];" for i in range(16) if i + n < 32], op.a, op.b)
    return block(op, [f"r.u8 = __builtin_shufflevector(b.u8, a.u8, {', '.join(str(i + n) for i in range(16))});"], op.a, op.b)


@on(*[f"PMOV{sign}X{pair}" for sign in "SZ" for pair in ("BW", "BD", "BQ", "WD", "WQ", "DQ")])
def extend(op):
    size = {"B": 8, "W": 16, "D": 32, "Q": 64}
    sign = "s" if op.name[4] == "S" else "u"
    narrow, wide = (f"{sign}{size[k]}" for k in op.name[-2:])
    source, n = op.source(op.ops[-1], op.width // 8 * BITS[narrow] // BITS[wide]), 128 // BITS[wide]
    if op.width == 128:
        return block(op, each(wide, f"r.{wide}[i] = a.{narrow}[i];"), source)
    return block(op, lambda h: each(wide, f"r.{wide}[i] = A.half[0].{narrow}[{h * n} + i];"), source)


# Control register

@on("STMXCSR", "LDMXCSR")
def mxcsr(op):
    place = op.t.memory(op.ins, 32)
    return [f"{place} = ctx->mxcsr;" if op.name == "STMXCSR" else f"@save x64_set_mxcsr(ctx, {place}); @load"]


def translate_simd(t, ins):
    """The C lines, or None when the instruction is not one of these."""
    handler = HANDLERS.get(ins.mnemonic)
    if handler is None or ins.op_code().encoding not in (EncodingKind.LEGACY, EncodingKind.VEX):
        return None
    # MOVSD and CMPSD are also string instructions, and MMX has some of these names
    if ins.is_string_instruction or any(ins.op_kind(i) == OpKind.REGISTER and ins.op_register(i) in MMX for i in range(ins.op_count)):
        return None
    return handler(Op(t, ins))
