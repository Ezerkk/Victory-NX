#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What calls.py takes for sure: what each instruction reads and writes, for every form that forms.py makes, and what
functions made here need, change and give back."""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "recomp")]
from iced_x86 import Decoder, InstructionInfoFactory, Mnemonic as M, OpAccess, RegisterExt, RflagsBits  # noqa: E402
import calls  # noqa: E402
import forms  # noqa: E402
import functions  # noqa: E402
from registers import BIT, bits, chosen  # noqa: E402

READ = {OpAccess.READ, OpAccess.READ_WRITE, OpAccess.COND_READ, OpAccess.READ_COND_WRITE}
WRITE = {OpAccess.WRITE, OpAccess.READ_WRITE}
MAYBE = {OpAccess.COND_WRITE, OpAccess.READ_COND_WRITE}
FLAGS = {"cf": RflagsBits.CF, "pf": RflagsBits.PF, "zf": RflagsBits.ZF, "sf": RflagsBits.SF, "of": RflagsBits.OF}


def halves(register):
    """The variables where a register is, and if it fills them."""
    whole = RegisterExt.full_register(register)
    if RegisterExt.is_gpr(register):
        size = RegisterExt.size(register)
        return [(forms.integer.GPR[register][0], size >= 4)]
    if RegisterExt.is_ymm(whole) or RegisterExt.is_xmm(whole) or RegisterExt.is_zmm(whole):
        n = RegisterExt.number(register)
        return [(f"v{n}", True)] + [(f"h{n}", True)] * (not RegisterExt.is_xmm(register))  # a VEX one writes the ZMM
    return []


# Where the translation is more exact than what iced-x86 says of the instruction in general: a shift by 0, the half that is
# not taken, OF put back as it was, registers that keep what they have
EXACT = {M.SHLD, M.SHRD, M.VEXTRACTF128, M.SAHF, M.VZEROUPPER}
checked, FACTORY = 0, InstructionInfoFactory()


def check(raw, _, body):
    """The text of an instruction against what iced-x86 says of it."""
    global checked
    ins = next(iter(Decoder(64, raw, ip=0)))
    info = FACTORY.info(ins)
    reads, writes, changes, site = calls.effects(calls.spread([body], [[]], {})[0][0])
    writes &= (1 << calls.PERHAPS) - 1
    read = wrote = maybe = 0
    for used in info.used_registers():
        for name, fills in halves(used.register):
            read |= BIT[name] * (used.access in READ)
            wrote |= BIT[name] * (used.access in WRITE)
            maybe |= BIT[name] * (used.access in MAYBE or used.access in WRITE and not fills)
    for name, flag in FLAGS.items():
        read |= BIT[name] * (ins.rflags_read & flag != 0)
        wrote |= BIT[name] * (ins.rflags_modified & flag != 0)
    # What it reads has to be known: only the operations that do not depend on it are left out, as XOR of a register with itself
    unread = read & ~reads
    assert ins.mnemonic in EXACT or not unread or not reads & unread and unread & writes == unread, f"{ins}: lê {chosen(unread)} e o texto não"
    assert not writes & read & ~unread, f"{ins}: {chosen(writes & read)} é lido antes"
    assert ins.mnemonic in EXACT or not changes & ~(wrote | maybe), f"{ins}: não grava {chosen(changes & ~(wrote | maybe))}"
    assert not writes & ~changes, f"{ins}: {chosen(writes & ~changes)}"
    checked += 1


forms.every(check)

START = 0x1000


def program(entries="a", **codes):
    """Functions that call each other: a at 0x1000, b at 0x2000... Only `entries` are called from outside."""
    starts = {name: START * (i + 1) for i, name in enumerate(codes)}
    data, sizes = bytearray(START * (len(codes) + 2)), {}
    for name, code in codes.items():
        code = bytes.fromhex("".join(code))
        data[starts[name]:starts[name] + len(code)] = code
        sizes[starts[name]] = len(code)
    image = functions.Image(bytes(data), [(START, len(data))], sizes)
    image.symbols = {name: starts[name] for name in entries}
    made = functions.Program(image)
    return made, {name: made.prepare().functions[start] for name, start in starts.items()}


def call(place, target):
    return "e8" + (target - place - 5).to_bytes(4, "little", signed=True).hex()


def names(text):
    return bits(text.split())


PUSH, POP, RET = "53", "5b", "c3"  # RBX
RBX_ARGUMENT, RESULT = "4889fb", "4889d8"  # mov rbx, rdi; mov rax, rbx
one = {  # code: what is not given back, what is needed, whether nothing is saved any more
    "guarda e devolve": ([PUSH, RBX_ARGUMENT, RESULT, POP, RET], "", "rdi", True),
    "não devolve": ([RBX_ARGUMENT, RESULT, RET], "rbx", "rdi", False),
    "devolve outro": ([PUSH, "55", RBX_ARGUMENT, RESULT, POP, "5d", RET], "rbx rbp", "rsp rdi rbx rbp", False),
    "um caminho não devolve": ([PUSH, RBX_ARGUMENT, "4885ff", "7402", POP, RET, "4883c408", RET], "rbx", "rsp rdi rbx", False),
    "guarda num caminho só": (["4885ff", "7405", PUSH, RBX_ARGUMENT, POP, RET, RET], "", "rdi", True),
    "guarda com mov": (["4883ec10", "48895c2408", RBX_ARGUMENT, RESULT, "488b5c2408", "4883c410", RET], "", "rdi", True),
    "olha o que guardou": ([PUSH, "488b0424", RBX_ARGUMENT, POP, RET], "", "rsp rbx rdi", False),
    "grava em cima do que guardou": ([PUSH, "48893c24", RBX_ARGUMENT, POP, RET], "rbx", "rsp rbx rdi", False),
    "grava metade em cima": ([PUSH, "897c2404", RBX_ARGUMENT, POP, RET], "rbx", "rsp rbx rdi", False),
    "usa depois de devolver": ([PUSH, RBX_ARGUMENT, POP, RESULT, RET], "", "rsp rbx rdi", False),
    "quadro com rbp": (["55", "4889e5", PUSH, RBX_ARGUMENT, RESULT, POP, "5d", RET], "", "rdi", True),
    "leave": (["55", "4889e5", "4883ec20", "48897df8", "488b45f8", "c9", RET], "", "rsp rdi", True),
    "pilha alinhada": (["55", "4889e5", "4883e4e0", "4889f8", "4889ec", "5d", RET], "", "rdi", True),
    "pilha com índice desconhecido": (["55", "4889e5", "4829fc", "4889ec", "5d", RET], "", "rsp rdi", True),
    "pilha que não volta": (["4883ec08", RET], "rsp", "rsp", False),
    "ret com número": (["c20800"], "rsp", "rsp", False),
    "outra pilha": (["4889fc", RET], "rsp", "rdi", False),
    "xor não lê": (["31c0", RET], "", "", False),
    "sbb lê": (["4819c0", RET], "", "rax cf", False),
    "resultado num caminho": (["4885ff", "7403", "4889f8", RET], "", "rdi", False),
}
for name, (code, lost, needs, less) in one.items():
    _, made = program(a=code)
    got = made["a"]
    low = got.needs & (1 << calls.PERHAPS) - 1
    assert (got.changed, low, got.out != 0) == (names(lost), names(needs), less), \
        f"{name}: não devolve {chosen(got.changed)}, precisa de {chosen(low)}, {got.out:#x}"

# What one gives to the other
_, made = program(a=["31ff", call(0x1002, 0x2000), RET], b=["4889f8", RET])
assert made["b"].arguments == ["rdi"] and made["b"].result == "rax" and made["a"].arguments == [], made["b"].arguments  # nobody calls A but by its address
text, made = program(a=[PUSH, RBX_ARGUMENT, call(0x1004, 0x2000), "4801d8", POP, RET], b=[RBX_ARGUMENT, RET])
assert made["a"].changed == 0 and made["a"].out  # B changes RBX: it goes through the context, and who calls A does not look there
assert "rbx = ctx->rbx;" in text.translate(0x1000).split("f_2000_in(")[1], text.translate(0x1000)
assert "ctx->rbx = rbx;" in text.translate(0x2000)
# RAX is what who calls had, on one path: it goes to the context before, and comes back
text, made = program(a=["4889f0", call(0x1003, 0x2000), RET], b=["4885ff", "7403", "4889f8", RET])
assert not made["b"].sure & BIT["rax"] and "ctx->rax = rax;" in text.translate(0x1000).split("f_2000_in(")[0], text.translate(0x1000)
# An argument that only a call by address may want: it is written for it, and is not one of who does not know about it
text, made = program(a=["4889f7", call(0x1003, 0x2000), RET], b=["ff16", RET])  # call [rsi]
assert made["b"].arguments == ["rsp", "rsi"] and "ctx->rdi = rdi;" in text.translate(0x1000), text.translate(0x1000)
text, made = program(a=["48c7c705000000", call(0x1007, 0x2000), RET], b=["ffe6"])  # jmp rsi
assert "ctx->rdi = rdi;" in text.translate(0x1000) and made["b"].result is None and "ctx->rsi = rsi; x64_dispatch" in text.translate(0x2000)
# Results nobody wants are not kept, unless the address is known outside
for entries, kept in (("a", False), ("ab", True)):
    text, made = program(entries, a=[call(0x1000, 0x2000), "31d2", RET], b=["31d2", "31c0", RET])
    assert ("ctx->rdx = rdx;" in text.translate(0x2000)) == kept, text.translate(0x2000)
    assert ("x64_trap" in text.translate(0x2000).split("\n")[0]) == (not kept), text.translate(0x2000)
# Jumps to each other: the results are the same, so that C can jump too
text, made = program(a=["ffcf", "e9" + call(0x1002, 0x2000)[2:]], b=["85ff", "7405", "e9" + call(0x2004, 0x1000)[2:], "4889f0", RET])
assert made["a"].result == made["b"].result == "rax" and "return f_2000_in(" in text.translate(0x1000), text.translate(0x1000)
# A conditional one: on the other path nothing of what that function writes is written
_, made = program(a=["4885ff", "0f84" + (0x2000 - 0x1009).to_bytes(4, "little").hex(), RET], b=["31c0", RET])
assert made["b"].sure & BIT["rax"] and not made["a"].sure & BIT["rax"]
# With the flags on their way
text, made = program(a=["4839f7", "e9" + call(0x1003, 0x2000)[2:]], b=["0f92c0", "0fb6c0", RET])
assert made["b"].needs & BIT["cf"] and "ctx->cf = cf" in text.translate(0x1000), text.translate(0x1000)
# A part of a function that is somewhere else, with the stack as it was: it is not known to give anything back
text, made = program(a=[PUSH, RBX_ARGUMENT, "4885ff", "0f84" + (0x2000 - 0x100d).to_bytes(4, "little").hex(), RESULT, POP, RET],
                     b=["4889f0", POP, RET])
assert made["a"].changed & BIT["rbx"] and made["a"].out == 0 and made["b"].changed & BIT["rsp"], text.translate(0x1000)
# A does not give RBX back, and what it leaves there has to pass by B, that writes over it on one path only
text, made = program(a=["4889f3", call(0x1003, 0x2000), RET], b=["4885ff", "7403", RBX_ARGUMENT, RET])
assert made["a"].changed & BIT["rbx"] and "ctx->rbx = rbx;" in text.translate(0x1000).split("f_2000_in(")[0], text.translate(0x1000)
# A does not give RBX and RSP back, and who calls it takes them from the context: when it ends with a jump to one that does
# give them back, which leaves the context as it likes, they have to go there after that one
for jump, goes in ((["e9" + call(0x1008, 0x2000)[2:]], "f_2000"), (["ffe6"], "x64_dispatch")):  # known, and by its address (RSI)
    jump = [*jump, "90" * (5 - len("".join(jump)) // 2)]
    text, made = program("c", a=[RBX_ARGUMENT, "4885f6", "7405", *jump, "c20800"], b=[PUSH, "31db", "ff17", POP, RET],
                         c=[PUSH, call(0x3001, 0x1000), RESULT, POP, RET])
    assert made["a"].changed == names("rbx rsp") and made["b"].changed == 0, chosen(made["a"].changed)
    after = text.translate(0x1000).split(f"{goes}")[1].split("return")[0]
    assert "ctx->rbx = rbx;" in after and "ctx->rsp = rsp + 8;" in after, text.translate(0x1000)
# What a call left may be the argument of one that is not known, and that nobody reads here: F(G()), with a float
text, made = program(a=[PUSH, RBX_ARGUMENT, call(0x1004, 0x2000), "ff13", POP, RET], b=["c5fa58c0", RET])  # vaddss xmm0, xmm0, xmm0
assert made["b"].wanted & BIT["v0"], text.translate(0x1000)
# And that one may give back what it got: F(G(X)), where G on one path has nothing to do
text, made = program(a=[PUSH, "c5fa58c0", RBX_ARGUMENT, call(0x1008, 0x2000), "ff13", POP, RET], b=["4885ff", "7404", "c5f96ec7", RET])  # vmovd xmm0, edi
assert "ctx->vec[0].half[0].v = v0;" in text.translate(0x1000).split("f_2000")[0], text.translate(0x1000)
print(f"entre funções: {checked} instruções e {len(one)} sequências ok")
