#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What soon.py says before the barriers, and where, in a few sequences."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
from iced_x86 import Decoder  # noqa: E402
import functions  # noqa: E402
import order  # noqa: E402
import soon  # noqa: E402


def said(*code):
    """'2<5w': before instruction 2, that 5 will write there; r when it only reads."""
    raw = bytes.fromhex("".join(code))
    instructions = list(Decoder(64, raw, ip=0x1000))
    following = functions.successors(instructions, {})
    found = soon.soon(instructions, following, order.plan(instructions, following, lambda rva: rva < 0x1000, 0x1000))
    return " ".join(f"{k}<{at}{'w' if write else 'r'}" for k, lines in sorted(found.items()) for at, write in lines)


STORE, STORE_32, STORE_64, STORE_100 = "488907", "48894720", "48894740", "48898700010000"  # mov [rdi+n], rax
LOAD, LOAD_NEXT, LOAD_RBX, RET = "488b07", "488b4f40", "488b03", "c3"  # mov rax, [rdi]; mov rcx, [rdi+64]; mov rax, [rbx]
FENCE, CALL, MOVE, BRANCH = "0faef0", "e800010000", "4889f7", "7401"  # mov rdi, rsi; je over one byte
checks = {
    "duas linhas": ([STORE, STORE_64, RET], "0<0w 0<1w"),
    "a mesma linha": ([STORE, STORE_32, RET], "0<0w"),
    "sem barreira": ([FENCE, STORE, RET], "0<1w"),  # the fence itself is waited for
    "o registrador muda": ([STORE, MOVE, STORE, RET], "0<0w 2<2w"),
    "depois de uma chamada": ([STORE, CALL, STORE, RET], "0<0w 2<2w"),
    "guardado na chamada": ([STORE, CALL, "48894340", RET], "0<0w 0<2w"),  # mov [rbx+64], rax
    "leitura seguida": ([LOAD, LOAD_NEXT, RET], "0<1r"),
    "ponteiro lido": ([LOAD, "488b4840", RET], ""),  # mov rcx, [rax+64]: nothing to do before knowing where
    "ler e gravar no mesmo lugar": ([STORE_100, LOAD, STORE, RET], "0<0w 0<1w"),
    "num caminho só": ([STORE, BRANCH, RET, STORE_64, RET], "0<0w 3<3w"),
    "depois de um desvio": ([STORE, "7405", STORE_64, RET, RET], "0<0w 2<2w"),
    "a mesma linha depois de um desvio": ([STORE, "7404", STORE_32, RET, RET], "0<0w"),
    "pilha": (["4889442408", "4889442448", RET], ""),
    "laço": ([STORE_64, "4883c740", "75f6", RET], "0<0w"),
}
for name, (code, want) in checks.items():
    got = said(*code)
    assert got == want, f"{name}: {got}, esperado {want}"
print(f"avisos: {len(checks)} sequências ok")
