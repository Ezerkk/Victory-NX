# SPDX-License-Identifier: GPL-2.0-or-later
"""Where the translated code needs a memory barrier.

On x86 the other cores see the loads and the stores of a program in its order, except that a load may come before an
earlier store. ARM promises nothing of that. So, before an access that may be to memory seen by other threads:
  * a load or a store waits for the loads before it;
  * a store waits for the stores before it too.
Data is an exception: what goes through the vector registers, and the blocks that REP copies or fills. Programs do not
use it to tell other threads that something is ready; an ordinary store or the system does that. So data waits only for
the ordinary loads before it, and only an ordinary store waits for it. An ordinary load whose value chooses nothing
(decide.py) cannot be a sign from another thread either: as a load, it counts as data.
What has a barrier since the last access needs no other. A load of up to 8 bytes can do without: there is a kind of
load that all the rest waits for, cheaper than a barrier. It is used unless what comes next is always a store that has
to wait for other stores anyway, since that barrier takes care of the loads at no cost.
Cheaper still: ARM does not start an access before the loads that its address comes from. So a load may leave a 0 made of
what it loaded, in the variable `chain`, and the accesses after it add that to their addresses, until one more ordinary load
or a barrier. The ones after that load wait for it, and so for all the ones before. It takes that nothing on the way ends
the function or goes to another, and that every access up to there has an address to add it to.
Functions agree on this: when one calls, returns or jumps to another, its ordinary loads are done; its stores and its
loads of data may not be. Two kinds of access are of no interest to other threads:
  * the stack below every address of it that the function gives away, and what PUSH, POP and CALL do to the stack;
  * constants: what is in a part of the image that nobody can write.
Inside one instruction there is nothing to do: in ADD [m], r or MOVS the store depends on what was loaded, which ARM
respects. REP MOVS and REP STOS count as one access, and the two loads of CMPS as one.
"""
import re

from iced_x86 import FlowControl, InstructionInfoFactory, MemorySizeExt, Mnemonic, OpAccess, OpKind, Register, RegisterExt

FLOW, M = FlowControl, Mnemonic
NOT_AN_ACCESS = {OpAccess.NONE, OpAccess.NO_MEM_ACCESS}
READS = {OpAccess.READ, OpAccess.COND_READ, OpAccess.READ_WRITE, OpAccess.READ_COND_WRITE}
WRITES = {OpAccess.WRITE, OpAccess.COND_WRITE, OpAccess.READ_WRITE, OpAccess.READ_COND_WRITE}
IMPLICIT = {M.PUSH, M.POP, M.CALL, M.RET, M.LEAVE, M.PUSHFQ, M.POPFQ}
FENCES = {M.MFENCE, M.LFENCE, M.SFENCE}
LOAD, STORE, ALL = "LOADS", "STORES", "ALL"
SIMPLE, STORED, DATA, CHAIN = 1, 2, 4, 8  # what may be waiting: ordinary loads, stores of any kind, loads of data, loads that are in `chain`
BLOCKS = {M.MOVSB, M.MOVSW, M.MOVSD, M.MOVSQ, M.STOSB, M.STOSW, M.STOSD, M.STOSQ}
ITSELF, BARRIER, CHAINED = "itself", "barrier", "chained"  # how a load makes the rest wait
FACTORY = InstructionInfoFactory()
OURS, CONSTANT, SHARED = "ours", "constant", "shared"  # whose is the memory


def indivisible(ins):
    """These are translated to atomic operations, with a barrier after them."""
    memory = ins.op_count and OpKind.MEMORY in (ins.op0_kind, ins.op1_kind)
    return ins.has_lock_prefix or memory and ins.mnemonic in (M.XCHG, M.XADD, M.CMPXCHG, M.CMPXCHG16B)


def is_data(ins):
    """Does it move data, which no other thread takes as a sign of anything?"""
    if indivisible(ins):
        return False
    if ins.is_string_instruction:
        return ins.mnemonic in BLOCKS and (ins.has_rep_prefix or ins.has_repne_prefix)
    kinds = [ins.op_kind(i) for i in range(ins.op_count)]
    return OpKind.MEMORY in kinds and any(kind == OpKind.REGISTER and RegisterExt.is_vector_register(ins.op_register(i))
                                          for i, kind in enumerate(kinds))


