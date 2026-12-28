"""Offline recovery of omitted callbacks in XBE method and dispatch tables."""
from bisect import bisect_right
from collections import Counter
import re
import struct


def recover(binary, sections, known, disassemble):
    text = [s for s in sections if s["name"] == ".text" and s["executable"]]
    if len(text) != 1:
        return set()
    section = text[0]
    base = int(section["virtual_addr"], 0)
    raw = int(section["raw_addr"], 0)
    code = binary[raw:raw + section["raw_size"]]
    end = base + len(code)
    result = set()

    def instructions(addr, count):
        offset = addr - base
        return [i.mnemonic for i in disassemble(code[offset:offset + 80], addr, count=count)]

    def leaf(addr):
        # Short straight-line methods returning a constant or x87 result.
        for name in instructions(addr, 6):
            if name == "ret":
                return True
            if name not in ("mov", "xor", "or", "and", "fstp", "fld1", "fldz"):
                break
        return False

    def numeric_handlers(row):
        # Some CRTs pack math dispatch records on two-byte boundaries.
        # Require a known handler and four nearby, distinct x87 entries.
        if (not known.intersection(row) or len(set(row)) != 4 or
                min(row) < base or max(row) >= end or max(row) - min(row) >= 4096):
            return
        for addr in row:
            ops = instructions(addr, 5)
            if not any(op.startswith("f") for op in ops):
                return
        result.update(set(row) - known)

    for section in sections:
        if section["name"] not in (".data", ".rdata"):
            continue
        start = int(section["raw_addr"], 0)
        data = memoryview(binary)[start:start + section["raw_size"]]
        previous = current = None
        for (following,) in struct.iter_unpack("<I", data[:len(data) // 4 * 4]):
            if (previous in known and following in known and current not in known
                    and base <= current < end and leaf(current)):
                result.add(current)
            previous, current = current, following

        if section["name"] == ".data":
            for pos in range(0, len(data) - 3, 2):
                if struct.unpack_from("<I", data, pos)[0] in known:
                    for first in range(pos - 12, pos + 1, 4):
                        if 0 <= first <= len(data) - 16:
                            numeric_handlers(struct.unpack_from("<4I", data, first))
    result.update(initialized_thunks(code, base, sections, known, disassemble))
    result.update(returned_methods(code, base, known, disassemble))
    return result


def returned_methods(code, base, known, disassemble):
    """A selector can return sibling callbacks directly instead of using a table."""
    starts = sorted(a for a in known if base <= a < base + len(code))
    # Consecutive mov eax, imm32 / ret arms. Check reachability from a known
    # selector and require a common argument load with an identified sibling.
    for match in re.finditer(rb"(?:\xb8.{4}\xc3){2,}", code, re.S):
        arms = range(match.start(), match.end(), 6)
        values = {struct.unpack_from("<I", code, pos + 1)[0] for pos in arms}
        if not values.intersection(known) or values <= known:
            continue
        index = bisect_right(starts, base + match.start()) - 1
        if index < 0 or base + match.start() - starts[index] > 64:
            continue
        from capstone.x86 import X86_OP_IMM
        pc = starts[index]
        reachable = {pc}
        for ins in disassemble(code[pc-base:match.start()], pc):
            if ins.address not in reachable or ins.mnemonic in ("jmp", "ret", "int3"):
                break
            if ins.mnemonic.startswith("j") and ins.operands[0].type == X86_OP_IMM:
                reachable.add(ins.operands[0].imm)
            reachable.add(ins.address + ins.size)
        if not all(base + pos in reachable for pos in arms):
            continue
        for addr in values - known:
            offset = addr - base
            if offset < 2 or offset + 4 > len(code) or code[offset-2:offset] != b"\xcc\xcc":
                continue
            first = next(disassemble(code[offset:offset+15], addr, count=1), None)
            if (first and first.mnemonic == "mov" and first.size >= 4
                    and any(base <= other < base + len(code) and
                            code.startswith(first.bytes, other-base) for other in values & known)):
                yield addr


def initialized_thunks(code, base, sections, known, disassemble):
    """Recover repeated tail thunks in a table of known handlers."""
    writable = [(int(s["virtual_addr"], 0), s["virtual_size"])
                for s in sections if s.get("writable")]
    if not writable:
        return
    from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_OP_REG

    starts = sorted(a for a in known if base <= a < base + len(code))
    seen = set()
    # Filter on mov [absolute], immediate, then decode from a verified entry.
    for m in re.finditer(rb"\xc7\x05", code):
        pos = m.start()
        if pos + 10 > len(code) or struct.unpack_from("<I", code, pos + 6)[0] not in known:
            continue
        index = bisect_right(starts, base + pos) - 1
        if index < 0 or index in seen:
            continue
        seen.add(index)
        start = starts[index]
        end = min(start + 1024, starts[index + 1] if index + 1 < len(starts) else base + len(code))
        regs, stores = {}, {}
        for ins in disassemble(code[start-base:end-base], start):
            if ins.mnemonic == "ret":
                break
            if ins.mnemonic != "mov":
                regs.clear()
                stores.clear()
                continue
            dst, src = ins.operands
            value = src.imm & 0xffffffff if src.type == X86_OP_IMM else (
                regs.get(src.reg) if src.type == X86_OP_REG else None)
            if dst.type == X86_OP_REG and dst.size == 4:
                regs[dst.reg] = value
            elif (dst.type == X86_OP_MEM and dst.size == 4 and
                  not (dst.mem.base or dst.mem.index or dst.mem.segment)):
                stores[dst.mem.disp & 0xffffffff] = value
            else:
                regs.clear()
                stores.clear()
        else:
            continue
        counts = Counter(stores.values())
        for slot, addr in stores.items():
            if (addr is None or addr in known or not base + 2 <= addr < base + len(code)
                    or stores.get(slot - 4) not in known
                    or not any(stores.get(slot + gap) in known for gap in (4, 8))
                    or counts[addr] < 2 or slot % 4
                    or not any(lo <= slot - 4 and slot + 12 <= lo + n for lo, n in writable)):
                continue
            offset = addr - base
            if code[offset-2:offset] != b"\xcc\xcc":
                continue
            for op in disassemble(code[offset:offset+64], addr, count=12):
                if op.mnemonic == "jmp" and op.operands[0].type == X86_OP_IMM and op.operands[0].imm in known:
                    yield addr
                if op.mnemonic not in ("mov", "xor", "and", "or", "add", "sub"):
                    break
