# SPDX-License-Identifier: GPL-2.0-or-later
"""One x86-64 instruction to C: integers, flags, control flow and strings (SSE and AVX are in simd.py).

Adapted from tools/x64recomp/recompiler.py of OlympusPort, by KaueSantosOFC. The generated code runs over
runtime/x64ctx.h. Names used in it: a and b are the operands, r the result, n a count, p an address; rax, cf, v0...
are the registers, which registers.py declares, as it does with what starts with @.
"""
from iced_x86 import Code, ConditionCode, FlowControl, MemorySizeExt, Mnemonic, OpKind, Register

import fpu
from simd import translate_simd

M = Mnemonic


def names(enum):
    return {getattr(enum, k): k for k in dir(enum) if not k.startswith("_") and isinstance(getattr(enum, k), int)}


MNEMONIC, CODE = names(Mnemonic), names(Code)
IMMEDIATES = {v for v, k in names(OpKind).items() if k.startswith("IMMEDIATE")}
NAMES = "rax rcx rdx rbx rsp rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15".split()
GPR = {}  # register: (name of the variable, bits, shift)
for i, name in enumerate(NAMES):
    legacy = i < 8
    GPR[getattr(Register, name.upper())] = (name, 64, 0)
    GPR[getattr(Register, "E" + name[1:].upper() if legacy else name.upper() + "D")] = (name, 32, 0)
    GPR[getattr(Register, name[1:].upper() if legacy else name.upper() + "W")] = (name, 16, 0)
    low = (name[1] + "L" if i < 4 else name[1:] + "L").upper() if legacy else name.upper() + "L"
    GPR[getattr(Register, low)] = (name, 8, 0)
    if i < 4:
        GPR[getattr(Register, name[1].upper() + "H")] = (name, 8, 8)
VECTOR = {getattr(Register, f"{kind}MM{i}"): i for kind in "XY" for i in range(16)}

FLAGS = ("cf", "pf", "zf", "sf", "of")  # DF is in no one's way: it is always kept
CONDITIONS = {
    ConditionCode.O: "of", ConditionCode.NO: "!of", ConditionCode.B: "cf", ConditionCode.AE: "!cf",
    ConditionCode.E: "zf", ConditionCode.NE: "!zf", ConditionCode.BE: "cf | zf",
    ConditionCode.A: "!(cf | zf)", ConditionCode.S: "sf", ConditionCode.NS: "!sf",
    ConditionCode.P: "pf", ConditionCode.NP: "!pf", ConditionCode.L: "sf != of",
    ConditionCode.GE: "sf == of", ConditionCode.LE: "zf | (sf != of)",
    ConditionCode.G: "!(zf | (sf != of))",
}
NOTHING = {M.NOP, M.ENDBR64, M.PREFETCHT0, M.PREFETCHT1, M.PREFETCHT2, M.PREFETCHNTA, M.PREFETCHW}
FENCES = {M.MFENCE, M.LFENCE, M.SFENCE}
FENCE = "__atomic_thread_fence(__ATOMIC_SEQ_CST);"
STOPS = {M.UD2, M.INT3, M.INT1, M.INT, M.HLT, M.CLI, M.STI}  # the last ones are not for programs: data taken as code