def signed(value):
    return (value + (1 << 63)) % (1 << 64) - (1 << 63)


def is_copy(ins, target, source):
    return (ins.mnemonic == M.MOV and ins.op0_kind == ins.op1_kind == OpKind.REGISTER and
            ins.op0_register == target and ins.op1_register == source)


class Stack:
    """How a function uses its stack: is RBP its frame, and which addresses in it can someone else know?
    What is given away is the start of something, so what is below all of those is only of this function."""

    def __init__(self, code, after, start):
        changes = [ins for ins in code if ins.mnemonic not in (M.POP, M.LEAVE) and self._writes(ins, Register.RBP)]
        self.frame = bool(changes) and all(is_copy(ins, Register.RBP, Register.RSP) for ins in changes)
        given = [k for k, ins in enumerate(code) if self._gives_away(ins)]
        self.private = not given
        self.places = self._follow(code, after, start)
        frames = {self.places[k] for k, ins in enumerate(code) if is_copy(ins, Register.RBP, Register.RSP)}
        self.frame_place = frames.pop() if self.frame and len(frames) == 1 else None
        if self.private:
            return
        starts = [self._start(code[k], self.places[k]) for k in given]
        # Where RSP was rounded, the distance to what is above it is not known: only one side can be used
        known = None not in starts and len({side for side, _ in starts}) == 1
        self.lowest = (starts[0][0], min(offset for _, offset in starts)) if known else None

    def _follow(self, code, after, start):
        """Where RSP is before each instruction, from where it was at the start: (how many times it was rounded, the
        offset), or None when that depends on something else."""
        places, work = {start: (0, 0)}, [start]
        while work:
            k = work.pop()
            place = self._moved(code[k], places[k], k)
            for target in after[k]:
                new = place if target not in places or places[target] == place else None
                if target not in places or places[target] != new:
                    places[target] = new
                    work.append(target)
        return [places.get(k) for k in range(len(code))]

    def _moved(self, ins, place, k):
        if place is None or ins.flow_control in (FLOW.CALL, FLOW.INDIRECT_CALL):  # it comes back with what it had
            return place
        side, offset = place
        if ins.mnemonic in (M.PUSH, M.POP, M.PUSHFQ, M.POPFQ):
            return None if ins.op_count and ins.op0_kind == OpKind.REGISTER and ins.op0_register == Register.RSP else \
                (side, offset + ins.stack_pointer_increment)
        if not self._writes(ins, Register.RSP):
            return place
        constant = ins.op_count == 2 and ins.op1_kind in (OpKind.IMMEDIATE8TO64, OpKind.IMMEDIATE32TO64)
        if ins.mnemonic in (M.SUB, M.ADD) and constant:
            amount = signed(ins.immediate(1))
            return side, offset + (amount if ins.mnemonic == M.ADD else -amount)
        if ins.mnemonic == M.AND and constant:
            return k + 1, 0
        if ins.mnemonic == M.LEA and ins.memory_base == Register.RSP and ins.memory_index == Register.NONE:
            return side, offset + signed(ins.memory_displacement)
        return None  # from RBP, at the end of a function: what comes after does not matter much

    def _place(self, register, rsp):
        return rsp if register == Register.RSP else self.frame_place

    def _start(self, ins, rsp):
        """The address that the instruction gives away."""
        if ins.mnemonic == M.LEA and ins.memory_index == Register.NONE:
            place, more = self._place(ins.memory_base, rsp), signed(ins.memory_displacement)
        elif ins.mnemonic == M.MOV:
            place, more = self._place(ins.op1_register, rsp), 0
        else:
            return None
        return place and (place[0], place[1] + more)

    def only_ours(self, used, rsp):
        """Is this memory where no one else can look?"""
        if not self.is_stack(used.base):
            return False
        if self.private:
            return True
        place, size = self._place(used.base, rsp), MemorySizeExt.size(used.memory_size)
        if not self.lowest or not place or used.index != Register.NONE or not size or place[0] != self.lowest[0]:
            return False
        return place[1] + signed(used.displacement) + size <= self.lowest[1]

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


