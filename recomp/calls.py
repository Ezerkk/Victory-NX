# SPDX-License-Identifier: GPL-2.0-or-later
"""What goes from one translated function to another.

Every register would have to be in the X64Ctx at every call and return: memory written and read again, most of it for
nobody. Here the whole program is looked at, to know of each function which registers it needs when it starts, which ones it
changes, and what the ones that call it still want from it. Then:
  * RSP, the arguments and other registers that it needs come as arguments of the C function, and one result as its result;
  * a function that puts back RBX, RBP, R12 to R15 and RSP as they were does not even look at the ones in the context: who
    calls it still has them in its own variables. That is proved for each function, by following its stack; where it cannot
    be, they go through the context as any other. What PUSH and POP do only for that is left out;
  * everything else goes through the context, and only if somebody wants it.
An argument register that goes to a function nobody knows (by its address, or of the system) is another matter: it may be an
argument, or something left there. Whoever wrote it puts it in the context, and it is never read just for that.
Functions called by an address (x64_dispatch) or by the system take everything from the context: if others call them
directly too, they have a second one in C for that. Of those calls, only this is assumed: that both sides follow the calling
convention of the PS4 (System V), which is all that a compiler knows about them too.

With `watch`, the C also keeps in the context (`truth`, x64ctx.h) what every register would have in the CPU: each
instruction compares what it is about to read with that, says where the first difference is and goes on with the right
value. It is only to find what is wrong here in a program that is too large to look at.

It takes that code never writes over registers saved in the stack by going past the end of an array: a program
that did would not work on the PS4 either.
"""
import re

from iced_x86 import FlowControl, MemorySizeExt, Mnemonic, OpAccess, OpKind, Register

import order
from instructions import FLAGS, NAMES
from registers import ALL_FLAGS, BIT, CHANGE, HIGH, LOW, MENTION, bits, chosen, place

FLOW, M = FlowControl, Mnemonic
MNEMONICS = {value: name for name, value in vars(Mnemonic).items() if isinstance(value, int)}


def mask(names):
    return sum(BIT[name] for name in names.split())


RSP = BIT["rsp"]
KEPT = mask("rbx rsp rbp r12 r13 r14 r15")                      # what a function gives back as it was
LOST = sum(BIT.values()) & ~KEPT & ~ALL_FLAGS                    # what a call may change
RESULTS = mask("rax rdx v0 v1")
PERHAPS = 64                                                     # shift, in what a place reads: it may be an argument
ARGUMENTS = mask("rdi rsi rdx rcx r8 r9 rax v0 v1 v2 v3 v4 v5 v6 v7")  # RAX: how many are in vector registers
WIDE_ARGUMENTS, WIDE_RESULT = mask("h0 h1 h2 h3 h4 h5 h6 h7"), BIT["h0"]   # the other half of __m256
VECTORS = sum(BIT[name] for name in LOW + HIGH)
PASSED_ON = mask("rdx v0 v1 h0")                                 # the results that are in registers of arguments
IN_ORDER = "rsp rdi rsi rdx rcx r8 r9 rax r10 r11 rbx rbp r12 r13 r14 r15".split()  # which ones are arguments in C
MOST, MOST_VECTORS = 7, 8                                       # that ARM passes in registers, besides the context
CALL, TAIL, RETURN, TRAP, MODE, OVER = range(6)                 # what ends with a call, or leaves the function
SITE = re.compile(r"@(save|leave|over) ?(?:(\w*?)f_([0-9a-f]+)\(ctx\); ?|(x64_dispatch)\([^;]*\); ?|(x64_trap)\([^;]*\);|(x64_set_mxcsr)\([^;]*\); ?)?"
                  r"(?:@load|return;)?")
BLOCK = re.compile(r"[{}]|\bgoto\b")
BEFORE = re.compile(r"(?:^|[;{}])\s*$")
NUMBERS = {getattr(Register, name.upper()): i for i, name in enumerate(NAMES)}
STACK_POINTER, FRAME = NAMES.index("rsp"), NAMES.index("rbp")
PURE = mask("rsp rbp")
ONLY_READS = {OpAccess.READ, OpAccess.COND_READ, OpAccess.NO_MEM_ACCESS}
known = {}  # effects() of each text


def always(text):
    """The parts of the text that are never skipped: the ones out of the blocks that follow something else, as an IF."""
    parts, opened, start = [], [], 0
    for found in BLOCK.finditer(text):
        if found.group() == "{":
            plain = not opened and BEFORE.search(text, 0, found.start()) is not None
            if not plain:
                if not opened:
                    parts.append((start, found.start()))
                opened.append(found.start())
        elif found.group() == "}":
            if opened:
                opened.pop()
                if not opened:
                    start = found.end()
        else:  # what comes after may not run
            if not opened:
                parts.append((start, found.start()))
            return parts
    if not opened:
        parts.append((start, len(text)))
    return parts