class Translator:
    """The fields describe the function being translated; functions.py fills them."""

    def __init__(self, base=0):
        self.base = base          # address the code was decoded at; rva 0 of the image
        self.functions = set()    # addresses of the functions that exist: direct calls
        self.inside = set()       # addresses of the instructions of this function
        self.calls = []           # and of its calls
        self.fixed = {}           # {address of a pointer: what is always in it}: the PLT's, to other modules
        self.prefix = ""          # of the names of the C functions
        self.jump_tables = {}     # address of an indirect jump: its targets
        self.live = set(FLAGS)    # flags that someone reads after this instruction
        self.takes_chain = False  # does the address of this instruction?
        self.missing = {}         # mnemonic: how many were not translated
        self.missing_at = []      # and where: (address, mnemonic)

    # Operands

    def width(self, ins, i):
        kind = ins.op_kind(i)
        if kind == OpKind.REGISTER:
            return GPR[ins.op_register(i)][1]
        if kind in IMMEDIATES:
            return self.width(ins, 0)
        return MemorySizeExt.size(ins.memory_size) * 8

    def reg(self, register):
        name, bits, shift = GPR[register]
        if bits == 64:
            return f"{name}"
        return f"(uint{bits}_t)({name} >> 8)" if shift else f"(uint{bits}_t){name}"

    def set_reg(self, register, value):
        """32-bit writes clear the upper half, 16 and 8-bit ones keep the rest."""
        name, bits, shift = GPR[register]
        if bits == 64:
            return f"{name} = {value};"
        if bits == 32:
            return f"{name} = (uint32_t)({value});"
        if shift:
            return f"{name} = ({name} & ~0xff00ull) | (uint64_t)(uint8_t)({value}) << 8;"
        return f"{name} = ({name} & ~{(1 << bits) - 1:#x}ull) | (uint{bits}_t)({value});"

    def address(self, ins):
        """With `chain`, a 0 that makes ARM wait for the loads before (order.py), if this instruction takes it."""
        return self.plain_address(ins) + (" + chain" if self.takes_chain else "")

    def plain_address(self, ins):
        if ins.is_ip_rel_memory_operand:
            return f"ctx->image_base + {ins.ip_rel_memory_address - self.base:#x}ull"
        parts = []
        if ins.memory_segment in (Register.FS, Register.GS):
            parts.append("ctx->fs_base" if ins.memory_segment == Register.FS else "ctx->gs_base")
        registers = [r for r in (ins.memory_base, ins.memory_index) if r != Register.NONE]
        if ins.memory_base != Register.NONE:
            parts.append(self.reg(ins.memory_base))
        if ins.memory_index != Register.NONE:
            index, scale = self.reg(ins.memory_index), ins.memory_index_scale
            parts.append(f"({index}) * {scale}" if scale > 1 else index)
        if ins.memory_displacement or not parts:
            displacement = ins.memory_displacement
            parts.append(f"{displacement:#x}ull" if displacement < 1 << 63 else f"-{(1 << 64) - displacement:#x}ull")
        text = " + ".join(parts).replace("+ -", "- ")
        if any(GPR[r][1] == 32 for r in registers):  # address size prefix: the sum wraps at 32 bits
            return f"(uint32_t)({text})"
        return text

    def memory(self, ins, bits):
        return f"X64_M{bits}({self.address(ins)})"

    def get(self, ins, i, bits=None):
        kind, bits = ins.op_kind(i), bits or self.width(ins, i)
        if kind == OpKind.REGISTER:
            return self.reg(ins.op_register(i))
        if kind in IMMEDIATES:
            return f"{ins.immediate(i) & ((1 << bits) - 1):#x}ull"
        return self.memory(ins, bits)

    def put(self, ins, i, value):
        if ins.op_kind(i) == OpKind.REGISTER:
            return self.set_reg(ins.op_register(i), value)
        bits = self.width(ins, i)
        return f"{self.memory(ins, bits)} = (uint{bits}_t)({value});"

    # Flags: only the ones somebody reads are computed

    def flags(self, **values):
        return " ".join(f"{flag} = {value};" for flag, value in values.items() if flag in self.live)

    def result_flags(self, w, **others):
        return self.flags(zf="r == 0", sf=f"r >> {w - 1} & 1", pf="x64_parity((uint8_t)r)", **others)

    def add_flags(self, w, **others):
        return self.result_flags(w, of=f"((a ^ r) & (b ^ r)) >> {w - 1} & 1", **{"cf": "r < a", **others})

    def sub_flags(self, w, **others):
        return self.result_flags(w, of=f"((a ^ b) & (a ^ r)) >> {w - 1} & 1", **{"cf": "a < b", **others})

    # Code addresses

    def rva(self, address):
        return address - self.base

    def go(self, target):
        """Leaves the function to an address known now."""
        if target in self.functions:
            return f"@leave {self.prefix}f_{self.rva(target):x}(ctx); return;"
        return f"@leave x64_dispatch(ctx, ctx->image_base + {self.rva(target):#x}ull); return;"

    def pointed(self, ins):
        """Where a jump or call through memory always goes, or None."""
        return self.fixed.get(ins.ip_rel_memory_address) if ins.is_ip_rel_memory_operand else None

    def jump(self, ins):
        target = ins.near_branch_target
        if target not in self.inside:
            return self.go(target)
        spin = target <= ins.ip and not any(target <= call <= ins.ip for call in self.calls)
        return ("X64_SPIN_POINT(spins); " if spin else "") + f"goto L_{self.rva(target):x};"

    def trap(self, ins, what):
        return f'@save x64_trap(ctx, ctx->image_base + {self.rva(ins.ip):#x}ull, "{what}");'

    # Translation

    def translate(self, ins, live=FLAGS):
        """The C statements of an instruction."""
        self.live = set(live)
        lines = translate_simd(self, ins)
        if lines is None:
            handler = HANDLERS.get(ins.mnemonic)
            lines = handler(self, ins) if handler else None
        if lines is None:
            name = MNEMONIC[ins.mnemonic]
            self.missing[name] = self.missing.get(name, 0) + 1
            self.missing_at.append((ins.ip, name))
            return [self.trap(ins, f"{name}: instrução sem tradução")]
        return [line for line in ([lines] if isinstance(lines, str) else lines) if line]


