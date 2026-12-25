#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Programs made at random, to see what goes from one function to another (recomp/calls.py): direct calls and by address,
jumps to another function at the end, functions in two pieces, registers saved or not, results that go straight to the next
call. They follow the calling convention of the PS4 and never read a register that it leaves with nothing in it, so what
they do is the same in the CPU and translated: test_between.c compares."""
import random
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "recomp"))
from iced_x86 import Code as C, Encoder, Instruction as I, MemoryOperand, Register as R  # noqa: E402
import functions  # noqa: E402
import recomp  # noqa: E402

GROUPS, EACH, SINKS = 400, 9, 64
ARGUMENTS, KEPT, OTHERS = [R.RDI, R.RSI, R.RDX, R.RCX], [R.RBX, R.RBP, R.R12, R.R13, R.R14, R.R15], [R.RAX, R.R8, R.R9, R.R10, R.R11]
VECTORS = [R.XMM0, R.XMM1, R.XMM2]
LOW = {r: getattr(R, n) for r, n in ((R.RAX, "EAX"), (R.RCX, "ECX"), (R.RDX, "EDX"), (R.RBX, "EBX"), (R.RBP, "EBP"), (R.RSI, "ESI"), (R.RDI, "EDI"),
                                     *((getattr(R, f"R{i}"), f"R{i}D") for i in range(8, 16)))}
BYTE = {r: getattr(R, n) for r, n in ((R.RAX, "AL"), (R.RCX, "CL"), (R.RDX, "DL"), (R.RBX, "BL"), (R.RBP, "BPL"), (R.RSI, "SIL"), (R.RDI, "DIL"),
                                      *((getattr(R, f"R{i}"), f"R{i}L") for i in range(8, 16)))}
pick = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 62)


class Label:
    at = None


class Function:
    def __init__(self):
        self.integers, self.vectors = pick.randrange(5), pick.choice((0, 0, 1, 2))
        self.result = pick.choice(("", "integer", "integer", "pair", "vector", "vector"))
        self.start, self.code, self.pieces = Label(), [], []


def rip(label):
    return lambda: MemoryOperand(R.RIP, displ=label.at if label.at is not None else 0x1000, displ_size=8)


class Writer:
    """Writes one function. `defined`: the registers that have something in them."""

    def __init__(self, f, later, sinks):
        self.f, self.later, self.sinks, self.code, self.depth, self.calls = f, later, sinks, f.code, 0, 0
        self.saved = pick.sample(KEPT, pick.choice((0, 1, 1, 2, 3, 6)))
        self.room = pick.choice((0, 0, 16, 40))
        self.defined, self.busy = {*ARGUMENTS[:f.integers], *VECTORS[:f.vectors]}, set()

    def put(self, make):
        self.code.append(make if callable(make) else lambda: make)

    def mark(self, label):
        self.code.append(label)

    def jump(self, label, code=C.JMP_REL32_64):
        self.put(lambda: I.create_branch(code, label.at if label.at is not None else 0x1000))

    def integer(self):
        have = [r for r in sorted(self.defined) if r not in VECTORS]
        return pick.choice(have) if have else None

    def free(self):
        return [r for r in ARGUMENTS + OTHERS + self.saved if r not in self.busy]

    def begin(self):
        for r in self.saved:
            self.put(I.create_reg(C.PUSH_R64, r))
        if self.room:
            self.put(I.create_reg_i32(C.SUB_RM64_IMM8, R.RSP, self.room))
        for i in range(self.room // 8):
            self.put(I.create_mem_i32(C.MOV_RM64_IMM32, MemoryOperand(R.RSP, displ=8 * i, displ_size=1), pick.randrange(1000)))

    def end(self):
        if self.room:
            self.put(I.create_reg_i32(C.ADD_RM64_IMM8, R.RSP, self.room))
        for r in reversed(self.saved):
            self.put(I.create_reg(C.POP_R64, r))

    def value(self, to):
        """Something in a register."""
        source = self.integer()
        if to in VECTORS:
            if source is None:
                source = self.value(R.RAX)
            self.put(I.create_reg_reg(C.VEX_VMOVD_XMM_RM32, to, LOW[source]))
        elif source is None or pick.random() < .3:
            self.put(I.create_reg_i32(C.MOV_RM64_IMM32, to, pick.randrange(-1000, 1000)))
        else:
            self.put(I.create_reg_reg(C.MOV_RM64_R64, to, source))
        self.defined.add(to)
        return to

    def arguments(self, target):
        for r in ARGUMENTS[:target.integers] + VECTORS[:target.vectors]:
            if r not in self.defined or pick.random() < .4:
                self.value(r)

    def after(self, target):
        self.defined &= set(KEPT)
        self.defined |= {"": set(), "integer": {R.RAX}, "pair": {R.RAX, R.RDX}, "vector": {R.XMM0}}[target.result]

    def simple(self):
        kind, to = pick.randrange(9), pick.choice(self.free())
        source, vectors = self.integer(), [v for v in VECTORS if v in self.defined]
        if kind == 0 and vectors:
            to = pick.choice(VECTORS)
            self.put(I.create_reg_reg_reg(C.VEX_VPADDD_XMM_XMM_XMMM128, to, pick.choice(vectors), pick.choice(vectors)))
            return self.defined.add(to)
        if kind == 1 and vectors:
            self.put(I.create_reg_reg(C.VEX_VMOVD_RM32_XMM, LOW[to], pick.choice(vectors)))
            return self.defined.add(to)
        if source is None or kind == 2:
            return self.value(pick.choice([to, *VECTORS]))
        if kind == 3:  # so that everything is seen in the end
            sink = pick.choice(self.sinks)
            return self.put(lambda: I.create_mem_reg(C.ADD_RM64_R64, rip(sink)(), source))
        if to not in self.defined:
            return self.value(to)
        if kind == 4:
            return self.put(I.create_reg_reg(C.MOV_RM8_R8, BYTE[to], BYTE[source]))
        if kind == 5:
            self.put(I.create_reg_i32(C.CMP_RM64_IMM8, source, pick.randrange(-5, 5)))
            return self.put(I.create_reg_reg(C.CMOVL_R64_RM64, to, source))
        if kind == 6 and self.room:
            place = MemoryOperand(R.RSP, displ=8 * pick.randrange(self.room // 8), displ_size=1)
            return self.put(I.create_mem_reg(C.MOV_RM64_R64, place, source) if pick.random() < .4 else I.create_reg_mem(C.ADD_R64_RM64, to, place))
        self.put(I.create_reg_reg(pick.choice((C.ADD_RM64_R64, C.XOR_RM64_R64, C.SUB_RM64_R64)), to, source))

    def address(self, target, registers):
        register = pick.choice(registers)
        self.put(lambda: I.create_reg_mem(C.LEA_R64_M, register, rip(target.start)()))
        return register

    def call(self):
        target = pick.choice(self.later)
        self.arguments(target)
        if pick.random() < .35:
            self.put(I.create_reg(C.CALL_RM64, self.address(target, [R.RAX, R.R10, R.R11])))
        else:
            self.jump(target.start, C.CALL_REL32_64)
        self.after(target)
        self.calls += 1

    def test(self):
        source = self.integer() or self.value(R.RAX)
        self.put(I.create_reg_i32(C.CMP_RM64_IMM8, source, pick.randrange(-3, 4)))
        return pick.choice((C.JE_REL32_64, C.JNE_REL32_64, C.JL_REL32_64, C.JG_REL32_64))

    def body(self, size):
        for _ in range(size):
            kind = pick.random()
            if kind < .18 and self.later and self.calls < 3:
                self.call()
            elif kind < .3 and self.depth < 2:
                self.depth += 1
                other, done = Label(), Label()
                self.jump(other, self.test())
                before = set(self.defined)
                self.body(pick.randrange(1, 4))
                if pick.random() < .3:
                    self.leave()
                    one = None
                else:
                    self.jump(done)
                    one = self.defined
                self.mark(other)
                self.defined = before
                if pick.random() < .6:
                    self.body(pick.randrange(1, 4))
                self.mark(done)
                self.defined = self.defined if one is None else self.defined & one
                self.depth -= 1
            elif kind < .36 and self.depth < 1 and self.calls < 2 and set(self.saved) - self.busy:
                self.depth += 1
                counter, again = pick.choice(sorted(set(self.saved) - self.busy)), Label()
                self.put(I.create_reg_i32(C.MOV_RM64_IMM32, counter, pick.randrange(1, 4)))
                self.busy.add(counter)
                self.defined &= {*self.saved}  # what the end of the loop still has is not known yet
                self.defined.add(counter)
                self.mark(again)
                self.body(pick.randrange(1, 4))
                self.put(I.create_reg(C.DEC_RM64, counter))
                self.jump(again, C.JNE_REL32_64)
                self.busy.discard(counter)
                self.depth -= 1
            else:
                self.simple()

    def leave(self):
        """The end: RET, a jump to another function, or to a piece of this one that is somewhere else."""
        same = [g for g in self.later if g.result == self.f.result or not self.f.result]
        kind = pick.random()
        if kind < .3 and same and self.calls < 4:
            target = pick.choice(same)
            self.arguments(target)
            register = self.address(target, [R.RAX, R.R10, R.R11]) if pick.random() < .5 else None
            self.end()
            self.put(I.create_reg(C.JMP_RM64, register)) if register else self.jump(target.start)
            return
        if kind < .65 and self.code is self.f.code:
            piece = Label(), []
            self.f.pieces.append(piece)
            self.jump(piece[0])
            before, self.code = self.code, piece[1]
            state = set(self.defined), self.depth, self.calls, set(self.busy)
            self.depth, self.busy = 2, set()
            self.body(pick.randrange(1, 4))
            self.leave()
            self.code = before
            self.defined, self.depth, self.calls, self.busy = state
            return
        for r in self.saved:  # so that what it had is seen
            if pick.random() < .3 and r in self.defined:
                sink = pick.choice(self.sinks)
                self.put(lambda r=r, sink=sink: I.create_mem_reg(C.ADD_RM64_R64, rip(sink)(), r))
        for r in {"": [], "integer": [R.RAX], "pair": [R.RAX, R.RDX], "vector": [R.XMM0]}[self.f.result]:
            if r not in self.defined or pick.random() < .5:
                self.value(r)
        self.end()
        self.put(I.create(C.RETNQ))

    def write(self):
        self.begin()
        self.body(pick.randrange(2, 9))
        self.leave()


def assemble(pieces, base):
    """The bytes of every piece, at multiples of 16; and {start: size}."""
    for final in (False, True):
        at, data, sizes = base, bytearray(), {}
        for start, code in pieces:
            data += b"\xcc" * (-len(data) % 16)
            at = base + len(data)
            start.at, first = at, at
            for item in code:
                if isinstance(item, Label):
                    item.at = at
                    continue
                encoder = Encoder(64)
                encoder.encode(item(), at)
                data += encoder.take_buffer()
                at = base + len(data)
            sizes[first] = at - first
    return bytes(data), sizes


def main():
    folder = Path(sys.argv[1])
    sinks, pieces, entries = [Label() for _ in range(SINKS)], [], []
    for i, sink in enumerate(sinks):
        sink.at = 16 + 8 * i
    for _ in range(GROUPS):
        group = [Function() for _ in range(EACH)]
        for i, f in enumerate(group):
            Writer(f, group[i + 1:], sinks).write()
        entries.append(group[0])
        mixed = [(f.start, f.code) for f in group] + [piece for f in group for piece in f.pieces]
        pick.shuffle(mixed)
        pieces += mixed
    base = 0x1000
    code, sizes = assemble(pieces, base)
    data = bytes(base) + code
    image = functions.Image(data, [(base, len(data))], sizes)
    image.symbols = {f"entry{i}": f.start.at for i, f in enumerate(entries)}
    recomp.write(folder / "between", image, 400, "between", False)
    recomp.write(folder / "between_watched", image, 400, "between", True)
    results = {"": 0, "integer": 1, "pair": 3, "vector": 4}
    (folder / "between.inc").write_text("".join(f"{{{f.start.at:#x}, {results[f.result]}}},\n" for f in entries), "utf-8")
    print(f"funções inventadas: {len(sizes)}, {len(code)} bytes")


main()
