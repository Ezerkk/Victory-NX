# SPDX-License-Identifier: GPL-2.0-or-later
"""Which loads may tell a program that another thread did something.

A program without data races only looks at what another thread wrote after it has seen a sign: it loads something and
goes one way or the other because of it. So the loads whose value may choose a way (a conditional jump, the target of a
call, how many times something is repeated) have to be in order with the ones after them, and order.py makes them so. A
load whose value never does that is not a sign of anything. It can go together with the ones around it, like data: only
an ordinary store, or one of the functions of the system, waits for it. When its value is used as an address, ARM
already waits for it.

Here each value is followed from the load that brought it: through registers, flags and the part of the stack that is
only of the function, and into the functions called and back. When it is not known what happens to it, the load counts as one
that chooses. Following it can stop at an ordinary store to memory of others: that waits for all the loads before it, and
the rest waits for that. Two more rules:
  * a function that loads a place twice and compares both values is checking that nothing changed between them: there,
    every load stays in order;
  * the table of virtual functions of an object ([object], and then [table + n]) is not a sign: C++ writes the pointer to it
    as data, and the table is constant.
"""
from iced_x86 import FlowControl, MemorySizeExt, Mnemonic, OpAccess, OpKind, Register, RegisterExt, RflagsBits

import order
import ps4

FLOW, M = FlowControl, Mnemonic
ALL_FLAGS = RflagsBits.CF | RflagsBits.PF | RflagsBits.ZF | RflagsBits.SF | RflagsBits.OF
FLAGS = 32                       # places: 0 to 15 the registers, 16 to 31 the vector ones, the flags, and then the stack
ENTRY, OTHER, FIRST = 32, 1 << 32, 33  # bits of who a value comes from: what was in a register at the start, a call, or load k
RAX, RCX, RDX, RSI, RDI = 0, 1, 2, 6, 7
LOST = (RAX, RCX, RDX, RSI, RDI, 8, 9, 10, 11, *range(16, 32), FLAGS)  # after a call
RESULTS = (RAX, RDX), (16, 17)   # of a function
MAY_TAKE = sum(1 << r for r in (RCX, RDX, RSI, RDI, 8, 9, *range(16, 24)))
STACK_ARGUMENTS = 16             # how many 8-byte places above RSP may be of the function called
NOTHING = 0, 0, 0, False         # what is known of a function before looking at it
NATIVE = "native"                # a function of the system: it starts and ends with a barrier
NUMBER = {getattr(Register, name): i for i, name in enumerate(
    "RAX RCX RDX RBX RSP RBP RSI RDI R8 R9 R10 R11 R12 R13 R14 R15".split())}
NUMBER |= {getattr(Register, f"ZMM{i}"): 16 + i for i in range(16)}
del NUMBER[Register.RSP]         # where the stack is: Stack follows it
X87 = {value for name, value in vars(M).items() if isinstance(value, int) and name.startswith("F")}
COMPARES = {M.CMP, M.SUB, M.XOR}


class Op:
    """What an instruction does with values, and nothing else about it."""
    __slots__ = ("reads", "address", "cells_read", "source", "table", "clears", "chooses", "writes", "keeps", "cells_write",
                 "flags", "call", "top", "leaves", "returns", "key")


def number(register):
    return NUMBER.get(RegisterExt.full_register(register))


def cells(stack, used, place):
    """The 8-byte places of the stack that an access touches, and whether it fills them; (None, False): not known."""
    if used.base != Register.RSP:
        place = stack.frame_place
    size = MemorySizeExt.size(used.memory_size)
    if not place or used.index != Register.NONE or not size:
        return None, False
    first = place[1] + order.signed(used.displacement)
    return [(place[0], n) for n in range(first >> 3, (first + size - 1 >> 3) + 1)], first % 8 == 0 and size % 8 == 0