HANDLERS = {}


def on(*mnemonics):
    def register(function):
        for mnemonic in mnemonics:
            HANDLERS[mnemonic] = function
        return function
    return register


def block(*lines):
    return ["{"] + ["    " + line for line in lines if line] + ["}"]


# Moves

@on(*NOTHING)
def nothing(t, ins):
    return []


@on(*FENCES)
def fence(t, ins):
    return FENCE


@on(M.PAUSE)
def pause(t, ins):
    return "x64_yield();"


@on(*STOPS)
def stop(t, ins):
    return [t.trap(ins, MNEMONIC[ins.mnemonic]), "return;"]


@on(M.MOV)
def mov(t, ins):
    registers = [ins.op_register(i) for i in (0, 1) if ins.op_kind(i) == OpKind.REGISTER]
    if any(r not in GPR for r in registers):
        return None  # segment registers
    return t.put(ins, 0, t.get(ins, 1))


@on(M.MOVZX, M.MOVSX, M.MOVSXD)
def extend(t, ins):
    value = t.get(ins, 1)
    if ins.mnemonic != M.MOVZX:
        value = f"(uint64_t)(int64_t)(int{t.width(ins, 1)}_t)({value})"
    return t.set_reg(ins.op0_register, value)


@on(M.MOVBE)
def movbe(t, ins):
    return t.put(ins, 0, f"__builtin_bswap{t.width(ins, 0)}({t.get(ins, 1)})")


@on(M.BSWAP)
def bswap(t, ins):
    if t.width(ins, 0) == 16:  # undefined
        return None
    return t.put(ins, 0, f"__builtin_bswap{t.width(ins, 0)}({t.get(ins, 0)})")


@on(M.LEA)
def lea(t, ins):
    return t.set_reg(ins.op0_register, t.address(ins))


@on(M.PUSH)
def push(t, ins):
    if ins.op0_kind == OpKind.REGISTER and ins.op0_register not in GPR:
        return None
    bits = -ins.stack_pointer_increment * 8
    return f"{{ uint{bits}_t a = {t.get(ins, 0, bits)}; rsp -= {bits // 8}; X64_M{bits}(rsp) = a; }}"


@on(M.POP)
def pop(t, ins):
    if ins.op0_kind == OpKind.REGISTER and ins.op0_register not in GPR:
        return None
    size = ins.stack_pointer_increment  # an address with RSP and POP RSP itself see it already moved
    return f"{{ uint{size * 8}_t a = X64_M{size * 8}(rsp); rsp += {size}; {t.put(ins, 0, 'a')} }}"


@on(M.LEAVE)
def leave(t, ins):
    if ins.code != Code.LEAVEQ:
        return None
    return "rsp = rbp + 8; rbp = X64_M64(rbp);"


GET_RFLAGS = ("(0x202 | cf | (uint64_t)pf << 2 | (uint64_t)zf << 6 | (uint64_t)sf << 7 | (uint64_t)ctx->df << 10 | "
              "(uint64_t)of << 11)")


def set_rflags(value):
    return (f"{{ const uint64_t a = {value}; cf = a & 1; pf = a >> 2 & 1; zf = a >> 6 & 1; sf = a >> 7 & 1; "
            "ctx->df = a >> 10 & 1; of = a >> 11 & 1; }")


@on(M.PUSHFQ)
def pushfq(t, ins):
    return f"rsp -= 8; X64_M64(rsp) = {GET_RFLAGS};"


@on(M.POPFQ)
def popfq(t, ins):
    return set_rflags("X64_M64(rsp)") + " rsp += 8;"


@on(M.LAHF)
def lahf(t, ins):
    return t.set_reg(Register.AH, GET_RFLAGS)


@on(M.SAHF)
def sahf(t, ins):
    return set_rflags(f"({GET_RFLAGS} & ~0xd5ull) | (rax >> 8 & 0xd5)")


@on(M.CBW, M.CWDE, M.CDQE)
def sign_extend_rax(t, ins):
    to, bits = {M.CBW: (Register.AX, 8), M.CWDE: (Register.EAX, 16), M.CDQE: (Register.RAX, 32)}[ins.mnemonic]
    return t.set_reg(to, f"(uint64_t)(int64_t)(int{bits}_t)rax")


@on(M.CWD, M.CDQ, M.CQO)
def sign_to_rdx(t, ins):
    to, bits = {M.CWD: (Register.DX, 16), M.CDQ: (Register.EDX, 32), M.CQO: (Register.RDX, 64)}[ins.mnemonic]
    return t.set_reg(to, f"(int{bits}_t)rax < 0 ? ~0ull : 0")


