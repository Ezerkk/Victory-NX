#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What order.py decides about the stack, which the run of the programs cannot check, and about a few sequences."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
from iced_x86 import Decoder  # noqa: E402
import functions  # noqa: E402
import order  # noqa: E402


def plan(*code):
    """What each instruction gets: the barrier before it, and + when the rest waits for its own load."""
    raw = bytes.fromhex("".join(code))
    instructions = list(Decoder(64, raw, ip=0x1000))
    found = order.plan(instructions, functions.successors(instructions, {}), lambda rva: rva < 0x1000, 0x1000)
    return " ".join((barrier or ("" if how else "-")) + {None: "", order.ITSELF: "+", order.BARRIER: "+barrier"}[how]
                    for barrier, how in found)


KEEP, TAKE = "48897c2408", "488b442408"  # mov [rsp+8], rdi; mov rax, [rsp+8]
FRAME, KEEP_FRAME, TAKE_FRAME = "554889e5", "48897df8", "488b45f8"  # push rbp; mov rbp, rsp; the same at [rbp-8]
LOAD, STORE, WIDE_LOAD, RET = "488b07", "488907", "0f1007", "c3"  # mov rax, [rdi]; mov [rdi], rax; movups xmm0, [rdi]
MFENCE, CALL, ADD = "0faef0", "e800010000", "480107"  # add [rdi], rax
checks = {
    "pilha privada": (["4883ec18", KEEP, TAKE, "4883c418", RET], "- - - - -"),
    "lea entrega a pilha": ([KEEP, TAKE, "488d742408"], "STORES + -"),
    "mov entrega a pilha": ([KEEP, KEEP, "4889e0"], "STORES STORES -"),
    "rsp gravado na memória": ([KEEP, KEEP, "488927"], "STORES STORES STORES"),
    "xchg entrega a pilha": ([KEEP, KEEP, "4887c4"], "STORES STORES -"),
    "quadro com rbp": ([FRAME, KEEP_FRAME, TAKE_FRAME, "5d", RET], "- - - - - -"),
    "rbp que não é quadro": ([KEEP_FRAME, TAKE_FRAME], "STORES +"),
    "lea do quadro": ([FRAME, KEEP_FRAME, KEEP_FRAME, "488d75f8"], "- - STORES STORES -"),
    "push de memória": (["ff37", "ff37", RET], "+ + -"),
    "push da pilha entregue": (["4889e0", "ff742408", "ff742408"], "- + +"),
    "constante": (["488b05f0ffffff", LOAD], "- +"),  # mov rax, [rip to 0xff7]
    "gravar, ler e gravar": ([STORE, LOAD, STORE, RET], "STORES - ALL -"),  # the barrier of the stores does for the load
    "ler e gravar": ([MFENCE, LOAD, STORE, RET], "- + - -"),
    "ler e voltar": ([LOAD, RET], "+ -"),
    "ler e chamar": ([LOAD, CALL, STORE, RET], "+ - STORES -"),
    "chamar por um ponteiro": (["ff17", RET], "+ -"),
    "mfence": ([STORE, MFENCE, STORE], "STORES - -"),
    "somar na memória": ([ADD, ADD, RET], "STORES ALL+ -"),
    "lock": ([LOAD, "f0480107", STORE], "+ - -"),
    "ler num caminho só": ([MFENCE, "7403", LOAD, LOAD], "- - + +"),
    "esperar num caminho só": ([LOAD, "7403", MFENCE, LOAD], "+ - - +"),
    "ler num caminho e gravar no outro": ([MFENCE, "7405", LOAD, "eb03", STORE, STORE], "- - - - - ALL"),
    "ler num laço": ([LOAD, "75fb", RET], "+ - -"),
    "ler muito de uma vez": ([WIDE_LOAD, WIDE_LOAD, RET], "- LOADS LOADS"),
    "ler muito e chamar": ([WIDE_LOAD, CALL, WIDE_LOAD], "- LOADS +barrier"),
    "ler muito e gravar": ([STORE, WIDE_LOAD, STORE], "STORES - ALL"),
    "copiar": (["a4", "a4", RET], "STORES ALL LOADS"),  # movsb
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