class Function:
    def __init__(self, code, following, constant, start, resolve):
        """`resolve`: address of a function -> the same, NATIVE or None, when it is not known"""
        self.index = {ins.ip: k for k, ins in enumerate(code)}
        self.after = [[self.index[a] for a in targets if a in self.index] for targets in following]
        self.start = self.index[start]
        self.stack = order.Stack(code, self.after, self.start)
        self.sources = 0      # the loads that may be left alone if they choose nothing
        self.tables = 0       # the ones of [object]
        self.takes_stack = False
        self.calls = set()
        self.ops = [self._op(k, ins, following[k], constant, resolve) for k, ins in enumerate(code)]
        into = [0] * len(code)
        for targets in self.after:
            for target in targets:
                into[target] += 1
        self.joins = [n != 1 for n in into]
        self.joins[self.start] = True

    def _op(self, k, ins, following, constant, resolve):
        op, stack, flow = Op(), self.stack, ins.flow_control
        info = order.FACTORY.info(ins)
        place = stack.places[k]
        data, atomic = order.is_data(ins), order.indivisible(ins)
        reads, writes, keeps = [], [], []
        for used in info.used_registers():
            n = number(used.register)
            if n is None:
                continue
            if used.access in order.READS or used.access == OpAccess.COND_READ:
                reads.append(n)
            if used.access in order.WRITES:
                whole = used.access in (OpAccess.WRITE, OpAccess.READ_WRITE) and (n >= 16 or RegisterExt.size(used.register) >= 4)
                (writes if whole else keeps).append(n)
        op.address = []
        if ins.mnemonic != M.LEA and OpKind.MEMORY in [ins.op_kind(i) for i in range(ins.op_count)]:
            for register in (ins.memory_base, ins.memory_index):
                n = number(register) if register != Register.NONE else None
                if n is not None and n in reads:
                    reads.remove(n)  # once: if it is also there for its value, that is another one
                    op.address.append(n)
        op.source = op.table = op.top = op.key = op.call = None
        op.cells_read = op.cells_write = ()
        op.clears = atomic or ins.mnemonic in order.FENCES
        op.chooses = flow == FLOW.CONDITIONAL_BRANCH or ins.is_string_instruction
        call = flow in (FLOW.CALL, FLOW.INDIRECT_CALL)
        for used in info.used_memory():
            if used.access in order.NOT_AN_ACCESS:
                continue
            where = order.where(ins, used, stack, place, constant)
            if where == order.OURS and (call or flow == FLOW.RETURN) and used.base == Register.RSP and used.access == OpAccess.WRITE:
                continue
            if where == order.OURS:
                found, whole = (None, False) if ins.is_string_instruction else cells(stack, used, place)
                if used.access in order.READS:
                    op.cells_read = found
                    if flow != FLOW.RETURN and (found is None or found[-1][0] == 0 and found[-1][1] > 0):
                        self.takes_stack = True
                if used.access in order.WRITES:
                    op.cells_write = found, whole
            elif where == order.SHARED:
                if used.access in order.WRITES:
                    if data:
                        op.chooses = True  # what it stores may come back
                    else:
                        op.clears = True
                if used.access in order.READS and not data and not atomic:
                    op.source = 1 << FIRST + k
            if where != order.SHARED and used.access in order.READS:
                reads += op.address  # which of the constants, or of what is in the stack, depends on it
        if op.source:
            self.sources |= op.source
            simple = ins.memory_index == Register.NONE and not ins.is_ip_rel_memory_operand and ins.memory_segment not in (Register.FS, Register.GS)
            pointer = simple and MemorySizeExt.size(ins.memory_size) == 8 and (ins.mnemonic == M.MOV or call or flow == FLOW.INDIRECT_BRANCH)
            if pointer and ins.mnemonic == M.MOV and ins.memory_displacement == 0:
                self.tables |= op.source
            op.table = pointer
            op.key = (ins.memory_base, ins.memory_index, ins.memory_index_scale, ins.memory_displacement, ins.memory_segment)
            if ins.mnemonic in X87 or call or flow == FLOW.INDIRECT_BRANCH or not (writes or keeps or op.cells_write or ins.rflags_modified):
                op.chooses = True
        op.reads, op.writes, op.keeps = tuple(reads), tuple(writes), tuple(keeps)
        if ins.rflags_read:
            op.reads += (FLAGS,)
        modified = ins.rflags_modified
        if modified:
            whole = modified & ALL_FLAGS == ALL_FLAGS and not order.may_do_nothing(ins)
            if whole:
                op.writes += (FLAGS,)
            else:
                op.keeps += (FLAGS,)
        op.flags = ins.mnemonic in COMPARES
        # Where it goes, when it is not in this function
        target = None
        if flow in (FLOW.CALL, FLOW.CONDITIONAL_BRANCH, FLOW.UNCONDITIONAL_BRANCH):
            target = resolve(ins.near_branch_target)
        elif flow in (FLOW.INDIRECT_CALL, FLOW.INDIRECT_BRANCH):
            target = resolve(constant(ins.ip_rel_memory_address, True)) if ins.is_ip_rel_memory_operand else None
            if target is None:
                op.chooses = True
        op.leaves = not call and any(a not in self.index for a in following)
        op.returns = flow == FLOW.RETURN
        if call or op.leaves:
            unknown = MAY_TAKE if call or flow == FLOW.INDIRECT_BRANCH else -1
            op.call = target if target is not None else unknown
            op.top = place
            if target is not None and target != NATIVE:
                op.call = (target,)
                self.calls.add(target)
        return op

    def follow(self, known):
        """`known`: {function: (registers that choose something in it, the ones that may come back in RAX and RDX, and in
        the vector ones, whether it looks at the stack of who calls it)}. Returns that of this one, and the loads that choose."""
        ops, after, joins, tables = self.ops, self.after, self.joins, self.tables
        states = {self.start: {r: 1 << r for r in range(ENTRY)}}
        work, chose, results, keys, twice = [self.start], 0, [0, 0], {}, False
        while work:
            k = work.pop()
            state = dict(states[k])
            while True:
                op = ops[k]
                value = own = 0
                for place in op.reads:
                    value |= state.get(place, 0)
                if op.cells_read is None:
                    for place, bits in state.items():
                        if type(place) is tuple:
                            value |= bits
                else:
                    for place in op.cells_read:
                        value |= state.get(place, 0)
                if op.source:
                    own = op.source
                    if op.table:
                        base = 0
                        for place in op.address:
                            base |= state.get(place, 0)
                        if base and not base & ~tables:
                            own = 0
                if op.chooses:
                    chose |= value | own
                if op.source:
                    keys[op.source] = op.key
                if op.flags and not twice:
                    loads = (value | own) >> FIRST << FIRST
                    if loads & loads - 1:
                        twice = self._same_place(loads, keys)
                if op.clears:
                    state.clear()
                    value = 0
                value |= own
                if op.call is not None:
                    chooses, *back = self._called(op, state, known)
                    chose |= chooses
                    if op.leaves:
                        results = [a | b for a, b in zip(results, back)]
                    else:
                        for place in LOST:
                            state.pop(place, None)
                        for places, bits in zip(RESULTS, back):
                            for place in places:
                                state[place] = bits | OTHER
                elif op.returns:
                    for i, places in enumerate(RESULTS):
                        for place in places:
                            results[i] |= state.get(place, 0)
                else:
                    for place in op.writes:
                        if value:
                            state[place] = value
                        else:
                            state.pop(place, None)
                    if value:
                        for place in op.keeps:
                            state[place] = state.get(place, 0) | value
                    if op.cells_write:
                        found, whole = op.cells_write
                        if found is None:
                            chose |= value
                        elif value:
                            for place in found:
                                state[place] = value if whole else state.get(place, 0) | value
                        elif whole:
                            for place in found:
                                state.pop(place, None)
                targets = after[k]
                if len(targets) == 1 and not joins[targets[0]]:
                    k = targets[0]
                    continue
                for target in targets:
                    old = states.get(target)
                    if old is None:
                        states[target] = dict(state)
                    else:
                        changed = False
                        for place, bits in state.items():
                            have = old.get(place, 0)
                            if have | bits != have:
                                old[place] = have | bits
                                changed = True
                        if not changed:
                            continue
                    if target not in work:
                        work.append(target)
                break
        entry = (1 << ENTRY) - 1
        chose |= (results[0] | results[1]) & ~entry  # whoever called it may choose by its result
        if twice:
            chose |= self.sources
        return (chose & entry, results[0] & entry, results[1] & entry, self.takes_stack), chose & self.sources

    @staticmethod
    def _same_place(loads, keys):
        seen = set()
        while loads:
            bit = loads & -loads
            loads ^= bit
            if keys[bit] in seen:
                return True
            seen.add(keys[bit])
        return False

    @staticmethod
    def _called(op, state, known):
        """(what chooses something there, what its result may be made of, in each kind of register)"""
        call = op.call
        if call == NATIVE:
            state.clear()
            return 0, 0, 0
        chose = back = wide = 0
        if type(call) is tuple:
            chooses, returns, returns_wide, stack = known.get(call[0], NOTHING)
            for r in range(ENTRY):
                bits = state.get(r, 0)
                chose |= bits * (chooses >> r & 1)
                back |= bits * (returns >> r & 1)
                wide |= bits * (returns_wide >> r & 1)
        else:
            stack = True
            for r in range(ENTRY + 1):
                if call >> r & 1:
                    chose |= state.get(r, 0)
        if stack:
            top = op.top
            for place, bits in state.items():
                if type(place) is tuple and (not top or place[0] != top[0] or 0 <= place[1] - (top[1] >> 3) < STACK_ARGUMENTS):
                    chose |= bits
        return chose, back, wide


