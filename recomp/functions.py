# SPDX-License-Identifier: GPL-2.0-or-later
"""Finds the functions of an image and translates them.

Adapted from scripts/add_missing_functions.py and scripts/add_cluster_auto.py of OlympusPort, by KaueSantosOFC.
"""
import bisect
import collections
import re
import struct

from iced_x86 import Decoder, FlowControl, Mnemonic, OpKind, RflagsBits

import calls
import decide
import ehframe
import jumptables
import order
import ps4
import simd
import soon
from instructions import FLAGS, HANDLERS, STOPS, Translator

FLOW = FlowControl
CHAIN = re.compile(r"\bchain\b")
GOTO = re.compile(r"goto L_([0-9a-f]+);")
CONTINUES = {FLOW.NEXT, FLOW.CONDITIONAL_BRANCH, FLOW.CALL, FLOW.INDIRECT_CALL, FLOW.INTERRUPT}
CALLS = {FLOW.CALL, FLOW.INDIRECT_CALL}
NO_RETURN = {"Ou3iL1abvng"}  # __stack_chk_fail: the last call of most functions, with no code after it
RFLAGS = {"cf": RflagsBits.CF, "pf": RflagsBits.PF, "zf": RflagsBits.ZF, "sf": RflagsBits.SF, "of": RflagsBits.OF}


