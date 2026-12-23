#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What order.py decides about the stack, which the run of the programs cannot check, and about a few sequences."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
from iced_x86 import Decoder  # noqa: E402
import functions  # noqa: E402
import order  # noqa: E402


MARKS = {None: "", order.ITSELF: "+", order.CHAINED: "*", order.BARRIER: "+barrier"}


def plan(*code):
    """What each instruction gets: the barrier before it, + when the rest waits for its own load, * when only what takes
    `chain` does, and ~ when it takes it."""
    raw = bytes.fromhex("".join(code))
    instructions = list(Decoder(64, raw, ip=0x1000))
    found = order.plan(instructions, functions.successors(instructions, {}), lambda rva: rva < 0x1000, 0x1000)
    return " ".join((barrier or ("" if how or takes else "-")) + MARKS[how] + ("~" if takes else "") for barrier, how, takes in found)


KEEP, TAKE = "48897c2408", "488b442408"  # mov [rsp+8], rdi; mov rax, [rsp+8]
FRAME, KEEP_FRAME, TAKE_FRAME = "554889e5", "48897df8", "488b45f8"  # push rbp; mov rbp, rsp; the same at [rbp-8]
LOAD, STORE, WIDE_LOAD, RET = "488b07", "488907", "0f1007", "c3"  # mov rax, [rdi]; mov [rdi], rax; movups xmm0, [rdi]
WIDE_STORE, SINGLE, KEEP_WIDE = "0f1107", "f30f1007", "0f29442420"  # movups [rdi], xmm0; movss xmm0, [rdi]; movaps [rsp+32], xmm0
MFENCE, CALL, ADD = "0faef0", "e800010000", "480107"  # add [rdi], rax
checks = {
    "pilha privada": (["4883ec18", KEEP, TAKE, "4883c418", RET], "- - - - -"),
    "lea entrega a pilha": ([KEEP, TAKE, "488d742408"], "ALL + -"),
    "mov entrega a pilha": ([KEEP, KEEP, "4889e0"], "ALL STORES -"),
    "rsp gravado na memória": ([KEEP, KEEP, "488927"], "ALL STORES STORES"),
    "xchg entrega a pilha": ([KEEP, KEEP, "4887c4"], "ALL STORES -"),
    "quadro com rbp": ([FRAME, KEEP_FRAME, TAKE_FRAME, "5d", RET], "- - - - - -"),
    "rbp que não é quadro": ([KEEP_FRAME, TAKE_FRAME], "ALL +"),
    "lea do quadro": ([FRAME, KEEP_FRAME, KEEP_FRAME, "488d75f8"], "- - ALL STORES -"),
    "push de memória": (["ff37", "ff37", RET], "* +~ -"),
    "push da pilha entregue": (["4889e0", "ff742408", "ff742408"], "- * +~"),
    "constante": (["488b05f0ffffff", LOAD], "- +"),  # mov rax, [rip to 0xff7]
    "gravar, ler e gravar": ([STORE, LOAD, STORE, RET], "ALL - ALL -"),  # the barrier of the stores does for the load
    "ler e gravar": ([MFENCE, LOAD, STORE, RET], "- + - -"),
    "ler e voltar": ([LOAD, RET], "+ -"),
    "ler e chamar": ([LOAD, CALL, STORE, RET], "+ - ALL -"),
    "chamar por um ponteiro": (["ff17", RET], "+ -"),
    "mfence": ([STORE, MFENCE, STORE], "ALL - -"),
    "somar na memória": ([ADD, ADD, RET], "ALL ALL+ -"),
    "lock": ([LOAD, "f0480107", STORE], "* ~ -"),
    "ler num caminho só": ([MFENCE, "7403", LOAD, LOAD], "- - * +~"),
    "esperar num caminho só": ([LOAD, "7403", MFENCE, LOAD], "* - - +~"),
    "ler num caminho e gravar no outro": ([MFENCE, "7405", LOAD, "eb03", STORE, STORE], "- - - - - ALL"),
    "ler num laço": ([LOAD, "75fb", RET], "+ - -"),
    "copiar um byte": (["a4", "a4", RET], "ALL ALL LOADS"),  # movsb
    # Data waits only for ordinary loads, and only ordinary stores wait for it
    "ler dados": ([WIDE_LOAD, SINGLE, RET], "- - -"),
    "copiar dados": ([WIDE_LOAD, WIDE_STORE, SINGLE, WIDE_STORE, RET], "- - - - -"),
    "copiar um bloco": (["f3a4", "f348ab", RET], "- - -"),  # rep movsb; rep stosq
    "gravar dados e avisar": ([MFENCE, WIDE_STORE, STORE, STORE, RET], "- - STORES STORES -"),
    "ler dados e avisar": ([MFENCE, WIDE_LOAD, STORE, STORE, RET], "- - LOADS STORES -"),
    "ler e gravar dados e avisar": ([MFENCE, STORE, SINGLE, STORE], "- - - ALL"),
    "ver o aviso e ler dados": ([MFENCE, LOAD, WIDE_LOAD, RET], "- + - -"),
    "ver o aviso e gravar dados": ([MFENCE, STORE, LOAD, WIDE_STORE], "- - + -"),
    "dados, aviso depois da chamada": ([MFENCE, CALL, STORE, RET], "- - ALL -"),
    "converter um inteiro": (["f30f2c07", LOAD], "* +~"),  # cvttss2si eax, [rdi]: the result is an ordinary one
    "xchg com dados antes": ([MFENCE, WIDE_LOAD, "488707", STORE], "- - - -"),
    # The rest waits by its addresses, up to one more ordinary load or a barrier
    "corrente": ([LOAD, LOAD, LOAD, RET], "* *~ +~ -"),
    "corrente por dados": ([LOAD, WIDE_LOAD, WIDE_STORE, LOAD, RET], "* ~ ~ +~ -"),
    "corrente até a barreira": ([LOAD, LOAD, STORE, WIDE_LOAD, RET], "* ~ ALL - -"),
    "corrente e volta": ([LOAD, "7401", RET, LOAD, RET], "+ - - + -"),  # one of the two ways ends the function first
    "corrente e bloco": ([LOAD, "f3a4", LOAD, RET], "+ - + -"),  # REP MOVS has no address to add it to
    "corrente e chamada": ([LOAD, LOAD, CALL, LOAD, RET], "* +~ - + -"),
    # Of the stack, only what is below every address given away is private
    "abaixo do que entregou": (["4883ec48", KEEP, "488d7c2410", KEEP, TAKE, "4883c448", RET], "- - - - - - -"),
    "acima do que entregou": (["4883ec48", "488d3c24", KEEP, KEEP], "- - ALL STORES"),
    "encosta no que entregou": (["488d7c240f", KEEP], "- ALL"),
    "o menor dos entregues": (["488d7c2410", "488d742408", KEEP], "- - ALL"),
    "quadro e pilha": ([FRAME, "4883ec40", "488d7df0", KEEP, "c9", RET], "- - - - - - -"),  # lea rdi, [rbp-16]; [rbp-56]
    "quadro acima do entregue": ([FRAME, "4883ec40", "488d7dc8", KEEP, KEEP_FRAME], "- - - - ALL STORES"),
    "empilhar muda o lugar": (["488d7c2410", "50", "50", KEEP], "- - - -"),
    "desempilhar muda o lugar": (["488d7c2410", "58", KEEP], "- - ALL"),
    "índice no entregue": (["488d7ccc40", KEEP], "- ALL"),  # lea rdi, [rsp+rcx*8+64]
    "índice no acesso": (["488d7c2440", "48897ccc08"], "- ALL"),
    "pilha arredondada": ([FRAME, "4883e4e0", "488d7c2410", KEEP, KEEP_FRAME], "- - - - - ALL"),
    "dois lados do arredondamento": ([FRAME, "4883e4e0", "488d7c2410", "488d75f0", KEEP], "- - - - - ALL"),
    "tamanho que não se sabe": (["4829c4", "488d7c2410", KEEP], "- - ALL"),  # sub rsp, rax
    "dois caminhos, dois lugares": (["488d7c2410", "7401", "50", KEEP], "- - - ALL"),
    "dados na pilha entregue": (["488d3c24", KEEP_WIDE, KEEP], "- - ALL"),
}
for name, (code, want) in checks.items():
    got = plan(*code)
    assert got == want, f"{name}: {got}, esperado {want}"
changed = {"X64_M32(p) = X64_M32(p + (1)) + X64_M8(f(p));": "X64_M32(p) = x64_load32(p + (1)) + x64_load8(f(p));",
           "r = xh_load(rax + (2), 8);": "r = xh_load_ordered(rax + (2), 8);", "r = 1;": "r = 1;\nX64_ORDER_LOADS();"}
for line, want in changed.items():
    assert "\n".join(order.order_load([line])) == want, line
assert order.order_load(["x"], order.BARRIER) == ["x", "X64_ORDER_LOADS();"]
print(f"barreiras: {len(checks)} sequências ok")