def effects(text):
    """(registers it reads, the ones it surely writes without that, all the ones it writes, (kind, where it goes) or None)"""
    if text in known:
        return known[text]
    site, plain, found = None, text, SITE.search(text)
    if found:
        how, _, address, dispatch, trap, mode = found.groups()
        target = int(address, 16) if address else None
        kind = OVER if how == "over" else TRAP if trap else MODE if mode else \
            CALL if how == "save" else TAIL if address or dispatch else RETURN
        site, plain = (kind, target), text[:found.start()] + text[found.end():]
        if kind == MODE:  # its argument
            plain += found.group()[found.group().index("("):].replace("@load", "")
    parts = always(plain)
    reads = writes = seen = 0
    for mention in MENTION.finditer(plain):
        name, start, end = mention[1], mention.start(), mention.end()
        bit = BIT[name]
        if seen & bit:
            continue
        seen |= bit
        if any(a <= start < b for a, b in parts) and plain.startswith(" = ", end) and BEFORE.search(plain, 0, start):
            if not re.search(rf"\b{name}\b", plain[end + 3:plain.index(";", end)]):
                writes |= bit
                continue
        reads |= bit
    known[text] = reads, writes | writes << PERHAPS, bits(a or b for a, b in CHANGE.findall(plain)), site
    return known[text]


def given(need):
    """What has to be in the context for a call that reads this."""
    return need & (1 << PERHAPS) - 1 | need >> PERHAPS


def spread(bodies, following, labels):
    """The texts of the instructions, each one with one call or exit at most: after a call at the end of a function there may
    be another jump."""
    texts, where = [], []
    for body in bodies:
        text = "\n".join(body).replace("@zero_upper", " ".join(f"{name} = (x64_half){{0}};" for name in HIGH))
        where.append(len(texts))
        cut = text.find("@load") + 5
        texts += [text[:cut], text[cut:]] if cut > 5 and "@" in text[cut:] else [text]
    after = [None] * len(texts)
    for k, targets in enumerate(following):
        last = (where[k + 1] if k + 1 < len(where) else len(texts)) - 1
        if last != where[k]:
            after[where[k]] = [last]
        after[last] = [where[target] for target in targets]
    return texts, after, {where[k]: label for k, label in labels.items()}, where