@on(M.CLC, M.STC, M.CMC, M.CLD, M.STD)
def one_flag(t, ins):
    return {M.CLC: "cf = 0;", M.STC: "cf = 1;", M.CMC: "cf ^= 1;", M.CLD: "ctx->df = 0;",
            M.STD: "ctx->df = 1;"}[ins.mnemonic]


def atomic(t, ins, width):
    """The address of an indivisible operation. x86 takes any; ARM only multiples of the size, and faults otherwise."""
    return f"x64_aligned(ctx, {t.address(ins)}, {width // 8})"


# Arithmetic

@on(M.ADD, M.SUB, M.CMP, M.AND, M.OR, M.XOR, M.TEST, M.INC, M.DEC, M.NEG, M.NOT)
def arithmetic(t, ins):
    m, w = ins.mnemonic, t.width(ins, 0)
    operator = {M.ADD: "+", M.INC: "+", M.SUB: "-", M.CMP: "-", M.DEC: "-", M.AND: "&", M.TEST: "&", M.OR: "|",
                M.XOR: "^", M.NEG: "-", M.NOT: "^"}[m]
    b = "1" if m in (M.INC, M.DEC) else "(uint64_t)-1" if m == M.NOT else t.get(ins, 0 if m == M.NEG else 1, w)
    a = "0" if m == M.NEG else t.get(ins, 0)
    if m in (M.XOR, M.SUB) and ins.op0_kind == ins.op1_kind == OpKind.REGISTER and ins.op0_register == ins.op1_register:
        a = b = "0"  # the usual way of writing a 0: it does not depend on what was there (calls.py)
    locked = ins.has_lock_prefix
    if locked:  # the other cores may write the same address: one indivisible operation, and a barrier like on x86
        name = {"+": "add", "-": "sub", "&": "and", "|": "or", "^": "xor"}[operator]
        if m == M.NEG:
            return None
        lines = [f"uint{w}_t b = (uint{w}_t)({b}), a = __atomic_fetch_{name}((uint{w}_t *)(uintptr_t){atomic(t, ins, w)}, b, "
                 f"__ATOMIC_SEQ_CST), r = (uint{w}_t)(a {operator} b);", "(void)r; " + FENCE]
    else:
        lines = [f"uint{w}_t a = (uint{w}_t)({a}), b = (uint{w}_t)({b}), r = (uint{w}_t)(a {operator} b);"]
    if m in (M.AND, M.OR, M.XOR, M.TEST):
        flags = t.result_flags(w, cf="0", of="0")
    elif m in (M.INC, M.DEC):  # these keep CF
        keep, t.live = t.live, t.live - {"cf"}
        flags = (t.add_flags if m == M.INC else t.sub_flags)(w)
        t.live = keep
    elif m != M.NOT:
        flags = (t.add_flags if m == M.ADD else t.sub_flags)(w)
    else:
        flags = ""
    store = None if locked or m in (M.CMP, M.TEST) else t.put(ins, 0, "r")
    return block(*lines, store, flags) if store or flags or locked else []


@on(M.ADC, M.SBB)
def with_carry(t, ins):
    if ins.has_lock_prefix:
        return None
    w = t.width(ins, 0)
    a, b = t.get(ins, 0), t.get(ins, 1, w)
    if ins.mnemonic == M.ADC:
        line = f"r = (uint{w}_t)(a + b + c);"
        flags = t.add_flags(w, cf="r < a || (c && r == a)")
    else:
        line = f"r = (uint{w}_t)(a - b - c);"
        flags = t.sub_flags(w, cf="a < b || (c && a == b)")
    return block(f"uint{w}_t a = (uint{w}_t)({a}), b = (uint{w}_t)({b}), r; const uint8_t c = cf; {line}",
                 t.put(ins, 0, "r"), flags)


@on(M.MUL, M.IMUL)
def multiply(t, ins):
    w, count = t.width(ins, 0), ins.op_count
    signed = "" if ins.mnemonic == M.IMUL else "u"
    wide = {64: "__int128", 32: "int64_t", 16: "int32_t", 8: "int32_t"}[w]
    wide = ("unsigned " if w == 64 else "u") + wide if signed else wide
    if count == 1:
        a, b = t.reg({64: Register.RAX, 32: Register.EAX, 16: Register.AX, 8: Register.AL}[w]), t.get(ins, 0)
    else:
        a, b = t.get(ins, count - 2), t.get(ins, count - 1, w)
    overflow = f"r != ({wide})({signed}int{w}_t)r"
    lines = [f"const {wide} r = ({wide})({signed}int{w}_t)({a}) * ({signed}int{w}_t)({b});"]
    if count > 1:
        lines.append(t.set_reg(ins.op0_register, f"(uint{w}_t)r"))
    elif w == 8:
        lines.append(t.set_reg(Register.AX, "r"))
    else:
        low, high = {64: (Register.RAX, Register.RDX), 32: (Register.EAX, Register.EDX), 16: (Register.AX, Register.DX)}[w]
        lines += [t.set_reg(low, f"(uint{w}_t)r"), t.set_reg(high, f"(uint{w}_t)(r >> {w})")]
    return block(*lines, t.flags(cf=overflow, of=overflow))


