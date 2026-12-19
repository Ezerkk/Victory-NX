#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What registers.py copies to and from the context, in small functions made here."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "recomp"))
import registers  # noqa: E402

CALL, WRITE, END = "@save f_1(ctx); @load", "r8 = 1;", "@leave return;"


def lines(*instructions):
    """`instructions`: (text, positions it goes to)."""
    text = registers.function("f", [[body] for body, _ in instructions], [after for _, after in instructions], {})
    return [line.strip() for line in text.split("\n")[1:-1]]


# One path writes R8 and the other calls; then both meet. In both orders, since the analysis goes over them in one.
for first, second in ((CALL, WRITE), (WRITE, CALL)):
    got = lines(("if (zf)", [1, 3]), (first, [2]), ("goto", [4]), (second, [4]), (CALL, [5]), (END, []))
    assert got.count("ctx->r8 = r8; f_1(ctx);") == 1, got  # what was written goes to the second call
    assert got.count("f_1(ctx); r8 = ctx->r8;") == 1, got  # so the other path must have it right
got = lines(("if (zf)", [1, 3]), (WRITE, [2]), ("goto", [4]), ("r9 = 1;", [4]), (END, []))
assert "ctx->r8 = r8; ctx->r9 = r9; return;" in got, got  # each path writes its own
assert "ctx->r8 = r8; return;" in lines((WRITE, [1]), ("if (zf)", [0, 2]), (END, []))  # around a loop
assert "ctx->r8 = r8; ctx->cf = cf; return;" in lines(("cf = 1; r8 += 2;", [1]), (END, []))
assert lines(("rax = rcx;", [1]), (END, []))[-1] == "ctx->rax = rax; return;"  # RCX was only read
for text, want in {"x64_cas128(p, &rax, &rdx, rbx, rcx);": "rax rdx", "--rcx; rsi += step;": "rcx rsi", "cf = r8 == r9;": "cf",
                   "v1 = r.v; h1 = (x64_half){0};": "v1 h1", "X64_M8(rax) = rbx <= rcx;": ""}.items():
    got = registers.bits(a or b for a, b in registers.CHANGE.findall(text))
    assert got == registers.bits(want.split()), text
print("registradores: ok")