def loose_loads(program):
    """{function: the positions of its loads that choose nothing}, for a whole functions.Program"""
    image, functions = program.image, program.functions
    slots = {image.slots + n * ps4.SLOT: i for n, i in enumerate(image.imports)}

    def resolve(address):
        if address in slots:
            guest = slots[address].guest
            return NATIVE if guest is None else guest if guest in functions else None
        return address if address in functions else None

    def constant(address, pointed=False):
        return image.fixed.get(address) if pointed else image.constant(address)

    found = {start: Function(code, program.following(start), constant, start, resolve) for start, code in functions.items() if code}
    callers = {}
    for start, function in found.items():
        for target in function.calls:
            callers.setdefault(target, []).append(start)
    known, chose = {}, {}
    work, waiting = list(found)[::-1], set(found)
    while work:
        start = work.pop()
        waiting.discard(start)
        summary, chose[start] = found[start].follow(known)
        if known.get(start, NOTHING) != summary:
            for caller in callers.get(start, ()):
                if caller not in waiting:
                    waiting.add(caller)
                    work.append(caller)
        known[start] = summary
    return {start: positions(function.sources & ~chose[start]) for start, function in found.items()}


def positions(bits):
    return frozenset(k - FIRST for k in range(FIRST, bits.bit_length()) if bits >> k & 1)


def loose_alone(code, following, constant, start):
    """The same for one function, knowing nothing of the ones that it calls"""
    function = Function(code, following, lambda address, pointed=False: None if pointed else constant(address), start, lambda address: None)
    return positions(function.sources & ~function.follow({})[1])