@on(M.DIV, M.IDIV)
def divide(t, ins):
    w, name = t.width(ins, 0), MNEMONIC[ins.mnemonic].lower()
    low, high = {64: (Register.RAX, Register.RDX), 32: (Register.EAX, Register.EDX), 16: (Register.AX, Register.DX),
                 8: (Register.AL, Register.AH)}[w]
    wide = {64: "unsigned __int128", 32: "uint64_t", 16: "uint32_t", 8: "uint16_t"}[w]
    return block(
        f"uint{w}_t q, r;",
        f"if (!x64_{name}{w}(({wide})({t.reg(high)}) << {w} | ({t.reg(low)}), {t.get(ins, 0)}, &q, &r)) "
        f"{{ {t.trap(ins, 'divisão por zero ou resultado grande demais')} return; }}",
        t.set_reg(low, "q"), t.set_reg(high, "r"))


# Shifts and bits

def count_of(t, ins, i, w):
    """The count of a shift: a number when the instruction has it, or None for CL."""
    if ins.op_kind(i) in IMMEDIATES:
        return ins.immediate(i) & (63 if w == 64 else 31)
    return None


def shift_block(t, ins, w, count, code, declare=""):
    """`code` changes r, n being the count; a count of 0 changes nothing, flags included."""
    start = f"uint{w}_t a = (uint{w}_t)({t.get(ins, 0)}), r = a;" + declare
    if count is None:
        return block(start, f"const unsigned n = (uint8_t)rcx & {63 if w == 64 else 31};",
                     "if (n) {", *["    " + c for c in code if c], "}", t.put(ins, 0, "r"))
    if count == 0:
        return t.put(ins, 0, t.get(ins, 0))
    return block(start, f"enum {{ n = {count} }};", *code, t.put(ins, 0, "r"))


@on(M.SHL, M.SAL, M.SHR, M.SAR)
def shift(t, ins):
    w, m, count = t.width(ins, 0), ins.mnemonic, count_of(t, ins, 1, t.width(ins, 0))
    # 8 and 16-bit values can be shifted by more than they have: the sum is done in 64 bits. OF is only defined
    # for a count of 1.
    if m in (M.SHL, M.SAL):
        code = [f"r = (uint{w}_t)((uint64_t)a << n);",
                t.flags(cf=f"n <= {w} ? (uint64_t)a >> ({w} - n) & 1 : 0", of=f"(a ^ r) >> {w - 1} & 1")]
    elif m == M.SHR:
        code = [f"r = (uint{w}_t)((uint64_t)a >> n);", t.flags(cf="(uint64_t)a >> (n - 1) & 1", of=f"a >> {w - 1}")]
    else:
        code = [f"r = (uint{w}_t)((int64_t)(int{w}_t)a >> n);",
                t.flags(cf=f"(int64_t)(int{w}_t)a >> (n - 1) & 1", of="0")]
    return shift_block(t, ins, w, count, code + [t.result_flags(w)])


@on(M.ROL, M.ROR)
def rotate(t, ins):
    w, count = t.width(ins, 0), count_of(t, ins, 1, t.width(ins, 0))
    left, right = ("<<", ">>") if ins.mnemonic == M.ROL else (">>", "<<")
    code = [f"r = (uint{w}_t)(a {left} n % {w} | a {right} (0u - n) % {w});"]
    if ins.mnemonic == M.ROL:
        code.append(t.flags(cf="r & 1", of=f"(r >> {w - 1} ^ r) & 1"))
    else:
        code.append(t.flags(cf=f"r >> {w - 1}", of=f"(r >> {w - 1} ^ r >> {w - 2}) & 1"))
    return shift_block(t, ins, w, count, code)


@on(M.RCL, M.RCR)
def rotate_carry(t, ins):
    w, count = t.width(ins, 0), count_of(t, ins, 1, t.width(ins, 0))
    if ins.mnemonic == M.RCL:
        step = f"const uint8_t out = r >> {w - 1}; r = (uint{w}_t)(r << 1 | c); c = out;"
        of = f"(r >> {w - 1} ^ c) & 1"
    else:
        step = f"const uint8_t out = r & 1; r = (uint{w}_t)(r >> 1 | (uint{w}_t)c << {w - 1}); c = out;"
        of = f"(r >> {w - 1} ^ r >> {w - 2}) & 1"
    return shift_block(t, ins, w, count, [f"for (unsigned i = 0; i < n % {w + 1}; ++i) {{ {step} }}",
                                          "cf = c;", t.flags(of=of)], " uint8_t c = cf;")


