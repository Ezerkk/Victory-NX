# SPDX-License-Identifier: GPL-2.0-or-later
"""Finds the functions of an image and translates them.

Adapted from scripts/add_missing_functions.py and scripts/add_cluster_auto.py of OlympusPort, by KaueSantosOFC.
"""
import bisect
import collections
import re
import struct

from iced_x86 import Decoder, FlowControl, Mnemonic, OpKind, RflagsBits

import ehframe
import jumptables
import order
import registers
from instructions import FLAGS, HANDLERS, IMMEDIATES, STOPS, Translator, shift, rotate, rotate_carry, double_shift, string

PT_SCE_DYNLIBDATA, PT_SCE_RELRO = 0x61000000, 0x61000010
FLOW = FlowControl
GOTO = re.compile(r"goto L_([0-9a-f]+);")
CONTINUES = {FLOW.NEXT, FLOW.CONDITIONAL_BRANCH, FLOW.CALL, FLOW.INDIRECT_CALL, FLOW.INTERRUPT}
CALLS = {FLOW.CALL, FLOW.INDIRECT_CALL}
RFLAGS = {"cf": RflagsBits.CF, "pf": RflagsBits.PF, "zf": RflagsBits.ZF, "sf": RflagsBits.SF, "of": RflagsBits.OF}


class Image:
    """A program in memory: rva 0 is the start of `data`."""

    def __init__(self, data, code, functions):
        self.data = data            # bytes, as loaded
        self.code = code            # [(start, end)] that can run
        self.functions = functions  # {start: size}, from the unwind tables
        self.constants = []         # [(start, end)] that nobody can write
        self.relocations = {}       # {place: rva written there, plus the address of the image}
        self.symbols = {}           # {name: rva}

    def executable(self, rva):
        return any(start <= rva < end for start, end in self.code)

    def constant(self, rva):
        return any(start <= rva < end for start, end in self.constants)

    @classmethod
    def from_elf(cls, file, only_code=False):
        """`only_code`: to look at the instructions, without relocations nor symbols."""
        if file[:5] != b"\x7fELF\x02":
            raise ValueError("não é um ELF de 64 bits")
        headers, = struct.unpack_from("<Q", file, 0x20)
        count, = struct.unpack_from("<H", file, 0x38)
        segments = [struct.unpack_from("<IIQQQQQQ", file, headers + i * 56) for i in range(count)]
        if any(s[0] == PT_SCE_DYNLIBDATA for s in segments) and not only_code:
            raise ValueError("executável no formato do PS4: as relocações e os imports dele ainda não são lidos; "
                             "use --check para só conferir as instruções")
        loads = [s for s in segments if s[0] in (1, PT_SCE_RELRO)]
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
                name, _, _, section, value, _ = struct.unpack_from("<IBBHQQ", data, entries[DT_SYMTAB] + i * 24)
                start = entries[DT_STRTAB] + name
                if section:
                    self.symbols[data[start:data.index(b"\0", start)].decode()] = value


