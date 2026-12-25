# SPDX-License-Identifier: GPL-2.0-or-later
"""Puts the translated instructions together in a C function, with the registers they name in local variables.

The C compiler keeps local variables in the CPU's registers; in the X64Ctx, every instruction would go through memory.
So a function copies from the context the registers it uses, and only gives them back where someone else looks at them.
instructions.py and simd.py mark those places:
  @save   before a call: the registers changed since the last copy go to the context;
  @leave  before the function ends: the same, and the flags too (a jump to another function may carry them);
  @load   after a call: the registers still needed come back, since the other function may have changed them;
  @over   after a call that never returns: nobody looks at anything (only for calls.py);
  @zero_upper  VZEROUPPER, which also touches the registers that this function does not use.
calls.py does the same for a whole program, knowing what each function wants from the others. What is here takes a function
alone, for the tests of one instruction.
"""
import re

from instructions import FLAGS, NAMES

LOW, HIGH = ([f"{half}{i}" for i in range(16)] for half in "vh")  # the halves of the vector registers
BIT = {name: 1 << i for i, name in enumerate([*NAMES, *LOW, *HIGH, *FLAGS])}
ALL_FLAGS = sum(BIT[flag] for flag in FLAGS)
NAME = "|".join(sorted(BIT, key=len, reverse=True))
MENTION = re.compile(rf"\b({NAME})\b")
CHANGE = re.compile(rf"\b({NAME})\b(?= ?(?:[-+*/&|^]|<<|>>)?=(?!=)|\+\+|--)|(?:\+\+|--|&)({NAME})\b")


def bits(matches):
    found = 0
    for name in matches:
        found |= BIT[name]
    return found


def chosen(set_of_bits):
    return [name for name, bit in BIT.items() if set_of_bits & bit]


def place(name):
    """Where it is in the context."""
    return f"ctx->vec[{name[1:]}].half[{int(name in HIGH)}].v" if name in LOW + HIGH else f"ctx->{name}"


def save(set_of_bits):
    return "".join(f"{place(name)} = {name}; " for name in chosen(set_of_bits))


def zero_upper(used):
    return " ".join(f"{name if used & BIT[name] else place(name)} = (x64_half){{0}};" for name in HIGH)


def function(name, bodies, following, labels):
    """`bodies`: the lines of each instruction; `following`: the positions it may go to; `labels`: {position: label}."""
    texts = ["\n".join(body) for body in bodies]
    used = bits(MENTION.findall("\n".join(texts)))
    texts = [text.replace("@zero_upper", zero_upper(used)) for text in texts]
    changes = [bits(a or b for a, b in CHANGE.findall(text)) for text in texts]
    calls = ["@load" in text for text in texts]

    # Forward: what may differ from the context when each instruction starts
    changed = [0] * len(texts)
    work = list(range(len(texts)))
    while work:
        k = work.pop()
        after = 0 if calls[k] else changed[k] | changes[k]
        for target in following[k]:
            if changed[target] | after != changed[target]:
                changed[target] |= after
                work.append(target)
    # Backward: what is named later. What a later @save gives back counts: another path may have changed it, and then
    # this one must have it right too.
    named = []
    for k, text in enumerate(texts):
        now = bits(MENTION.findall(text))
        if "@save" in text or "@leave" in text:
            now |= changed[k] | changes[k]
        named.append(now)
    before = [[] for _ in texts]
    for k, targets in enumerate(following):
        for target in targets:
            before[target].append(k)
    later = [0] * len(texts)
    work = list(range(len(texts)))
    while work:
        k = work.pop()
        into = named[k] | (0 if calls[k] else later[k])
        for source in before[k]:
            if later[source] | into != later[source]:
                later[source] |= into
                work.append(source)

    out = [f"void {name}(X64Ctx *ctx) {{"]
    for kind, names in (("uint64_t", NAMES), ("x64_half", LOW + HIGH), ("uint8_t", FLAGS)):
        local = [f"{n} = {place(n)}" for n in names if used & BIT[n]]
        if local:
            out.append(f"    {kind} {', '.join(local)};")
    if any(re.search(r"\bchain\b", text) for text in texts):
        out.append("    uint64_t chain = 0;")
    if any("X64_SPIN_POINT" in text for text in texts):
        out.append("    uint32_t spins = 0;")
    for k, text in enumerate(texts):
        if k in labels:
            out.append(f"{labels[k]}:;")
        if "@" in text:
            held = changed[k] | changes[k]
            text = text.replace("@save ", save(held & ~ALL_FLAGS)).replace("@leave ", save(held))
            text = text.replace("@load", " ".join(f"{n} = {place(n)};" for n in chosen(later[k] & ~ALL_FLAGS)))
        out += ["    " + line for line in text.split("\n") if line]
    return "\n".join(out + ["}"])