@on(M.SHLD, M.SHRD)
def double_shift(t, ins):
    w, count = t.width(ins, 0), count_of(t, ins, 2, t.width(ins, 0))
    b = f" const uint{w}_t b = {t.get(ins, 1)};"
    wide = "unsigned __int128" if w == 64 else "uint64_t"
    if ins.mnemonic == M.SHLD:
        code = [f"const {wide} x = ({wide})a << {w} | b; r = (uint{w}_t)(x << n >> {w});", t.flags(cf=f"x >> ({2 * w} - n) & 1")]
    else:
        code = [f"const {wide} x = ({wide})b << {w} | a; r = (uint{w}_t)(x >> n);", t.flags(cf="x >> (n - 1) & 1")]
    return shift_block(t, ins, w, count, code + [t.result_flags(w, of=f"(a ^ r) >> {w - 1} & 1")], b)


@on(M.BT, M.BTS, M.BTR, M.BTC)
def bit(t, ins):
    if ins.has_lock_prefix:
        return None
    w, where = t.width(ins, 0), f"({t.get(ins, 1)} & {t.width(ins, 0) - 1})"
    change = {M.BT: None, M.BTS: "a | b", M.BTR: "a & ~b", M.BTC: "a ^ b"}[ins.mnemonic]
    if ins.op0_kind == OpKind.MEMORY and ins.op1_kind == OpKind.REGISTER:  # the bit may be far from the address
        index = f"((int{w}_t)({t.get(ins, 1)}) >> {w.bit_length() - 1}) * {w // 8}"
        place = f"X64_M{w}({t.address(ins)} + (uint64_t)(int64_t)({index}))"
        store = f"{place} = (uint{w}_t)({change});"
    else:
        place, store = t.get(ins, 0), t.put(ins, 0, change)
    return block(f"const uint{w}_t a = {place}, b = (uint{w}_t)((uint{w}_t)1 << {where});",
                 t.flags(cf="(a & b) != 0") or "(void)a; (void)b;", store if change else None)


@on(M.BSF, M.BSR)
def bit_scan(t, ins):
    w = t.width(ins, 0)  # nothing found: the register stays as it was
    found = "__builtin_ctzll(a)" if ins.mnemonic == M.BSF else "63 - __builtin_clzll(a)"
    return block(f"const uint{w}_t a = {t.get(ins, 1)};", f"if (a) {{ {t.put(ins, 0, found)} }}", t.flags(zf="a == 0"))


@on(M.POPCNT, M.LZCNT, M.TZCNT)
def count_bits(t, ins):
    w = t.width(ins, 0)
    value = {M.POPCNT: "__builtin_popcountll(a)", M.LZCNT: f"a ? __builtin_clzll(a) - {64 - w} : {w}",
             M.TZCNT: f"a ? __builtin_ctzll(a) : {w}"}[ins.mnemonic]
    if ins.mnemonic == M.POPCNT:
        flags = t.flags(cf="0", of="0", sf="0", pf="0", zf="a == 0")
    else:
        flags = t.flags(cf="a == 0", zf="r == 0")
    return block(f"const uint{w}_t a = {t.get(ins, 1)}, r = (uint{w}_t)({value});", t.put(ins, 0, "r"), flags)


@on(M.ANDN)
def andn(t, ins):
    w = t.width(ins, 0)
    return block(f"const uint{w}_t r = ~{t.reg(ins.op1_register)} & {t.get(ins, 2)};", t.put(ins, 0, "r"),
                 t.flags(zf="r == 0", sf=f"r >> {w - 1}", cf="0", of="0"))


@on(M.BEXTR)
def bextr(t, ins):
    w = t.width(ins, 0)
    return block(f"const uint{w}_t a = {t.get(ins, 1)}; const uint32_t b = (uint32_t)({t.get(ins, 2)}), n = b >> 8 & 255;",
                 f"uint{w}_t r = (b & 255) < {w} ? a >> (b & 255) : 0; if (n < {w}) r &= ((uint{w}_t)1 << n) - 1;",
                 t.put(ins, 0, "r"), t.flags(zf="r == 0", cf="0", of="0"))


