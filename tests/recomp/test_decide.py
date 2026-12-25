#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Which loads decide.py leaves alone. The programs cannot check it: nothing goes wrong on the PC."""
import sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
from iced_x86 import Decoder  # noqa: E402
import decide  # noqa: E402
import functions  # noqa: E402

START, CONSTANTS, SLOTS = 0x1000, 0x800, 0x9000
LOAD, NEXT, RET = "8b07", "488b4808", "c3"           # mov eax, [rdi]; mov rcx, [rax+8]
WIPE = "31c031d2"                                     # xor eax, eax; xor edx, edx: nothing goes back
TEST, JE, WIPED = "85c0", "7400", WIPE + RET          # test eax, eax; je to the next one
STORE, WIDE = "8906", "f30f1106"                      # mov [rsi], eax; movss [rsi], xmm0
FRAME = "554889e5"                                    # push rbp; mov rbp, rsp


def instructions(code, start=START):
    return list(Decoder(64, bytes.fromhex("".join(code)), ip=start))


def constant(address):
    return CONSTANTS <= address < START


def alone(*code):
    """The positions of the loads that choose nothing."""
    found = instructions(code)
    return sorted(decide.loose_alone(found, functions.successors(found, {}), constant, START))


def call(place, target):
    return "e8" + (target - place - 5).to_bytes(4, "little", signed=True).hex()


def together(**codes):
    """The same for functions that call each other: a at 0x1000, b at 0x2000... and one of the system at 0x9000."""
    starts = {name: START * (i + 1) for i, name in enumerate(codes)}
    program = SimpleNamespace(functions={starts[name]: instructions(code, starts[name]) for name, code in codes.items()})
    program.following = lambda start: functions.successors(program.functions[start], {})
    program.image = SimpleNamespace(slots=SLOTS, imports=[SimpleNamespace(guest=None)], constant=constant, fixed={})
    loose = decide.loose_loads(program)
    return {name: sorted(loose[start]) for name, start in starts.items()}