class Program:
    def __init__(self, image):
        self.image = image
        self.translator = Translator()
        self.functions = {}  # start: instructions, in address order
        self.barriers = collections.Counter()
        self._starts = sorted(image.functions)
        # Functions without unwind information are known by who calls them or keeps their address
        work = list(image.functions) + [a for a in image.symbols.values() if image.executable(a)]
        work += [a for a in image.relocations.values() if image.executable(a) and not self._inside_known(a)]
        while work:
            start = work.pop()
            if start in self.functions or not image.executable(start):
                continue
            if start not in image.functions:
                bisect.insort(self._starts, start)
            self.functions[start], targets = self._decode(start)
            work += targets
        self.translator.functions = set(self.functions)

    def _inside_known(self, address):
        i = bisect.bisect_right(self._starts, address) - 1
        return i >= 0 and self._starts[i] != address and address < self._starts[i] + self.image.functions.get(self._starts[i], 0)

    def _end(self, start):
        if start in self.image.functions:
            return start + self.image.functions[start]
        i = bisect.bisect_right(self._starts, start)
        return min([end for begin, end in self.image.code if begin <= start < end] + self._starts[i:i + 1])

    def _decode(self, start):
        """Follows the code from the first instruction: what is between functions, or data, is never read."""
        end, data = self._end(start), self.image.data
        found, targets, work = {}, [], [start]
        while work:
            ip = work.pop()
            while ip not in found and start <= ip < end:
                ins = next(iter(Decoder(64, data[ip:ip + 15], ip=ip)), None)
                if ins is None or ins.is_invalid:
                    break
                found[ip] = ins
                flow = ins.flow_control
                if flow == FLOW.CALL:
                    targets.append(ins.near_branch_target)
                elif flow in (FLOW.CONDITIONAL_BRANCH, FLOW.UNCONDITIONAL_BRANCH):
                    target = ins.near_branch_target
                    (work if start <= target < end else targets).append(target)
                elif flow == FLOW.INDIRECT_BRANCH:
                    before = [found[k] for k in sorted(found) if k < ip]
                    table = jumptables.detect(data, before, ins, start, end)
                    if table:
                        self.translator.jump_tables[ip] = table[0]
                        work += table[0]
                if flow not in CONTINUES or ins.mnemonic in STOPS:
                    break
                ip += ins.len
        return [found[k] for k in sorted(found)], targets

    def translate(self, start):
        """The C function f_<rva>."""
        t, code = self.translator, self.functions[start]
        t.inside = {ins.ip for ins in code}
        t.calls = [ins.ip for ins in code if ins.flow_control in CALLS]
        following = successors(code, t.jump_tables)
        live = live_flags(code, following)
        plan = order.plan(code, following, self.image.constant, start)
        self.barriers.update(barrier for barrier, _ in plan if barrier)
        self.barriers["leituras ordenadas"] += sum(how == order.ITSELF for _, how in plan)
        bodies, index = [], {ins.ip: k for k, ins in enumerate(code)}
        for k, ins in enumerate(code):
            body = t.translate(ins, live[k])
            barrier, how = plan[k]
            if how:
                body = order.order_load(body, how)
            if barrier:
                body.insert(0, f"X64_ORDER_{barrier}();")
            next_one = ins.ip + ins.len
            if ins.flow_control in CONTINUES and ins.mnemonic not in STOPS and (k + 1 == len(code) or code[k + 1].ip != next_one):
                # The next one in memory is not the next one here: bytes read in two ways, or the end after a call
                # that does not return
                body.append(f"goto L_{next_one:x};" if next_one in t.inside else t.go(next_one))
            bodies.append(body)
        following = [[index[a] for a in targets if a in index] for targets in following]
        labels = {index[a]: f"L_{a:x}" for a in {int(a, 16) for body in bodies for a in GOTO.findall("\n".join(body))}}
        if code and code[0].ip != start:
            labels[index[start]] = f"L_{start:x}"
            bodies.insert(0, [f"goto L_{start:x};"])
            following = [[index[start] + 1], *([k + 1 for k in targets] for targets in following)]
            labels = {k + 1: label for k, label in labels.items()}
        return registers.function(f"f_{start:x}", bodies, following, labels)


def flag_names(bits):
    return frozenset(name for name, bit in RFLAGS.items() if bits & bit)


def may_keep_flags(ins):
    """Shifts by CL and repeated comparisons leave the flags alone when the count is 0."""
    handler = HANDLERS.get(ins.mnemonic)
    if handler is string:
        return ins.has_rep_prefix or ins.has_repne_prefix
    return handler in (shift, rotate, rotate_carry, double_shift) and ins.op_kind(ins.op_count - 1) not in IMMEDIATES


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
        writes.append(frozenset() if may_keep_flags(ins) else flag_names(ins.rflags_modified))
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