class Function:
    """A function, before it is written."""

    def __init__(self, name, start, code, bodies, following, labels, shift, early={}):
        """`code`: its instructions; `shift`: how many bodies there are before the first one of them; `early`: {position of an
        instruction: lines that go before it and only name registers with what they will have later} (soon.py)."""
        self.name, self.start = name, start
        self.texts, self.after, self.labels, where = spread(bodies, following, labels)
        self.code = code
        self.where = where[shift:]
        self.early = {self.where[k]: lines for k, lines in early.items()}
        self.joins = [0] * len(self.texts)
        for targets in self.after:
            for target in targets:
                self.joins[target] += 1
        self.joins[0] += 1
        self.unsafe = 0      # registers whose PUSH and POP have to stay
        self.changed = 0     # of the ones in KEPT, what may not be as it was at the end
        self.may = 0         # what it, or another one that it calls, may change
        self.sure = LOST     # what is written on every way through it
        self.needs = 0       # what it reads from who calls it
        self.wanted = 0      # what they want from it
        self.votes = [0, 0]  # how many of them look at RAX, and at V0
        self.result = None
        self.sites = {k: site for k, text in enumerate(self.texts) if "@" in text and (site := effects(text)[3])}
        self.odd = False     # does it jump away with something on its stack?
        self.watch = False
        self.called = False  # by another one, and not only by its address

    def targets(self, kind):
        return [target for how, target in self.sites.values() if how == kind]

    # What it gives back as it was

    def follow_stack(self, functions):
        """Finds `changed`, and what PUSH, POP and the like do only to keep the registers of who called."""
        code, where = self.code, self.where
        index = {k: i for i, k in enumerate(where)}
        entry = tuple(("stack", 0, 0) if i == STACK_POINTER else ("entry", i) for i in range(16))
        states, work = {0: (entry, {})}, [0]
        lost, touched, self.odd, saves, restores = 0, 0, False, {}, {}
        while work:
            k = work.pop()
            registers, slots = list(states[k][0]), dict(states[k][1])
            while True:
                text, site = self.texts[k], self.sites.get(k)
                ins = code[index[k]] if k in index else None
                saves.pop(k, None)  # what was thought with less paths may not be so with all of them
                restores.pop(k, None)
                if site and site[0] in (TAIL, RETURN):
                    top = registers[STACK_POINTER]
                    fine = top == ("stack", 0, 0) and not (site[0] == RETURN and ins.op_count)
                    if not fine:
                        lost |= RSP
                    for i in range(16):
                        if KEPT >> i & 1 and i != STACK_POINTER and registers[i] != ("entry", i):
                            lost |= 1 << i
                    if site[0] == TAIL:
                        target = functions.get(site[1])
                        lost |= target.changed if target else 0
                        self.odd |= not fine
                if ins is not None and not self._special(ins, k, registers, slots, saves, restores):
                    touched |= self._touch(ins, registers, slots)
                    writes = effects(text)[2] & 0xffff
                    if writes:
                        if ins.mnemonic in (M.SUB, M.ADD, M.LEA, M.MOV, M.AND, M.PUSH, M.POP) or ins.is_stack_instruction:
                            self._move(ins, k, registers, writes)
                        else:
                            for i in range(16):
                                if writes >> i & 1:
                                    registers[i] = None
                    if ins.mnemonic in (M.PUSH, M.PUSHFQ):
                        touched |= self._overwrite(registers[STACK_POINTER], 8, slots)
                if site and site[0] == CALL:
                    target = functions.get(site[1])
                    top = registers[STACK_POINTER]
                    if top:  # it is after the return address was taken again
                        for slot in [s for s in slots if s[0] == top[1] and s[1] < top[2]]:
                            del slots[slot]
                    for i in range(16):
                        if not KEPT >> i & 1 or target and target.changed >> i & 1:
                            registers[i] = None
                targets = self.after[k]
                if len(targets) == 1 and self.joins[targets[0]] == 1:
                    k = targets[0]
                    continue
                for target in targets:
                    old = states.get(target)
                    if old is None:
                        states[target] = tuple(registers), dict(slots)
                    else:
                        both = tuple(a if a == b else None for a, b in zip(old[0], registers))
                        left = {slot: r for slot, r in old[1].items() if slots.get(slot) == r}
                        if both == old[0] and len(left) == len(old[1]):
                            continue
                        states[target] = both, left
                    work.append(target)
                break
        self.changed = lost
        return saves, restores, touched

    @staticmethod
    def _stack_place(ins, registers):
        """(side, offset) of the memory that an instruction names, if it is at a known place of the stack."""
        base = NUMBERS.get(ins.memory_base)
        value = registers[base] if base is not None else None
        if not value or value[0] != "stack" or ins.memory_index != Register.NONE:
            return None
        return value[1], value[2] + order.signed(ins.memory_displacement)

    def _special(self, ins, k, registers, slots, saves, restores):
        """Saving a register that still has what it had at the start, and getting it back. True: there is nothing else to do."""
        m = ins.mnemonic
        if m == M.PUSH and ins.op0_kind == OpKind.REGISTER and ins.op0_register in NUMBERS:
            i, top = NUMBERS[ins.op0_register], registers[STACK_POINTER]
            if not top or registers[i] != ("entry", i):
                return False
            top = "stack", top[1], top[2] - 8
            registers[STACK_POINTER] = top
            self._overwrite(top, 8, slots)
            slots[top[1:]] = i
            saves[k] = i
            return True
        if m == M.POP and ins.op0_kind == OpKind.REGISTER and ins.op0_register in NUMBERS and registers[STACK_POINTER]:
            i, top = NUMBERS[ins.op0_register], registers[STACK_POINTER]
            if slots.get(top[1:]) != i or not KEPT >> i & 1:
                return False
            del slots[top[1:]]
            registers[STACK_POINTER] = "stack", top[1], top[2] + 8
            registers[i] = "entry", i
            restores[k] = i
            return True
        if m == M.LEAVE and registers[FRAME]:
            frame = registers[FRAME]
            if frame[0] != "stack" or slots.get(frame[1:]) != FRAME:
                return False
            del slots[frame[1:]]
            registers[STACK_POINTER] = "stack", frame[1], frame[2] + 8
            registers[FRAME] = "entry", FRAME
            restores[k] = FRAME
            return True
        if m == M.MOV and ins.op_count == 2 and ins.op0_kind != ins.op1_kind and OpKind.MEMORY in (ins.op0_kind, ins.op1_kind):
            save = ins.op0_kind == OpKind.MEMORY
            i, slot = NUMBERS.get(ins.op1_register if save else ins.op0_register), self._stack_place(ins, registers)
            if i is None or slot is None or not KEPT >> i & 1:
                return False
            if save and registers[i] == ("entry", i):
                self._overwrite(("stack", *slot), 8, slots)
                slots[slot] = i
                saves[k] = i
                return True
            if not save and slots.get(slot) == i:
                registers[i] = "entry", i
                restores[k] = i
                return True
        return False

    @staticmethod
    def _overwrite(top, size, slots, only_reads=False):
        touched = 0
        if top:
            for slot in [s for s in slots if s[0] == top[1] and s[1] < top[2] + size and top[2] < s[1] + 8]:
                touched |= 1 << (slots[slot] if only_reads else slots.pop(slot))
        return touched

    def _touch(self, ins, registers, slots):
        """An instruction that looks at a register saved in the stack, or writes over it."""
        if not slots or ins.mnemonic == M.LEA:
            return 0
        touched = 0
        if OpKind.MEMORY in [ins.op_kind(i) for i in range(ins.op_count)]:
            slot = self._stack_place(ins, registers)
            if slot:
                only_reads = all(used.access in ONLY_READS for used in order.FACTORY.info(ins).used_memory())
                touched = self._overwrite(("stack", *slot), MemorySizeExt.size(ins.memory_size) or 64, slots, only_reads)
        if ins.mnemonic in (M.POP, M.POPFQ, M.LEAVE):
            touched |= self._overwrite(registers[FRAME if ins.mnemonic == M.LEAVE else STACK_POINTER], 8, slots, True)
        return touched

    @staticmethod
    def _move(ins, k, registers, writes):
        m, old = ins.mnemonic, list(registers)
        for i in range(16):
            if writes >> i & 1:
                registers[i] = None
        if ins.mnemonic in (M.PUSH, M.POP, M.PUSHFQ, M.POPFQ):
            top = old[STACK_POINTER]
            if top and not (m == M.POP and ins.op0_kind == OpKind.REGISTER and ins.op0_register == Register.RSP):
                registers[STACK_POINTER] = "stack", top[1], top[2] + ins.stack_pointer_increment
            return
        if ins.flow_control in (FLOW.CALL, FLOW.INDIRECT_CALL):
            registers[STACK_POINTER] = old[STACK_POINTER]
            return
        if ins.op_count != 2 or ins.op0_kind != OpKind.REGISTER or ins.op0_register not in NUMBERS:
            return
        to = NUMBERS[ins.op0_register]
        constant = ins.op1_kind in (OpKind.IMMEDIATE8TO64, OpKind.IMMEDIATE32TO64)
        if m == M.MOV and ins.op1_kind == OpKind.REGISTER and ins.op1_register in NUMBERS:
            registers[to] = old[NUMBERS[ins.op1_register]]
        elif not old[to] and m != M.LEA:
            return
        elif m in (M.SUB, M.ADD) and constant and old[to][0] == "stack":
            amount = order.signed(ins.immediate(1))
            registers[to] = "stack", old[to][1], old[to][2] + (amount if m == M.ADD else -amount)
        elif m == M.AND and constant and to == STACK_POINTER:
            registers[to] = "stack", k + 1, 0
        elif m == M.LEA:
            place = Function._stack_place(ins, old)
            registers[to] = ("stack", *place) if place else None

    def leave_out(self, saves, restores, touched, plain):
        """Takes away what only saves registers. `plain`: the positions of the instructions that order.py has nothing to say about."""
        index = {k: i for i, k in enumerate(self.where)}
        self.saves, self.restores = saves, restores
        never = self.changed | touched | self.unsafe
        for i in set(restores.values()):
            if not never >> i & 1 and self._read_after(i):
                never |= 1 << i
        for places in (saves, restores):
            for k, i in places.items():
                if index[k] not in plain:
                    never |= 1 << i
        texts, self.dropped = list(self.texts), {}
        for places in (saves, restores):
            for k, i in places.items():
                if never >> i & 1 or not (KEPT >> i & 1 or i == 0):
                    continue
                m = self.code[index[k]].mnemonic
                self.dropped[k] = re.sub(rf"\b{NAMES[i]}\b", f"X64_TRUTH({NAMES[i]})", self.texts[k])  # for `watch`
                texts[k] = {M.PUSH: "rsp -= 8;", M.POP: "rsp += 8;", M.LEAVE: "rsp = rbp + 8;"}.get(m, "")
        if not self.changed & RSP:
            for k, (kind, _) in self.sites.items():
                if kind == RETURN and texts[k] == "rsp += 8; @leave return;":
                    texts[k] = "@leave return;"
        if not self.watch and (not self.sites or all(kind == RETURN for kind, _ in self.sites.values())):
            self._forget_stack(texts)
        self.out = sum(1 << i for i in {*saves.values(), *restores.values()} if KEPT >> i & 1 and not never >> i & 1)
        return texts

    def _forget_stack(self, texts):
        """A function that calls no other often only moves RSP and RBP, and never uses them."""
        only = []
        for k, text in enumerate(texts):
            reads, _, changes, site = effects(text)
            if (reads | changes) & PURE:
                if self.changed or (reads | changes) & ~PURE or site and "rsp" in text or re.search(r"X64_|ctx|goto|chain", text):
                    return
                only.append(k)
        for k in only:
            texts[k] = ""

    def _read_after(self, i):
        """Does something look at the register after it is back?"""
        bit, seen, work = 1 << i, set(), [t for k, r in self.restores.items() if r == i for t in self.after[k]]
        while work:
            k = work.pop()
            if k in seen or self.restores.get(k) == i:
                continue
            seen.add(k)
            reads, writes, _, _ = effects(self.texts[k])
            if reads & bit and self.saves.get(k) != i:
                return True
            if not writes & bit:
                work += self.after[k]
        return False

    # Which registers matter

    def condense(self, texts):
        """Runs of instructions in one piece: (reads, writes, call or exit, where it goes)."""
        self.texts = texts
        self.effects = [effects(text) for text in texts]
        first, starts, number = [], [], {}
        for k in range(len(texts)):
            before = k - 1
            if k and self.joins[k] == 1 and self.after[before] == [k] and before not in self.sites:
                number[k] = number[before]
                starts[-1].append(k)
            else:
                number[k] = len(starts)
                starts.append([k])
        self.runs = []
        for run in starts:
            reads = writes = 0
            for k in run:
                more, sure = self.effects[k][:2]
                reads |= more & ~writes
                writes |= sure
            self.runs.append((reads, writes, self.sites.get(run[-1]), [number[target] for target in self.after[run[-1]]]))
        self.before = [[] for _ in self.runs]
        for n, (*_, targets) in enumerate(self.runs):
            for target in targets:
                self.before[target].append(n)

    def written(self, functions):
        """What is written before every exit."""
        into, work, found = [None] * len(self.runs), [0], LOST
        into[0] = 0
        while work:
            n = work.pop()
            _, writes, site, targets = self.runs[n]
            now = into[n] | writes & LOST
            if site and site[0] == CALL:
                now |= functions[site[1]].sure if site[1] in functions else LOST
            for target in targets:
                left = now if into[target] is None else into[target] & now
                if left != into[target]:
                    into[target] = left
                    work.append(target)
        for (_, writes, site, _), now in zip(self.runs, into):
            if site and site[0] in (RETURN, TAIL) and now is not None:
                more = functions[site[1]].sure if site[1] in functions else LOST if site[0] == TAIL else 0
                found &= now | writes | more
        return found

    def live(self, program, at_the_end):
        """What is read later from each run on; and, with `at_the_end` in the exits, what is read after each call."""
        into, after_call = [0] * len(self.runs), []
        work, waiting = list(range(len(self.runs))), set(range(len(self.runs)))
        while work:
            n = work.pop()
            waiting.discard(n)
            reads, writes, site, targets = self.runs[n]
            out = 0
            for target in targets:
                out |= into[target]
            if site:
                need, lost = program.of_site(site, at_the_end)
                out = need | out & ~lost
            now = reads | out & ~writes
            if now != into[n]:
                into[n] = now
                for source in self.before[n]:
                    if source not in waiting:
                        waiting.add(source)
                        work.append(source)
        return into