@on(M.BLSI, M.BLSR, M.BLSMSK)
def lowest_bit(t, ins):
    w = t.width(ins, 0)
    value, carry = {M.BLSI: ("a & -a", "a != 0"), M.BLSR: ("a & (a - 1)", "a == 0"),
                    M.BLSMSK: ("a ^ (a - 1)", "a == 0")}[ins.mnemonic]
    return block(f"const uint{w}_t a = {t.get(ins, 1)}, r = {value};", t.put(ins, 0, "r"),
                 t.flags(zf="r == 0", sf=f"r >> {w - 1}", cf=carry, of="0"))


# Exchanges. With memory they are indivisible and a barrier, as on x86.

@on(M.XCHG)
def exchange(t, ins):
    w = t.width(ins, 0)
    memory = next((i for i in (0, 1) if ins.op_kind(i) == OpKind.MEMORY), None)
    if memory is None:
        return block(f"const uint{w}_t a = {t.get(ins, 0)}, b = {t.get(ins, 1)};", t.put(ins, 0, "b"), t.put(ins, 1, "a"))
    return block(f"const uint{w}_t a = __atomic_exchange_n((uint{w}_t *)(uintptr_t){atomic(t, ins, w)}, "
                 f"{t.get(ins, 1 - memory)}, __ATOMIC_SEQ_CST);", FENCE, t.put(ins, 1 - memory, "a"))


@on(M.XADD)
def exchange_add(t, ins):
    w = t.width(ins, 0)
    if ins.op0_kind == OpKind.MEMORY:
        read = f"__atomic_fetch_add((uint{w}_t *)(uintptr_t){atomic(t, ins, w)}, b, __ATOMIC_SEQ_CST)"
        after = [FENCE, t.put(ins, 1, "a")]
    else:  # in this order: XADD AL, AL leaves the sum
        read, after = t.get(ins, 0), [t.put(ins, 1, "a"), t.put(ins, 0, "r")]
    return block(f"const uint{w}_t b = {t.get(ins, 1)}, a = {read}, r = (uint{w}_t)(a + b); (void)r;", *after, t.add_flags(w))


@on(M.CMPXCHG)
def compare_exchange(t, ins):
    w = t.width(ins, 0)
    rax = {64: Register.RAX, 32: Register.EAX, 16: Register.AX, 8: Register.AL}[w]
    start = f"const uint{w}_t a = {t.reg(rax)}, n = {t.get(ins, 1)};"
    if ins.op0_kind == OpKind.MEMORY:
        work = [f"uint{w}_t b = a; const int same = __atomic_compare_exchange_n((uint{w}_t *)(uintptr_t){atomic(t, ins, w)}, "
                "&b, n, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);", FENCE]
    else:
        work = [f"const uint{w}_t b = {t.get(ins, 0)}; const int same = a == b; if (same) {{ {t.put(ins, 0, 'n')} }}"]
    return block(start, *work, f"const uint{w}_t r = (uint{w}_t)(a - b); (void)r;", f"if (!same) {{ {t.set_reg(rax, 'b')} }}",
                 t.sub_flags(w))


@on(M.CMPXCHG16B)
def compare_exchange_16(t, ins):
    return f"zf = (uint8_t)x64_cas128({atomic(t, ins, 128)}, &rax, &rdx, rbx, rcx);"


# Strings

@on(M.MOVSB, M.MOVSW, M.MOVSD, M.MOVSQ, M.STOSB, M.STOSW, M.STOSD, M.STOSQ, M.LODSB, M.LODSW, M.LODSD, M.LODSQ,
    M.CMPSB, M.CMPSW, M.CMPSD, M.CMPSQ, M.SCASB, M.SCASW, M.SCASD, M.SCASQ)
def string(t, ins):
    if ins.memory_segment in (Register.FS, Register.GS):
        return None
    name = MNEMONIC[ins.mnemonic]
    kind, size = name[:4], {"B": 1, "W": 2, "D": 4, "Q": 8}[name[4]]
    w = size * 8
    rax = {64: Register.RAX, 32: Register.EAX, 16: Register.AX, 8: Register.AL}[w]
    repeat = ins.has_rep_prefix or ins.has_repne_prefix
    compare = kind in ("CMPS", "SCAS")
    source, target = f"X64_M{w}(rsi)", f"X64_M{w}(rdi)"
    move = {"MOVS": f"{target} = {source};", "STOS": f"{target} = {t.reg(rax)};", "LODS": t.set_reg(rax, source),
            "CMPS": f"a = {source}; b = {target};", "SCAS": f"a = {t.reg(rax)}; b = {target};"}[kind]
    if kind in ("MOVS", "CMPS", "LODS"):
        move += " rsi += step;"
    if kind != "LODS":
        move += " rdi += step;"
    start = f"const uint64_t step = ctx->df ? -{size}ull : {size};"
    if not compare:
        if not repeat:
            return block(start, move)
        lines = [start]
        if kind == "MOVS":  # one copy, unless it repeats a pattern by reading what it has just written
            lines += [f"if (!ctx->df && rdi - rsi >= rcx * {size}) {{",
                      f"    const uint64_t n = rcx * {size}; memmove((void *)(uintptr_t)rdi, (const void *)(uintptr_t)rsi, n);",
                      "    rdi += n; rsi += n; rcx = 0;", "}"]
        elif name == "STOSB":
            lines += ["if (!ctx->df) { memset((void *)(uintptr_t)rdi, (uint8_t)rax, rcx); "
                      "rdi += rcx; rcx = 0; }"]
        return block(*lines, f"for (; rcx; --rcx) {{ {move} }}")
    flags = f"const uint{w}_t r = (uint{w}_t)(a - b); (void)r; {t.sub_flags(w)}"
    if not repeat:
        return block(start, f"uint{w}_t a, b; {move} {flags}")
    end = "a != b" if ins.has_repe_prefix else "a == b"
    return block(start, "if (rcx) {", f"    uint{w}_t a, b;",  # a count of 0 changes nothing, flags included
                 f"    do {{ {move} --rcx; }} while (rcx && !({end}));", f"    {flags}", "}")


