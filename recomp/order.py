# SPDX-License-Identifier: GPL-2.0-or-later
"""Where the translated code needs a memory barrier.

On x86 the other cores see the loads and the stores of a program in its order, except that a load may come before an
earlier store. ARM promises nothing of that. So, before an access that may be to memory seen by other threads:
  * a load or a store waits for the loads before it;
  * a store waits for the stores before it too.
What has a barrier since the last access needs no other. Two kinds of access are of no interest to other threads:
  * the stack of a function that gives no one an address in it, and what PUSH, POP and CALL do to the stack;
  * constants: what is in a part of the image that nobody can write.
Inside one instruction there is nothing to do: in ADD [m], r or MOVS the store depends on what was loaded, which ARM
respects. REP MOVS and REP STOS count as one access, and the two loads of CMPS as one.
"""
from iced_x86 import FlowControl, InstructionInfoFactory, Mnemonic, OpAccess, OpKind, Register

FLOW, M = FlowControl, Mnemonic
NOT_AN_ACCESS = {OpAccess.NONE, OpAccess.NO_MEM_ACCESS}
READS = {OpAccess.READ, OpAccess.COND_READ, OpAccess.READ_WRITE, OpAccess.READ_COND_WRITE}
WRITES = {OpAccess.WRITE, OpAccess.COND_WRITE, OpAccess.READ_WRITE, OpAccess.READ_COND_WRITE}
IMPLICIT = {M.PUSH, M.POP, M.CALL, M.RET, M.LEAVE, M.PUSHFQ, M.POPFQ}
FENCES = {M.MFENCE, M.LFENCE, M.SFENCE}
LOAD, STORE, ALL = "LOADS", "STORES", "ALL"
FACTORY = InstructionInfoFactory()


def indivisible(ins):
    """These are translated to atomic operations, with a barrier after them."""
    memory = ins.op_count and OpKind.MEMORY in (ins.op0_kind, ins.op1_kind)
    return ins.has_lock_prefix or memory and ins.mnemonic in (M.XCHG, M.XADD, M.CMPXCHG, M.CMPXCHG16B)


def is_copy(ins, target, source):
    return (ins.mnemonic == M.MOV and ins.op0_kind == ins.op1_kind == OpKind.REGISTER and
            ins.op0_register == target and ins.op1_register == source)


class Stack:
    """How a function uses its stack: is RBP its frame, and can someone else know an address in it?"""

    def __init__(self, code):
        changes = [ins for ins in code if ins.mnemonic not in (M.POP, M.LEAVE) and self._writes(ins, Register.RBP)]
        self.frame = bool(changes) and all(is_copy(ins, Register.RBP, Register.RSP) for ins in changes)
        self.private = not any(self._gives_away(ins) for ins in code)

    @staticmethod
    def _writes(ins, register):
        return any(used.register == register and used.access in WRITES for used in FACTORY.info(ins).used_registers())

    def is_stack(self, register):
        return register == Register.RSP or self.frame and register == Register.RBP

    def _gives_away(self, ins):
        """Does an address of the stack go to another register, or to memory?"""
        if ins.mnemonic == M.PUSH and ins.op0_kind == OpKind.REGISTER and ins.op0_register == Register.RBP:
            return False  # saved for the caller
        if ins.mnemonic == M.LEA:
            return (self.is_stack(ins.memory_base) or self.is_stack(ins.memory_index)) and not self.is_stack(ins.op0_register)
        sources = [ins.op_register(i) for i in range(ins.op_count) if ins.op_kind(i) == OpKind.REGISTER]
        if ins.mnemonic in (M.PUSH, M.XCHG, M.XADD):
            return any(map(self.is_stack, sources))
        # ADD RSP, n and the like stay in the stack; with a stack register in any other place, the address is out
        return any(map(self.is_stack, sources[1:])) and not self.is_stack(sources[0]) or \
            ins.op_count > 1 and ins.op0_kind == OpKind.MEMORY and any(map(self.is_stack, sources))


def accesses(ins, stack, constant):
    """(loads, stores) of memory that other threads may see."""
    loads = stores = False
    for used in FACTORY.info(ins).used_memory():
        if used.access in NOT_AN_ACCESS:
            continue
        if used.base == Register.RSP and ins.mnemonic in IMPLICIT and (
                ins.mnemonic not in (M.PUSH, M.POP, M.CALL) or ins.op_count == 0 or ins.op0_kind != OpKind.MEMORY or
                ins.memory_base != Register.RSP or used.displacement != ins.memory_displacement):
            continue
        if stack.private and stack.is_stack(used.base):
            continue
        if ins.is_ip_rel_memory_operand and used.base == used.index == Register.NONE and constant(ins.ip_rel_memory_address):
            continue
        loads |= used.access in READS
        stores |= used.access in WRITES
    if ins.mnemonic == M.LEAVE:  # reads where RBP says, which is the stack
        loads = False
    return loads, stores


def barriers(code, following, constant, entries):
    """For each instruction, the barrier that goes before it, or None. `following`: the addresses each one may go to.
    `entries`: where the code is entered from places unknown here, when anything may have just been done."""
    stack = Stack(code)
    index = {ins.ip: k for k, ins in enumerate(code)}
    facts = [(*accesses(ins, stack, constant), indivisible(ins), ins.mnemonic in FENCES,
              ins.flow_control in (FLOW.CALL, FLOW.INDIRECT_CALL)) for ins in code]

    def step(k, before):
        """(barrier, what is waiting after the instruction): the waiting loads are bit 0 and the stores bit 1."""
        loads, stores, atomic, fence, call = facts[k]
        need = 0
        if loads or stores:
            need = before & 1
            if stores and not atomic:  # the store of an atomic one waits by itself for what is before it
                need |= before & 2
        after = before & ~need | loads | stores << 1
        return need, 0 if atomic or fence else 3 if call else after

    state = [None] * len(code)
    work = [index[a] for a in entries if a in index]
    for k in work:
        state[k] = 3
    while work:
        k = work.pop()
        _, after = step(k, state[k])
        for address in following[k]:
            target = index.get(address)
            if target is not None and (state[target] is None or state[target] | after != state[target]):
                state[target] = after | (state[target] or 0)
                work.append(target)
    return [(None, LOAD, STORE, ALL)[step(k, 3 if state[k] is None else state[k])[0]] for k in range(len(code))]
