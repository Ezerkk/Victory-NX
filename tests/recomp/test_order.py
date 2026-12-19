#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What order.py decides about the stack, which the run of the programs cannot check, and about a few sequences."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
from iced_x86 import Decoder  # noqa: E402
import functions  # noqa: E402
import order  # noqa: E402


def barriers(*code):
    raw = bytes.fromhex("".join(code))
    instructions = list(Decoder(64, raw, ip=0x1000))
    return order.barriers(instructions, functions.successors(instructions), lambda rva: rva < 0x1000, [0x1000])


KEEP, TAKE = "48897c2408", "488b442408"  # mov [rsp+8], rdi; mov rax, [rsp+8]
FRAME, KEEP_FRAME, TAKE_FRAME = "554889e5", "48897df8", "488b45f8"  # push rbp; mov rbp, rsp; the same at [rbp-8]
NONE = None
checks = {
    "pilha privada": (["4883ec18", KEEP, TAKE, "4883c418", "c3"], [NONE] * 5),
    "lea entrega a pilha": ([KEEP, TAKE, "488d742408"], ["ALL", NONE, NONE]),
    "mov entrega a pilha": ([KEEP, KEEP, "4889e0"], ["ALL", "STORES", NONE]),
    "rsp gravado na memória": ([KEEP, KEEP, "488927"], ["ALL", "STORES", "STORES"]),
    "xchg entrega a pilha": ([KEEP, KEEP, "4887c4"], ["ALL", "STORES", NONE]),
    "quadro com rbp": ([FRAME, KEEP_FRAME, TAKE_FRAME, "5d", "c3"], [NONE] * 6),
    "rbp que não é quadro": ([KEEP_FRAME, TAKE_FRAME], ["ALL", NONE]),
    "lea do quadro": ([FRAME, KEEP_FRAME, KEEP_FRAME, "488d75f8"], [NONE, NONE, "ALL", "STORES", NONE]),
    "push de memória": (["ff37", "ff37"], ["LOADS", "LOADS"]),
    "push da pilha entregue": (["4889e0", "ff742408", "ff742408"], [NONE, "LOADS", "LOADS"]),
    "constante": (["488b05f0ffffff", "488b07"], [NONE, "LOADS"]),  # mov rax, [rip to 0xff7]; mov rax, [rdi]
    "gravar e ler": (["488907", "488b07", "488907"], ["ALL", NONE, "ALL"]),
    "mfence": (["488907", "0faef0", "488907"], ["ALL", NONE, NONE]),
    "ler num caminho só": (["0faef0", "7403", "488b07", "488b07"], [NONE, NONE, NONE, "LOADS"]),
    "esperar num caminho só": (["488b07", "7403", "0faef0", "488b07"], ["LOADS", NONE, NONE, "LOADS"]),
    "ler num caminho e gravar no outro": (["0faef0", "7405", "488b07", "eb03", "488907", "488907"], [NONE] * 5 + ["ALL"]),
    "somar na memória": (["480107", "480107"], ["ALL", "ALL"]),
    "lock": (["488b07", "f0480107", "488907"], ["LOADS", "LOADS", NONE]),
}
for name, (code, want) in checks.items():
    got = barriers(*code)
    assert got == want, f"{name}: {got}, esperado {want}"
print(f"barreiras: {len(checks)} sequências ok")
