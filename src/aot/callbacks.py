"""Offline recovery of omitted callbacks in initialized XBE data."""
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
    return result