checks = {
    "não serve para nada": ([LOAD, WIPED], [0]),
    "devolvido": ([LOAD, RET], []),
    "só endereço": ([LOAD, NEXT, WIPED], [0, 1]),
    "escolhe": ([LOAD, TEST, JE, WIPED], []),
    "escolhe depois de outra leitura": ([LOAD, "8b4e08", TEST, JE, WIPED], [1]),  # mov ecx, [rsi+8]: the sign, then the data
    "escolhe pelo que está no endereço": ([LOAD, NEXT, "85c9", JE, WIPED], [0]),  # test ecx, ecx
    "comparado na memória": (["833f00", JE, WIPED], []),  # cmp [rdi], 0
    "comparado com um registrador": ([LOAD, "3b06", JE, WIPED], []),  # cmp eax, [rsi]
    "conta que ninguém olha": ([LOAD, "01c1", WIPED], [0]),  # add ecx, eax
    "conta que alguém olha": ([LOAD, "01c1", JE, WIPED], []),
    "flags de outra conta": ([LOAD, "01c1", "85f6", JE, WIPED], [0]),  # test esi, esi
    "inc não apaga o carry": ([LOAD, "01c1", "ffc6", "7200", WIPED], []),  # inc esi; jb
    "deslocar por cl pode não apagar": ([LOAD, "01c6", "d3e2", JE, WIPED], []),  # add esi, eax; shl edx, cl
    "deslocar por uma constante": ([LOAD, "01c6", "c1e205", JE, WIPED], [0]),
    "escolher entre dois": ([LOAD, TEST, "0f44ce", WIPED], [0]),  # cmove ecx, esi, and nobody looks
    "escolher e olhar": ([LOAD, TEST, "0f44ce", "85c9", JE, WIPED], []),
    "setcc": ([LOAD, TEST, "0f94c1", "84c9", JE, WIPED], []),  # sete cl; test cl, cl
    "parte de um registrador": ([LOAD, "b001", "a900010000", JE, WIPED], []),  # mov al, 1 keeps the rest; test eax, 0x100
    "registrador inteiro": ([LOAD, "b801000000", TEST, JE, WIPED], [0]),
    "índice de tabela constante": ([LOAD, "488d0df7f7ffff", "8b0c81", "85c9", JE, WIPED], [0]),  # the table is reached by a register: its own load chooses
    "salto por registrador": ([LOAD, "ffe0"], []),
    "salto pela memória": (["ff27"], []),
    "chamada pela memória": (["ff17", WIPED], []),
    "chamada por registrador": ([LOAD, "ffd0", WIPED], []),
    "função virtual": (["488b07", "ff5058", WIPED], [0, 1]),
    "função virtual em dois passos": (["488b07", "488b4058", "ffd0", WIPED], [0, 1]),
    "ponteiro que não é de um objeto": (["488b4708", "ff5058", WIPED], [0]),  # mov rax, [rdi+8]
    "objeto talvez": ([JE, "7403", "488b07", "ff5058", WIPED], [2]),  # on one of the ways RAX is not the table
    "objeto comparado": (["488b07", "483bc1", JE, "ff5058", WIPED], [3]),
    "argumento de quem não se conhece": (["8b3f", "ff17", WIPED], []),
    "guardado durante a chamada": (["8b1f", call(0x1002, 0x5000), "85db", JE, WIPED], []),  # EBX is of the caller
    "perdido na chamada": ([LOAD, "31c0", call(0x1004, 0x5000), WIPED], [0]),
    "repetir": (["8b0f", "f3aa", WIPED], []),  # rep stosb, ECX times
    "lodsb": (["ac", WIPED], []),
    "gravar para os outros": ([LOAD, STORE, TEST, JE, WIPED], [0]),  # that store waits, and the rest waits for it
    "gravar num caminho só": ([LOAD, "85f6", "7402", STORE, TEST, JE, WIPED], []),
    "gravar dados não segura": ([LOAD, WIDE, TEST, JE, WIPED], []),
    "gravar como dados": ([LOAD, "660f6ec0", WIDE, WIPED], []),  # movd xmm0, eax: it may come back
    "por um registrador vetorial": ([LOAD, "660f6ec0", "0f2ec1", JE, WIPED], []),  # ucomiss
    "vetorial que ninguém olha": ([LOAD, "f30f2ac0", "0f57c0", WIPED], [0]),  # cvtsi2ss; xorps
    "dados não são sinal": (["f30f1007", "0f2e07", JE, WIPED], []),
    "mfence": ([LOAD, "0faef0", TEST, JE, WIPED], [0]),
    "lock": ([LOAD, "f0ff06", TEST, JE, WIPED], [0]),  # lock inc [rsi]
    "somar na memória": (["0107", WIPED], [0]),
    "somar na memória e olhar": (["0107", JE, WIPED], []),
    "laço": ([LOAD, TEST, "75fa", WIPED], []),
    "volta do laço": (["85c9", "7404", "8b0f", "ebf8", WIPED], []),  # the test is before the load in memory
    "guardado na pilha": (["4883ec18", LOAD, "89442408", "31c0", "8b442408", TEST, JE, "31c0", "4883c418", WIPED], []),
    "guardado em outro lugar da pilha": (["4883ec18", LOAD, "89442408", "31c0", "8b442410", TEST, JE, "31c0", "4883c418", WIPED], [1]),
    "apagado da pilha": (["4883ec18", LOAD, "4889442408", "31c0", "4889442408", "8b442408", TEST, JE, "4883c418", WIPED], [1]),
    "metade apagada da pilha": (["4883ec18", LOAD, "4889442408", "31c0", "89442408", "8b44240c", TEST, JE, "4883c418", WIPED], []),
    "pilha com índice": (["4883ec18", LOAD, "89448c08", "4883c418", WIPED], []),
    "push e pop": ([LOAD, "50", "59", "85c9", JE, WIPED], []),
    "push de memória": (["ff37", "59", WIPED], [0]),
    "push de memória e olhar": (["ff37", "59", "85c9", JE, WIPED], []),
    "quadro com rbp": ([FRAME, LOAD, "8945f8", "31c0", "8b45f8", TEST, JE, "5d", WIPED], []),
    "ler duas vezes e comparar": ([LOAD, "8b4e08", "3b07", JE, WIPED], []),  # what is between the two has to be too
    "duas leituras iguais sem comparar": ([LOAD, "8b0f", WIPED], [0, 1]),
    "x87": (["d907", "ddd8", WIPED], []),
    "ldmxcsr": (["0fae17", WIPED], []),
    "variáveis da thread": (["64488b042500000000", "8b08", WIPED], [1]),
    "variável de outra thread": (["64488b042508000000", TEST, JE, WIPED], []),
    "mul lê o que é endereço": (["8b07", "f720", JE, WIPED], []),  # mul [rax]: EAX is also what is multiplied
    "constante": (["8b05f0f7ffff", TEST, JE, WIPED], []),  # not a load of anyone else: not in the list
}
for name, (code, want) in checks.items():
    got = alone(*code)
    assert got == want, f"{name}: {got}, esperado {want}"