class Calls:
    """All the functions of a program."""

    def __init__(self, functions, hidden, watch=False):
        """`functions`: {start: Function}. `hidden`: the ones whose address the program never takes. They leave in the
        context only what the ones that call them want: to call one by its address stops the program, saying so."""
        self.functions, self.hidden, self.watch = functions, hidden, watch
        self.unknown = RSP | ARGUMENTS << PERHAPS
        self.callers = {}
        for start, f in functions.items():
            for kind, target in f.sites.values():
                if target in functions:
                    self.callers.setdefault(target, set()).add(start)
                    functions[target].called = True

    def spread(self, work, change):
        """Runs `change` (which says whether a function changed) until nothing changes: it goes to the ones that call it."""
        work, waiting = list(work), set(work)
        while work:
            start = work.pop()
            waiting.discard(start)
            if change(self.functions[start]):
                for caller in self.callers.get(start, ()):
                    if caller not in waiting:
                        waiting.add(caller)
                        work.append(caller)

    def of_site(self, site, at_the_end=0):
        """(what a call or an exit reads, what is of no use before it because it writes that)"""
        kind, target = site
        f = self.functions.get(target)
        if kind == CALL:  # what was perhaps an argument is not one after another call, unless that one may give it back: F(G(X))
            return (f.needs & ~ALL_FLAGS, f.sure | ALL_FLAGS | (LOST & ~(PASSED_ON & ~f.sure)) << PERHAPS) if f else \
                (self.unknown, LOST | ALL_FLAGS | LOST << PERHAPS)
        if kind == TAIL:
            return (f.needs | at_the_end & ~f.sure, 0) if f else (self.unknown | at_the_end & ~LOST, 0)
        return at_the_end if kind == RETURN else RSP if kind in (TRAP, OVER) else 0, 0

    def look(self, plain):
        """`plain`: {start: positions of the instructions that order.py has nothing to say about}"""
        functions = self.functions
        for f in functions.values():
            f.whole, f.watch = f.texts, self.watch

        def stack(f):
            before = f.changed
            f.kept = f.follow_stack(functions)
            f.changed |= before
            return f.changed != before
        self.spread(functions, stack)
        while True:
            for start, f in functions.items():
                f.texts = f.whole
                f.condense(f.leave_out(*f.kept, plain[start]))
            self.read()
            again = False
            for f in functions.values():  # what it leaves out, another one that it jumps to may want
                for target in f.targets(TAIL):
                    wanted = functions[target].needs & f.out if target in functions else 0
                    again |= wanted != 0
                    f.unsafe |= wanted
            if not again:
                break
        self.wants()
        self.choose_results()

    def read(self):
        """Finds `may`, `sure` and `needs`."""
        functions = self.functions
        for f in functions.values():
            f.needs, f.may, f.sure = 0, f.changed, LOST
            for *_, changes, site in f.effects:
                f.may |= changes & LOST
                if site and site[0] in (CALL, TAIL) and site[1] not in functions:
                    f.may |= LOST

        def may(f):
            before = f.may
            for kind, target in f.sites.values():
                if kind in (CALL, TAIL) and target in functions:
                    f.may |= functions[target].may & LOST
            return f.may != before
        self.spread(functions, may)

        def sure(f):
            before = f.sure
            f.sure = f.written(functions)
            return f.sure != before
        self.spread(functions, sure)

        def needs(f):
            before = f.needs
            f.needs |= f.live(self, 0)[0]
            return f.needs != before
        self.spread(functions, needs)
        wide = 0
        for f in functions.values():
            wide |= f.needs & WIDE_ARGUMENTS
        if wide & ~(self.unknown >> PERHAPS):  # __m256 may go to a function called by its address
            self.unknown |= wide << PERHAPS
            self.spread(functions, needs)

    def wants(self):
        functions = self.functions
        everyone = RESULTS
        for f in functions.values():  # does anyone look at a __m256 after a call?
            into = f.live(self, 0)
            if any(site and site[0] == CALL and into[t] & WIDE_RESULT for _, _, site, targets in f.runs for t in targets):
                everyone |= WIDE_RESULT
                break
        for start, f in functions.items():
            f.wanted = f.changed | (0 if start in self.hidden else everyone)
        work, waiting = sorted(functions, reverse=True), set(functions)
        while work:
            start = work.pop()
            waiting.discard(start)
            f = functions[start]
            into = f.live(self, f.wanted)
            for n, (_, _, site, targets) in enumerate(f.runs):
                if not site or site[1] not in functions or site[0] not in (CALL, TAIL):
                    continue
                target = functions[site[1]]
                more = f.wanted
                if site[0] == CALL:
                    more = 0
                    for t in targets:  # a result may go on to one that nobody knows without being named: F(G()), with a float
                        more |= into[t] | into[t] >> PERHAPS & PASSED_ON
                more &= target.may
                if more & ~target.wanted:
                    target.wanted |= more
                    if target.start not in waiting:
                        waiting.add(target.start)
                        work.append(target.start)

    def choose_results(self):
        functions = self.functions
        rax, v0 = BIT["rax"], BIT["v0"]
        for f in functions.values():
            into = f.live(self, f.wanted)
            for _, _, site, targets in f.runs:
                if site and site[0] == CALL and site[1] in functions:
                    after = 0
                    for t in targets:
                        after |= into[t]
                    if after & (rax | v0) in (rax, v0):
                        functions[site[1]].votes[after & v0 != 0] += 1
        for f in functions.values():
            has = [f.may & f.wanted & bit for bit in (rax, v0)]
            f.result = "v0" if has[1] and f.votes[1] > f.votes[0] * (has[0] != 0) else "rax" if has[0] else None
            if f.start not in self.callers or any(target not in functions for target in f.targets(TAIL)):
                f.result = None  # nobody would take it; or so that C can jump, as it does

        def same(f):  # and so that it can to another one of these
            if f.result and any(functions[target].result != f.result for target in f.targets(TAIL)):
                f.result = None
                return True
            return False
        self.spread(functions, same)
        for f in functions.values():
            if f.start not in self.callers:  # only called by its address: a second function would be one more step
                f.arguments, f.passed = [], 0
                continue
            f.arguments = [name for name in IN_ORDER if f.needs & BIT[name]][:MOST] + [name for name in LOW + HIGH if f.needs & BIT[name]][:MOST_VECTORS]
            f.passed = sum(BIT[name] for name in f.arguments)

    # Writing

    def head(self, f):
        """The declaration of the function in C, and what the one for the table does."""
        if not f.arguments and not f.result:
            return f"void {f.name}(X64Ctx *ctx)", None
        kind = {None: "void", "rax": "uint64_t", "v0": "x64_half"}[f.result]
        return (f"{kind} {f.name}_in(X64Ctx *ctx" + "".join(f", {'uint64_t' if n in NAMES else 'x64_half' if n in LOW + HIGH else 'uint8_t'} {n}" for n in f.arguments) + ")",
                (f"{place(f.result)} = " if f.result else "") + f"{f.name}_in(ctx" + "".join(f", {place(n)}" for n in f.arguments) + ");")

    def summary(self):
        """What it was able to do, for who translates a program."""
        every = self.functions.values()
        calls = [target for f in every for kind, target in f.sites.values() if kind == CALL]
        return (f"registradores entre funções: {sum(f.changed != 0 for f in every)} funções sem prova de que os devolvem, "
                f"{sum(f.out != 0 for f in every)} que deixam de guardar algum, {sum(len(f.arguments) for f in every)} argumentos, "
                f"{sum(f.result is not None for f in every)} resultados; chamadas: {sum(t in self.functions for t in calls)} diretas, "
                f"{sum(t not in self.functions for t in calls)} por endereço ou do sistema")

    def write(self, start):
        f = self.functions[start]
        texts, after, seen = f.texts, f.after, f.effects
        count = len(texts)
        sites = [None] * count
        for k, (kind, target) in f.sites.items():
            g = self.functions.get(target)
            need, lost = self.of_site((kind, target))
            may = g.may if g else LOST if kind in (CALL, TAIL) else 0
            sites[k] = kind, g, need, lost, may
        # Backward: what is read later
        later, into, before = [0] * count, [0] * count, [[] for _ in texts]
        for k, targets in enumerate(after):
            for target in targets:
                before[target].append(k)
        # Forward: what may differ from the context when each instruction starts
        changed = [0] * count
        changed[0] = f.passed

        def past(k):
            now = changed[k] | seen[k][2]
            if sites[k] and sites[k][0] == CALL:
                g = sites[k][1]
                now = now & ~sites[k][4] | KEPT & ~(g.changed if g else 0) | (BIT[g.result] if g and g.result else 0)
            return now
        work = list(range(count))[::-1]
        while work:
            k = work.pop()
            now = past(k)
            for target in after[k]:
                if changed[target] | now != changed[target]:
                    changed[target] |= now
                    work.append(target)

        def leaving(k):  # what an exit gives to the context
            kind, g, need, _, _ = sites[k]
            held = changed[k] | seen[k][2]
            if kind == RETURN:
                return held & f.wanted & ~(BIT[f.result] if f.result else 0)
            if g:
                return held & (given(need) & ~g.passed | f.wanted & ~g.sure)
            return held & (-1 if f.odd else given(need) | f.wanted & ~LOST)

        def expected(k):  # what who called looks at, from here or from the context, where a call before may have to leave it
            g = sites[k][1]
            return f.wanted & (-1 if start in self.hidden else KEPT) & ~(g.sure if g else 0)
        work = list(range(count))
        while work:
            k = work.pop()
            out = later[k]
            if sites[k]:
                kind, g, need, lost, _ = sites[k]
                if kind == RETURN:
                    need = leaving(k) | expected(k) | (BIT[f.result] if f.result else 0)
                elif kind == TAIL:
                    need |= leaving(k) | expected(k)
                out = need | out & ~lost
            now = seen[k][0] | out & ~seen[k][1]
            if now != into[k]:
                into[k] = now
                for source in before[k]:
                    if later[source] | now != later[source]:
                        later[source] |= now
                        work.append(source)
        body = []
        nothing = {None: "return;", "rax": "return 0;", "v0": "return (x64_half){0};"}[f.result]
        places = {k: ins.ip for k, ins in zip(f.where, f.code)}
        for k, text in enumerate(texts):
            if k in f.labels:
                body.append(f"{f.labels[k]}:;")
            body += ["    " + line for line in f.early.get(k, ())]
            if self.watch:
                body += self._saw(f, k, places.get(k, start))
            if sites[k]:
                text = SITE.sub(lambda found: "\0", text, count=1).replace("return;", nothing).replace("\0", self._site(f, texts[k], sites[k], changed[k] | seen[k][2], later[k],
                                                                                                  leaving(k) if sites[k][0] in (TAIL, RETURN) else 0))
            elif f.result:
                text = text.replace("return;", nothing)
            if self.watch:
                text = self._now(f, k, text, sites[k])
            body += ["    " + line for line in text.split("\n") if line]
        written = "\n".join(body)
        used = bits(MENTION.findall(written)) & ~f.passed
        head, table = self.head(f)
        if table and start in self.hidden:
            table = f'x64_trap(ctx, ctx->image_base + {start:#x}ull, "função que o tradutor não viu ser chamada por endereço");'
        out = [f"void {f.name}(X64Ctx *ctx) {{ {table} }}"] if table else []
        out.append(head + " {")
        for kind, names in (("uint64_t", NAMES), ("x64_half", LOW + HIGH), ("uint8_t", FLAGS)):
            local = [f"{n} = {place(n)}" for n in names if used & BIT[n]]
            if local:
                out.append(f"    {kind} {', '.join(local)};")
        if re.search(r"\bchain\b", written):
            out.append("    uint64_t chain = 0;")
        if "X64_SPIN_POINT" in written:
            out.append("    uint32_t spins = 0;")
        if f.result:
            body.append("    " + nothing)
        return "\n".join(out + body + ["}"])

    @staticmethod
    def _saw(f, k, address):
        """Before an instruction: are the registers that it reads as they would be in the CPU?"""
        name = {ip: MNEMONICS[m] for ip, m in ((ins.ip, ins.mnemonic) for ins in f.code if ins.ip == address)}.get(address, "-")
        return [f'    X64_SAW{"" if register in NAMES else "_HALF"}({address:#x}, "{name}", {int(k in f.saves)}, {register});'
                for register in chosen(f.effects[k][0] & (1 << PERHAPS) - 1 & ~ALL_FLAGS)]

    @staticmethod
    def _now(f, k, text, site):
        """The text of an instruction, and what it writes, as the CPU has it."""
        if k in f.dropped:
            return f.dropped[k] + "\nX64_NOW(rsp);"
        wrote = f.effects[k][2] & ~ALL_FLAGS
        now = " ".join(f"X64_NOW({register});" for register in chosen(wrote))
        if site and site[0] == RETURN and "rsp += " not in f.texts[k]:
            return "X64_TRUTH(rsp) += 8; " + text
        if site and site[0] in (CALL, RETURN) and wrote:  # before the other function, or the one that called, looks at it
            first = text.index(";", text.index("X64_M64(rsp) = " if site[0] == CALL else "rsp += ")) + 1
            return f"{text[:first]} {now} {text[first:]}"
        return re.sub(r"\bgoto (\w+);", rf"{{ {now} goto \1; }}", text) + "\n" + now if now else text

    @staticmethod
    def _site(f, text, site, held, later, leaving):
        kind, g, need, lost, may = site
        found = SITE.search(text)
        inner = re.sub(r"^@\w+ ?|(?:@load|return;)$", "", found.group()).strip()
        if g:
            inner = f"{g.name}{'_in' if g.arguments or g.result else ''}(ctx" + "".join(f", {n}" for n in g.arguments) + ");"
        back = {None: "return;", "rax": "return rax;", "v0": "return v0;"}[f.result]
        if kind == CALL:
            put = held & (given(need) & ~(g.passed if g else 0) | (later | later >> PERHAPS & PASSED_ON) & may & ~lost & ~need)
            result = BIT[g.result] if g and g.result else 0
            took = later & may & ~result
            back = " rsp += 8;" if not g or not g.changed & RSP else ""  # its RET, which left RSP alone
            return save(put) + (f"{g.result} = " if result else "") + inner + load(took) + back
        if kind == TRAP:
            return save(held & RSP) + inner
        if kind == MODE:  # what was calculated before it stays before it
            around = later & VECTORS
            return save(held & around) + inner + load(around)
        if kind == OVER:
            return save(held & RSP) + (inner + " " if inner else "") + {None: "return;", "rax": "return 0;", "v0": "return (x64_half){0};"}[f.result]
        if kind == RETURN:
            return save(leaving) + back
        # Who called takes from the context what this one does not give back. The other one does give it back, and so it
        # says nothing of it: what is there now is whatever it, or one that it called, left
        again = f.changed & ~(g.changed if g else 0) if f.called else 0
        if again:
            put = save(again & ~RSP) + ("ctx->rsp = rsp + 8; " if again & RSP else "")
            if g and g.result and g.result == f.result:
                kind = {"rax": "uint64_t", "v0": "x64_half"}[g.result]
                return save(leaving) + f"{{ const {kind} result = {inner} {put}return result; }}"
            return save(leaving) + (f"{place(g.result)} = " if g and g.result else "") + f"{inner} {put}return;"
        if g and g.result and g.result == f.result:
            return save(leaving) + f"return {inner}"
        if g and g.result:  # this one has none
            return save(leaving) + f"{place(g.result)} = {inner} return;"
        return save(leaving) + f"{inner} return;"


def save(which):
    return "".join(f"{place(name)} = {name}; " for name in chosen(which))


def load(which):
    return "".join(f" {name} = {place(name)};" for name in chosen(which))
