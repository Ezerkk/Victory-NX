# SPDX-License-Identifier: GPL-2.0-or-later
"""Which memory a function will soon need, said before the barriers.

The CPU of the PS4 keeps its loads and stores in order and still goes for the memory of many at the same time. An ARM one
does not: at each barrier, and at each load that the rest waits for (order.py), it stops until what is before it arrived. If
none of it is in the cache, it is one wait after another. ARM also has an instruction that only says that an address will be
read, or written, soon: it changes nothing, whatever the address is, and no barrier waits for it. So the ones of
the accesses that would wait are said as soon as their registers have what they will have.

The way followed is the one that always happens after an instruction, calls included, and up to ACROSS conditional jumps that
are not taken: compilers put there what they think is more likely. What is near something already said, or used before
anything waits, is not said again.
"""
from iced_x86 import FlowControl, Mnemonic, OpKind, Register, RegisterExt

import order

FLOW, M = FlowControl, Mnemonic
KEPT = {Register.RBX, Register.RBP, Register.R12, Register.R13, Register.R14, Register.R15, Register.RSP}  # after a call
NEAR, MOST, ACROSS, FAR = 32, 8, 1, 200  # bytes; said at one place; conditional jumps; instructions
ELSEWHERE = {M.BT, M.BTS, M.BTR, M.BTC, M.LEA, M.NOP}  # what they name is not all of the address, or is no access


def named(ins, frame):
    """The memory that an instruction names, if it may be far: (registers, their values' key, the offset, is it written?)"""
    if ins.is_string_instruction or ins.mnemonic in ELSEWHERE or ins.is_ip_rel_memory_operand or \
            OpKind.MEMORY not in [ins.op_kind(i) for i in range(ins.op_count)] or ins.segment_prefix != Register.NONE:
        return None
    registers = [r for r in (ins.memory_base, ins.memory_index) if r != Register.NONE]
    if ins.memory_base in (Register.NONE, Register.RSP) or frame and ins.memory_base == Register.RBP or \
            any(RegisterExt.full_register(r) != r or not RegisterExt.is_gpr64(r) for r in registers):
        return None
    written = any(used.access in order.WRITES and used.base == ins.memory_base for used in order.FACTORY.info(ins).used_memory())
    return registers, (ins.memory_base, ins.memory_index, ins.memory_index_scale), order.signed(ins.memory_displacement), written


def soon(code, following, plan):
    """{position: [(the instruction whose address it is, is it to write, does it always get there?)]}, to be said before it."""
    index = {ins.ip: k for k, ins in enumerate(code)}
    joins = [0] * len(code)
    for targets in following:
        for a in targets:
            if a in index:
                joins[index[a]] += 1
    frame = any(order.is_copy(ins, Register.RBP, Register.RSP) for ins in code)
    follows = []  # the one that comes next in memory, if only this one goes there
    for k, ins in enumerate(code):
        target = index.get(ins.ip + ins.len) if following[k] and following[k][0] == ins.ip + ins.len else None
        follows.append(target if target is not None and joins[target] == 1 else None)
    inner = {k for k in follows if k is not None}
    found = {}
    for first in range(len(code)):
        if first in inner:
            continue
        # One way, from where many may come to where it parts
        since, groups, waits, jumps, place, k = {}, {}, [], [], 0, first
        way = []
        while k is not None and place < FAR:
            ins, (barrier, how, takes) = code[k], plan[k]
            way.append(k)
            if barrier:
                waits.append(place)  # before this one: it does not see what is said here or later
            info = named(ins, frame)
            if info:
                registers, key, offset, written = info
                start = max([since.get(r, 0) for r in registers])
                late = any(start <= w <= place for w in waits)
                group = groups.setdefault((key, start), [])
                for one in group:
                    if abs(one[0] - offset) <= NEAR:
                        one[3] |= written and (sum(j < place for j in jumps) == sum(j < one[1] for j in jumps))
                        break
                else:
                    group.append([offset, place, late, written])
            call = ins.flow_control in (FLOW.CALL, FLOW.INDIRECT_CALL)
            if how or call or order.indivisible(ins) or ins.mnemonic in order.FENCES:
                waits.append(place + .5)  # what comes after it
            if call:
                for r in range(Register.RAX, Register.R15 + 1):
                    if r not in KEPT:
                        since[r] = place + 1
            for used in order.FACTORY.info(ins).used_registers():
                if used.access in order.WRITES:
                    since[RegisterExt.full_register(used.register)] = place + 1
            if ins.flow_control == FLOW.CONDITIONAL_BRANCH:
                jumps.append(place)
            k, place = follows[k], place + 1
        for (_, start), group in groups.items():
            for offset, at, late, written in group:
                crossed = sum(start <= j < at for j in jumps)
                if late and crossed <= ACROSS:
                    said = found.setdefault(way[start], [])
                    if len(said) < MOST:
                        said.append((way[at], written and not crossed, not crossed))
    return found