class Image:
    """A program in memory: rva 0 is the start of `data`."""

    def __init__(self, data, code, functions):
        self.data = data            # bytes, as loaded
        self.code = code            # [(start, end)] that can run
        self.functions = functions  # {start: size}, from the unwind tables
        self.constants = []         # [(start, end)] that nobody can write
        self.relocations = {}       # {place: rva written there, plus the address of the image}
        self.symbols = {}           # {name: rva}, of functions and of data
        self.entries = []           # functions known by other means
        self.untyped = []           # names that may be of functions or of data
        self.text = None            # [(start, end)] where functions known only by their address may be; None: anywhere
        self.imports = []           # of ps4.py; number n is called at slots + n * ps4.SLOT
        self.slots = 0
        self.fixed = {}             # {place: rva always written there}: what the PLT jumps through
        self.ps4 = None             # ps4.Linked, with the rest

    def executable(self, rva):
        return any(start <= rva < end for start, end in self.code)

    def constant(self, rva):
        return rva in self.fixed or any(start <= rva < end for start, end in self.constants)

    @classmethod
    def from_elf(cls, file, only_code=False):
        """`only_code`: to look at the instructions, without relocations nor symbols."""
        if file[:5] != b"\x7fELF\x02":
            raise ValueError("não é um ELF de 64 bits")
        if ps4.is_ps4(file) and not only_code:
            return cls.from_ps4([("programa", file)])
        headers, = struct.unpack_from("<Q", file, 0x20)
        count, = struct.unpack_from("<H", file, 0x38)
        segments = [struct.unpack_from("<IIQQQQQQ", file, headers + i * 56) for i in range(count)]
        loads = [s for s in segments if s[0] in (ps4.PT_LOAD, ps4.PT_SCE_RELRO)]
        data = bytearray(max(s[3] + s[6] for s in loads))
        for _, _, offset, address, _, size, _, _ in loads:
            data[address:address + size] = file[offset:offset + size]
        unwind = next((s[3] for s in segments if s[0] == 0x6474e550), None)
        functions = ehframe.function_ranges(bytes(data), unwind, 0, 0) if unwind is not None else {}
        image = cls(bytes(data), [(s[3], s[3] + s[5]) for s in loads if s[1] & 1], functions)
        image.constants = [(s[3], s[3] + s[6]) for s in loads if not s[1] & 2]
        dynamic = next((s for s in segments if s[0] == 2), None)
        if dynamic and not only_code:
            entries = {}
            for tag, value in struct.iter_unpack("<QQ", data[dynamic[3]:dynamic[3] + dynamic[6] // 16 * 16]):
                if tag == 0:
                    break
                entries[tag] = value
            image._read_dynamic(entries)
        return image

    @classmethod
    def from_ps4(cls, files):
        """`files`: [(name, bytes)], the program first and then the modules that go with it."""
        linked, functions, code, constants, text = ps4.Linked(files), {}, [], [], []
        for module, base in zip(linked.modules, linked.bases):
            if module.unwind:
                known = {base + start: size for start, size in
                         ehframe.function_ranges(bytes(module.data), module.unwind.address, 0, 0).items()}
                functions.update(known)
                if known:  # the constants are in the same segment, after the code: many addresses are of them
                    text.append((min(known), max(start + size for start, size in known.items())))
            for s in module.loads:
                if s.flags & 1:
                    code.append((base + s.address, base + s.address + s.file_size))
                if not s.flags & 2 or s.type == ps4.PT_SCE_RELRO:
                    constants.append((base + s.address, base + s.address + s.size))
        image = cls(bytes(linked.data), code, functions)
        image.constants, image.text, image.ps4 = constants, text, linked
        image.relocations, image.symbols, image.fixed = linked.relocations, linked.symbols, linked.fixed
        image.imports, image.slots = linked.imports, linked.slots
        image.untyped = sorted(linked.untyped - linked.functions)
        image.entries = sorted(linked.functions) + [base + address for module, base in zip(linked.modules, linked.bases)
                                                    for address in (module.entry or None, module.start, module.stop) if address is not None]
        return image

    def _read_dynamic(self, entries):
        DT_STRTAB, DT_SYMTAB, DT_RELA, DT_RELASZ, DT_HASH = 5, 6, 7, 8, 4
        data = self.data
        if 23 in entries:  # DT_JMPREL
            raise ValueError("chamadas a outra biblioteca: ligue tudo em uma imagem só antes")
        for place, info, addend in struct.iter_unpack(
                "<QQQ", data[entries.get(DT_RELA, 0):entries.get(DT_RELA, 0) + entries.get(DT_RELASZ, 0)]):
            if info != 8:  # R_X86_64_RELATIVE
                raise ValueError(f"relocação {info:#x} em {place:#x}: só as relativas são aceitas aqui")
            self.relocations[place] = addend
        if DT_HASH in entries:
            symbols, = struct.unpack_from("<I", data, entries[DT_HASH] + 4)
            for i in range(1, symbols):
                name, info, _, section, value, _ = struct.unpack_from("<IBBHQQ", data, entries[DT_SYMTAB] + i * 24)
                start = entries[DT_STRTAB] + name
                if section:
                    self.symbols[data[start:data.index(b"\0", start)].decode()] = value
                    if info & 15 == ps4.STT_FUNC:
                        self.entries.append(value)


class Program:
    def __init__(self, image):
        self.image = image
        self.translator = Translator()
        self.functions = {}  # start: instructions, in address order
        self.barriers = collections.Counter()
        self.loose = None    # {function: its loads that choose nothing}, when all the functions are known
        self.missing = []    # (function, address, instruction) without a translation
        self.calls = None    # calls.Calls, when all of them are ready to be written
        self.watch = False   # recomp.py --watch
        self._starts = sorted(image.functions)
        self._ending = {}    # {address: whether a call there never returns}
        self.origin = {}     # how each one was found
        self._add(image.functions, "tabela de funções")
        # Functions without unwind information are known by who calls them or keeps their address
        # (the names of data do not count: the constants of a module are in the same segment as its code)
        self._add(image.entries, "nome ou início")
        self.not_functions = []  # names without a type that are not of functions
        for start in image.untyped:
            if start in self.functions or not image.executable(start):
                continue
            if not self._inside_known(start) and self._all_code(start):
                self._add([start], "nome sem tipo")
            else:
                self.not_functions.append(start)
        self.refused = []    # addresses that the image keeps and that are not of functions
        for start in sorted(set(image.relocations.values())):
            if start in self.functions or not image.executable(start) or self._inside_known(start):
                continue
            if self.in_text(start) and self._all_code(start):
                self._add([start], "endereço guardado")
            else:
                self.refused.append(start)
        slots = [image.slots + n * ps4.SLOT for n in range(len(image.imports))]
        self.translator.functions = {*self.functions, *slots}
        self.translator.fixed = image.fixed

    def _add(self, starts, origin):
        work = [(start, origin) for start in starts]
        while work:
            start, origin = work.pop()
            if start in self.functions or not self.image.executable(start):
                continue
            if start not in self.image.functions:
                bisect.insort(self._starts, start)
            self.functions[start], targets, _ = self._decode(start)
            self.origin[start] = origin
            work += [(a, origin if origin == "endereço guardado" else "chamada") for a in targets]

    def _all_code(self, start):
        """Whether what is at an address, and every function only known from there, looks like code. Constants can look
        like a few instructions, but then they call places that do not."""
        seen, work = set(), [start]
        while work:
            address = work.pop()
            if address in self.functions or address in seen:
                continue
            if not self.image.executable(address) or self._inside_known(address):
                return False
            _, targets, sound = self._decode(address)
            if not sound:
                return False
            seen.add(address)
            work += targets
        return True

    def in_text(self, address):
        return self.image.text is None or any(low <= address < high for low, high in self.image.text)

    def _inside_known(self, address):
        i = bisect.bisect_right(self._starts, address) - 1
        return i >= 0 and self._starts[i] != address and address < self._starts[i] + self.image.functions.get(self._starts[i], 0)

    def _end(self, start):
        if start in self.image.functions:
            return start + self.image.functions[start]
        i = bisect.bisect_right(self._starts, start)
        return min([end for begin, end in self.image.code if begin <= start < end] + self._starts[i:i + 1])

    def _decode(self, start):
        """Follows the code from the first instruction: what is between functions, or data, is never read. Returns the
        instructions, the functions they go to, and whether it all looks like code."""
        tables = {}
        while True:  # a call that does not return can have a table after it, which is only known at the end
            found, targets, sound, seen = self._follow(start, tables)
            if not any(inside_table(ins, seen) for ins in found):
                return found, targets, sound
            tables = seen

    def _ends(self, target):
        """Whether a call there never returns."""
        if target in self._ending:
            return self._ending[target]
        ins = next(iter(Decoder(64, self.image.data[target:target + 15], ip=target)), None)
        slot = self.image.fixed.get(ins.ip_rel_memory_address) if ins and ins.flow_control == FLOW.INDIRECT_BRANCH and \
            ins.is_ip_rel_memory_operand else target
        n = -1 if slot is None or not self.image.imports else (slot - self.image.slots) // ps4.SLOT
        self._ending[target] = 0 <= n < len(self.image.imports) and self.image.imports[n].name.split("#")[0] in NO_RETURN
        return self._ending[target]

    def _follow(self, start, tables):
        """`tables`: {start: end} of the ones already known; the ones found here are also in the answer."""
        tables = dict(tables)
        end, data = self._end(start), self.image.data
        found, targets, work, sound = {}, [], [start], True
        while work:
            ip = work.pop()
            while ip not in found and start <= ip < end:
                ins = next(iter(Decoder(64, data[ip:ip + 15], ip=ip)), None)
                if ins is None or ins.is_invalid:
                    sound = False
                    break
                if inside_table(ins, tables):
                    break
                sound &= ins.mnemonic in HANDLERS or ins.mnemonic in simd.HANDLERS
                found[ip] = ins
                flow = ins.flow_control
                if flow == FLOW.CALL:
                    targets.append(ins.near_branch_target)
                    if self._ends(ins.near_branch_target):
                        break
                elif flow in (FLOW.CONDITIONAL_BRANCH, FLOW.UNCONDITIONAL_BRANCH):
                    target = ins.near_branch_target
                    (work if start <= target < end else targets).append(target)
                elif flow == FLOW.INDIRECT_BRANCH:
                    before = [found[k] for k in sorted(found) if k < ip]
                    table = jumptables.detect(data, before, ins, start, end)
                    self.translator.jump_tables.pop(ip, None)
                    if table:
                        self.translator.jump_tables[ip] = table[0]
                        work += table[0]
                        tables[table[2]] = table[2] + 4 * len(table[0])
                if flow not in CONTINUES or ins.mnemonic in STOPS:
                    break
                ip += ins.len
            sound &= start <= ip < end
        return [found[k] for k in sorted(found)], targets, sound, tables

    def following(self, start):
        return successors(self.functions[start], self.translator.jump_tables)

    def translate(self, start):
        """The C function f_<rva>. The first time, all the others are prepared too."""
        return self.prepare().write(start)

    def prepare(self):
        if self.calls is None:
            plain, found = {}, {}
            for start in self.functions:
                found[start], plain[start] = self._translate(start)
            self.calls = calls.Calls(found, set(found) - self._addressed(), self.watch)
            self.calls.look(plain)
        return self.calls

    def _addressed(self):
        """The functions that something may call by their addresses."""
        image = self.image
        found = {*image.relocations.values(), *image.entries, *image.untyped, *image.symbols.values(), *(i.guest for i in image.imports)}
        for code in self.functions.values():
            for ins in code:
                if ins.mnemonic == Mnemonic.LEA:
                    found.add(ins.memory_displacement)
                elif ins.mnemonic in (Mnemonic.MOV, Mnemonic.PUSH):  # of a program that is always in the same place
                    found.update(ins.immediate(i) for i in range(ins.op_count) if ins.op_kind(i) in (OpKind.IMMEDIATE32, OpKind.IMMEDIATE64, OpKind.IMMEDIATE32TO64))
        return found

    def _translate(self, start):
        """The function, for calls.py, and the positions of the instructions that need nothing of order.py."""
        t, code = self.translator, self.functions[start]
        if self.loose is None:
            self.loose = decide.loose_loads(self)
        loose = self.loose.get(start, ())
        t.inside = {ins.ip for ins in code}
        missing = len(t.missing_at)
        t.calls = [ins.ip for ins in code if ins.flow_control in CALLS]
        following = self.following(start)
        live = live_flags(code, following)
        plan = order.plan(code, following, self.image.constant, start, loose)
        self.barriers["leituras soltas"] += len(loose)
        self.barriers.update(barrier for barrier, _, _ in plan if barrier)
        self.barriers["leituras ordenadas"] += sum(how == order.ITSELF for _, how, _ in plan)
        self.barriers["leituras encadeadas"] += sum(how == order.CHAINED for _, how, _ in plan)
        bodies, index = [], {ins.ip: k for k, ins in enumerate(code)}
        for k, ins in enumerate(code):
            barrier, how, takes = plan[k]
            t.takes_chain = takes
            body = t.translate(ins, live[k])
            t.takes_chain = False
            if takes and not CHAIN.search("\n".join(body)):  # not expected: order.py saw an address there
                barrier = {None: order.LOAD, order.STORE: order.ALL}[barrier]
                self.barriers["sem endereço para encadear"] += 1
            if how:
                body = order.order_load(body, how)
            if takes:
                body = ["X64_TAKES(1);", *body, "X64_TAKES(0);"]  # for tests/recomp/order_watch.c, as the next one
            if order.is_data(ins) or k in loose:
                body = [f"X64_DATA({1 if order.is_data(ins) else 2});", *body, "X64_DATA(0);"]  # for tests/recomp/order_watch.c
            if barrier:
                body.insert(0, f"X64_ORDER_{barrier}();")
            next_one = ins.ip + ins.len
            if ins.flow_control in CONTINUES and ins.mnemonic not in STOPS and (k + 1 == len(code) or code[k + 1].ip != next_one):
                # The next one in memory is not the next one here: bytes read in two ways, or the end after a call
                # that does not return
                over = ins.flow_control == FLOW.CALL and self._ends(ins.near_branch_target)
                body.append(f"goto L_{next_one:x};" if next_one in t.inside else "@over return;" if over else t.go(next_one))
            bodies.append(body)
        self.missing += [(start, *place) for place in t.missing_at[missing:]]
        following = [[index[a] for a in targets if a in index] for targets in following]
        labels = {index[a]: f"L_{a:x}" for a in {int(a, 16) for body in bodies for a in GOTO.findall("\n".join(body))}}
        early = {}
        for k, said in soon.soon(code, self.following(start), plan).items():
            early[k] = [f"X64_SOON({t.plain_address(code[at])}, {int(write)}, {int(sure)});" for at, write, sure in said]
            self.barriers["avisos"] += len(said)
        shift = int(bool(code) and code[0].ip != start)
        if shift:
            labels[index[start]] = f"L_{start:x}"
            bodies.insert(0, [f"goto L_{start:x};"])
            following = [[index[start] + 1], *([k + 1 for k in targets] for targets in following)]
            labels = {k + 1: label for k, label in labels.items()}
        plain = {k for k, (barrier, how, takes) in enumerate(plan) if not barrier and not how and not takes}
        return calls.Function(f"{t.prefix}f_{start:x}", start, code, bodies, following, labels, shift, early), plain


def flag_names(bits):
    return frozenset(name for name, bit in RFLAGS.items() if bits & bit)


def inside_table(ins, tables):
    return any(ins.ip < end and ins.ip + ins.len > start for start, end in tables.items())


def successors(code, tables):
    """Where each instruction may go to. None: somewhere unknown. `tables`: {address of an indirect jump: its targets}"""
    following = []
    for ins in code:
        flow, next_one = ins.flow_control, ins.ip + ins.len
        if flow == FLOW.CONDITIONAL_BRANCH:
            following.append([next_one, ins.near_branch_target])
        elif flow == FLOW.UNCONDITIONAL_BRANCH:
            following.append([ins.near_branch_target])
        elif flow == FLOW.INDIRECT_BRANCH:
            following.append(sorted(set(tables[ins.ip])) if ins.ip in tables else [None])
        else:
            following.append([] if flow == FLOW.RETURN else [next_one])
    return following


def live_flags(code, following):
    """For each instruction, the flags that someone may read after it. The others are not computed, which is most of
    them. Calls and returns end their life: no function receives or gives back anything in the flags."""
    everything = frozenset(FLAGS)
    index = {ins.ip: k for k, ins in enumerate(code)}
    after, reads, writes = [frozenset()] * len(code), [], []
    for ins in code:
        reads.append(flag_names(ins.rflags_read))
        writes.append(frozenset() if order.may_do_nothing(ins) else flag_names(ins.rflags_modified))
    before = [frozenset()] * len(code)
    changed = True
    while changed:
        changed = False
        for k in range(len(code) - 1, -1, -1):
            out = frozenset().union(*(before[index[a]] if a in index else everything for a in following[k]))
            if code[k].flow_control in CALLS:
                out = frozenset()
            into = reads[k] | (out - writes[k])
            if out != after[k] or into != before[k]:
                after[k], before[k], changed = out, into, True
    return after