def may_do_nothing(ins):
    """Shifts by CL and repeated comparisons leave the flags alone when the count is 0."""
    if ins.is_string_instruction:
        return ins.has_rep_prefix or ins.has_repne_prefix
    return ins.op_count > 0 and ins.op_kind(ins.op_count - 1) == OpKind.REGISTER and ins.op_register(ins.op_count - 1) == Register.CL and \
        ins.mnemonic in (M.SHL, M.SAL, M.SHR, M.SAR, M.ROL, M.ROR, M.RCL, M.RCR, M.SHLD, M.SHRD)


def where(ins, used, stack, rsp, constant):
    """Whose memory it is: only of this function, constant, or of anyone."""
    if ins.mnemonic == M.LEAVE:  # reads where RBP says, which is the stack
        return OURS
    if used.base == Register.RSP and ins.mnemonic in IMPLICIT and (
            ins.mnemonic not in (M.PUSH, M.POP, M.CALL) or ins.op_count == 0 or ins.op0_kind != OpKind.MEMORY or
            ins.memory_base != Register.RSP or used.displacement != ins.memory_displacement):
        return OURS
    if stack.only_ours(used, rsp):
        return OURS
    if ins.is_ip_rel_memory_operand and used.base == used.index == Register.NONE and constant(ins.ip_rel_memory_address):
        return CONSTANT
    if used.segment == Register.FS and used.base == used.index == Register.NONE and used.displacement == 0 and used.access == OpAccess.READ:
        return CONSTANT  # where the variables of the thread are
    return SHARED


def accesses(ins, stack, rsp, constant):
    """(loads, stores) of memory that other threads may see."""
    loads = stores = False
    for used in FACTORY.info(ins).used_memory():
        if used.access not in NOT_AN_ACCESS and where(ins, used, stack, rsp, constant) == SHARED:
            loads |= used.access in READS
            stores |= used.access in WRITES
    return loads, stores


def small_load(ins):
    """Can the load be of the kind that the rest waits for? Not one of 16 bytes, nor repeated ones."""
    return not indivisible(ins) and not ins.is_string_instruction and 0 < MemorySizeExt.size(ins.memory_size) <= 8