ARGUMENT = "8b3f"  # mov edi, [rdi]
TO_B, TO_C, TO_SYSTEM = (call(START + 2, target) for target in (0x2000, 0x3000, SLOTS))
both = {
    "a chamada não olha": (dict(a=[ARGUMENT, TO_B, WIPED], b=["01f9", WIPED]), dict(a=[0], b=[])),
    "a chamada olha": (dict(a=[ARGUMENT, TO_B, WIPED], b=["85ff", JE, WIPED]), dict(a=[], b=[])),
    "olha o que a outra devolve": (dict(a=[ARGUMENT, TO_B, TEST, JE, WIPED], b=["89f8", RET]), dict(a=[], b=[])),
    "devolve e ninguém olha": (dict(a=[ARGUMENT, TO_B, WIPED], b=["89f8", RET]), dict(a=[0], b=[])),
    "leitura devolvida": (dict(a=["90", "90", TO_B, WIPED], b=[LOAD, RET]), dict(a=[], b=[])),
    "duas chamadas adiante": (dict(a=[ARGUMENT, TO_B, WIPED], b=[call(0x2000, 0x3000), WIPED], c=["85ff", JE, WIPED]), dict(a=[], b=[], c=[])),
    "salto no fim": (dict(a=[ARGUMENT, "e9" + TO_B[2:]], b=["85ff", JE, WIPED]), dict(a=[], b=[])),
    "salto no fim, sem olhar": (dict(a=[ARGUMENT, "31c0", "e9" + call(0x1004, 0x2000)[2:]], b=["01f9", WIPED]), dict(a=[0], b=[])),
    "chama a si mesma": (dict(a=[ARGUMENT, call(0x1002, 0x1000), WIPED]), dict(a=[0])),
    "função do sistema": (dict(a=[ARGUMENT, TO_SYSTEM, WIPED]), dict(a=[0])),  # it starts with a barrier
    "argumento na pilha": (dict(a=[LOAD, "50", call(0x1003, 0x2000), "59", WIPED], b=["8b442408", TEST, JE, WIPED]), dict(a=[], b=[])),
    "pilha que ninguém olha": (dict(a=[LOAD, "50", call(0x1003, 0x2000), "59", WIPED], b=[WIPED]), dict(a=[0], b=[])),
    "guardado por quem é chamado": (dict(a=["8b1f", TO_B, WIPED], b=["53", "31db", "5b", WIPED]), dict(a=[0], b=[])),
}
for name, (codes, want) in both.items():
    got = together(**codes)
    assert got == want, f"{name}: {got}, esperado {want}"
print(f"leituras que decidem: {len(checks)} sequências e {len(both)} grupos de funções ok")