# Control flow

@on(M.JMP)
def jmp(t, ins):
    if ins.flow_control == FlowControl.UNCONDITIONAL_BRANCH:
        return t.jump(ins)
    if t.pointed(ins) is not None:
        return t.go(t.pointed(ins))
    target = t.get(ins, 0, 64)
    table = t.jump_tables.get(ins.ip)
    lines = [f"const uint64_t target = {target};"]
    if table:
        cases = " ".join(f"case {t.rva(a):#x}: goto L_{t.rva(a):x};" for a in sorted(set(table)) if a in t.inside)
        lines.append(f"switch (target - ctx->image_base) {{ {cases} }}")
        if t.inside.issuperset(table):  # it has nowhere else to go: calls.py counts on that
            return block(*lines, f'@over x64_trap(ctx, ctx->image_base + {t.rva(ins.ip):#x}ull, "salto fora da tabela");')
    return block(*lines, "@leave x64_dispatch(ctx, target); return;")


@on(M.CALL)
def call(t, ins):
    # What CALL pushes is a guest address, for the code that looks at it; RET does not use it
    lines = [f"rsp -= 8; X64_M64(rsp) = ctx->image_base + {t.rva(ins.ip + ins.len):#x}ull;"]
    target = t.pointed(ins)
    if ins.flow_control == FlowControl.INDIRECT_CALL and target is None:
        return block(f"const uint64_t target = {t.get(ins, 0, 64)};", *lines, "@save x64_dispatch(ctx, target); @load")
    if target is None:
        target = ins.near_branch_target
    known = f"{t.prefix}f_{t.rva(target):x}(ctx);" if target in t.functions else f"x64_dispatch(ctx, ctx->image_base + {t.rva(target):#x}ull);"
    return lines + [f"@save {known} @load"]


@on(M.RET)
def ret(t, ins):
    extra = ins.immediate(0) if ins.op_count else 0
    return f"rsp += {8 + extra}; @leave return;"


@on(M.JRCXZ, M.JECXZ)
def jump_rcx(t, ins):
    return f"if ({'rcx' if ins.mnemonic == M.JRCXZ else '(uint32_t)rcx'} == 0) {{ {t.jump(ins)} }}"


@on(M.LOOP, M.LOOPE, M.LOOPNE)
def loop(t, ins):
    also = {M.LOOP: "", M.LOOPE: " && zf", M.LOOPNE: " && !zf"}[ins.mnemonic]
    return f"if (--rcx != 0{also}) {{ {t.jump(ins)} }}"


def conditional(t, ins):
    condition, name = CONDITIONS[ins.condition_code], MNEMONIC[ins.mnemonic]
    if name.startswith("SET"):
        return t.put(ins, 0, condition)
    if name.startswith("CMOV"):
        move = f"if ({condition}) {{ {t.put(ins, 0, 'a')} }}"
        if t.width(ins, 0) == 32:  # the upper half is cleared even when nothing moves
            move += f" else {{ {t.put(ins, 0, t.get(ins, 0))} }}"
        return block(f"const uint{t.width(ins, 0)}_t a = {t.get(ins, 1)};", move)
    return f"if ({condition}) {{ {t.jump(ins)} }}"


for value, name in MNEMONIC.items():
    if name.startswith(("SET", "CMOV")) and name not in ("SETSSBSY",) or name in (
            "JO JNO JB JAE JE JNE JBE JA JS JNS JP JNP JL JGE JLE JG".split()):
        HANDLERS.setdefault(value, conditional)
HANDLERS.update(fpu.HANDLERS)