def plan(code, following, constant, start, loose=()):
    """For each instruction: (the barrier that goes before it, or None; how its load makes the rest wait, or None; does its
    address take `chain`?).
    `following`: the addresses each one may go to. `loose`: the positions of the loads that choose nothing (decide.py)."""
    if not code:
        return []
    index = {ins.ip: k for k, ins in enumerate(code)}
    after = [[index[a] for a in targets if a in index] for targets in following]
    stack = Stack(code, after, index[start])
    data = [is_data(ins) for ins in code]
    apart = [data[k] or k in loose for k in range(len(code))]  # its load is of data
    facts = []
    for k, ins in enumerate(code):
        call = ins.flow_control in (FLOW.CALL, FLOW.INDIRECT_CALL)
        leaves = call or ins.flow_control == FLOW.RETURN or any(a not in index for a in following[k])
        rsp = None if stack.private else stack.places[k]
        facts.append((*accesses(ins, stack, rsp, constant), indivisible(ins), ins.mnemonic in FENCES, call, leaves))
    small = [loads and not apart[k] and small_load(ins) for k, (ins, (loads, *_)) in enumerate(zip(code, facts))]
    addressed = [not ins.is_string_instruction and OpKind.MEMORY in [ins.op_kind(i) for i in range(ins.op_count)] for ins in code]
    chained = [False] * len(code)
    last = [loads and leaves and not atomic and not apart[k] for k, (loads, _, atomic, _, _, leaves) in enumerate(facts)]  # no one after it to wait

    def step(k, before, ordered):
        """(what has to be waited for before the instruction, what is waiting after it)"""
        loads, stores, atomic, fence, call, leaves = facts[k]
        need = before & SIMPLE if loads or stores or leaves else 0
        if stores and not atomic and not data[k]:  # the store of an atomic one waits by itself for what is before it
            need |= before & (STORED | DATA)
        done = need & STORED | (SIMPLE | DATA if need & (SIMPLE | DATA) else 0)  # a barrier does not choose the loads
        waiting = before & ~done | (STORED if stores else 0)
        if done & SIMPLE or loads and not apart[k]:  # what waits for this load waits for the ones that it waited for
            waiting &= ~CHAIN
        if loads and not ordered:
            waiting |= DATA if apart[k] else SIMPLE
        if chained[k]:
            waiting |= CHAIN
        return need, 0 if atomic or fence else STORED | DATA if call else waiting

    def barrier(need):
        return ((None, STORE), (LOAD, ALL))[need & (SIMPLE | DATA) != 0][need & STORED != 0]

    def states(ordered):
        state = [None] * len(code)
        state[index[start]] = STORED | DATA
        work = [index[start]]
        while work:
            k = work.pop()
            _, out = step(k, state[k], ordered[k])
            for target in after[k]:
                if state[target] is None or state[target] | out != state[target]:
                    state[target] = out | (state[target] or 0)
                    work.append(target)
        return [SIMPLE | STORED | DATA if s is None else s for s in state]

    # Which loads may wait for a barrier that will be there anyway. The rest of what is waiting does not depend on it.
    state = states(small)
    free = [True] * len(code)  # a load still waiting when this instruction starts costs nothing
    changed = True
    while changed:
        changed = False
        for k in range(len(code) - 1, -1, -1):
            loads, stores, atomic, fence, _, leaves = facts[k]
            if loads or stores:
                now = stores and not atomic and not data[k] and state[k] & (STORED | DATA) != 0
            else:
                now = not leaves and (fence or all(free[target] for target in after[k]))
            if now != free[k]:
                free[k], changed = now, True
    ordered = [last[k] or small[k] and not all(free[target] for target in after[k]) for k in range(len(code))]
    # And which ones may be in `chain`: is it all right that some are, when this instruction starts?
    fine, changed = [True] * len(code), True
    while changed:
        changed = False
        for k in range(len(code) - 1, -1, -1):
            loads, stores, atomic, fence, _, leaves = facts[k]
            if loads or stores:
                now = addressed[k] and (atomic or loads and not apart[k] or not leaves and all(fine[target] for target in after[k]))
            else:
                now = not leaves and (fence or all(fine[target] for target in after[k]))
            if now != fine[k]:
                fine[k], changed = now, True
    chained = [ordered[k] and small[k] and not last[k] and all(fine[target] for target in after[k]) for k in range(len(code))]
    state = states(ordered)

    def takes(k):
        loads, stores, *_ = facts[k]
        need = step(k, state[k], ordered[k])[0]
        return bool((loads or stores) and state[k] & CHAIN and not need & (SIMPLE | DATA))

    return [(barrier(step(k, state[k], ordered[k])[0]),
             (CHAINED if chained[k] else ITSELF if small[k] else BARRIER) if ordered[k] else None, takes(k)) for k in range(len(code))]


MEMORY = re.compile(r"X64_M(8|16|32|64)\(")


def closing(text, end):
    """The end of the parenthesis that was opened just before."""
    depth = 1
    while depth:
        depth += {"(": 1, ")": -1}.get(text[end], 0)
        end += 1
    return end


def order_load(body, how=ITSELF):
    """The lines of an instruction, with its loads changed to the ones that the rest waits for."""
    if how == BARRIER:
        return body + ["X64_ORDER_LOADS();"]
    text, out, at = "\n".join(body), [], 0
    loads = [match for match in MEMORY.finditer(text) if not text[closing(text, match.end()):].startswith(" = ")]
    alone = how == CHAINED and len(loads) == 1 and not re.search(r"\bx[hv]_load\(", text)  # or as any other
    for match in loads:
        out += [text[at:match.start()], f"x64_chain{match[1]}(&chain, " if alone else f"x64_load{match[1]}("]
        at = match.end()
    text = "".join(out) + text[at:]
    text, vectors = re.subn(r"\b(x[hv]_load)\(", r"\1_ordered(", text)
    return (text if loads or vectors else text + "\nX64_ORDER_LOADS();").split("\n")
