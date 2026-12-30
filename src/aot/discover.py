"""Offline completion of direct and observed indirect edges for x86 XBEs."""
import json
import re

from bridge import bridge_source, link_source, mount_source
from callbacks import recover

# Match the subtraction and wraparound comparisons in the D3D fence wait
# and outstanding-swap loop. The device slot and all fields are operands.
WAIT = re.compile(
    rb"\x8b\x3d(.{4})\x0f\x84....\x8b\x87(.{4})\x8b\x08\x8b\x47(.)"
    rb"\x8b\xd0\x2b\xd1\x8b\xc8\x2b\xce\x3b\xca\x0f\x83", re.S)
SWAP = re.compile(
    rb"\x8b\x35(.{4})\x6a\x02\xe8....\x8b\x86(.{4})\x8b\x8e(.{4})"
    rb"\x2b\xc8\x83\xf9\x02\x72", re.S)


# Later D3D libraries use a memory semaphore directly. The comparison
# subtracts the completed value from the submit serial, modulo 2**32.
SEMAPHORE_WAIT = re.compile(
    rb"\x56\x8b\x35(.{4})(?:\x57\x8b\xf8)?\x8b\x46(.)\x8b\x08"
    rb"\x8b\x46(.)\x8b\xd0\x2b\xd1(?:\x57\x8b\x7c\x24\x0c)?"
    rb"\x8b\xc8\x2b\xcf\x3b\xca\x0f\x83....\x3b\xf8\x75\x07\x6a\x00\xe8", re.S)


def bindings(binary, sections):
    matches = set()
    for section in sections:
        if section["name"] != "D3D" or not section["executable"]:
            continue
        start = int(section["raw_addr"], 0)
        code = binary[start:start + section["raw_size"]]
        for wait in SEMAPHORE_WAIT.finditer(code):
            slot, pointer, serial = wait.groups()
            # Confirm the same field feeds BACK_END_WRITE_SEMAPHORE_RELEASE.
            issue = code[max(0, wait.start() - 1024):wait.start()]
            if re.search(rb"\x8b\x7e" + re.escape(serial) +
                         rb".{0,72}\x70\x1d\x04\x00\x89\x78[\x04\x0c]", issue, re.S):
                matches.add((int.from_bytes(slot, "little"), serial[0], pointer[0], 0, 0))
        swaps = list(SWAP.finditer(code))
        for wait in WAIT.finditer(code):
            slot, ptr, val = wait.groups()
            reload_fields = b"\x8b\x97" + ptr + b"\x8b\x7f" + val
            if reload_fields not in code[wait.end():wait.end() + 256]:
                continue
            for swap in swaps:
                if swap[1] == slot:
                    matches.add(tuple(int.from_bytes(v, "little")
                                      for v in (slot, val, ptr, swap[3], swap[2])))
    if len(matches) != 1:
        raise ValueError("unsupported or ambiguous Direct3D synchronization layout")
    device, *fields = matches.pop()
    if not any(s["writable"] and 0 <= device - int(s["virtual_addr"], 0)
               <= s["virtual_size"] - 4 for s in sections):
        raise ValueError("invalid device pointer slot")
    active = fields if any(fields[2:]) else fields[:2]
    if (device % 4 or len(set(active)) != len(active) or fields[0] >= 128
            or any(not x or x % 4 or x >= 65536 for x in active)):
        raise ValueError("invalid device fields")
    return (device, *fields)


def frame_counter(binary, sections, device):
    # GetDisplayFieldStatus copies the completed swap count to output[1],
    # then tests the interlace flags and current field from the same device.
    pattern = re.compile(rb"\xa1" + re.escape(device.to_bytes(4, "little")) +
                         rb"\x8b\x90(....)\x8b\x4c\x24\x04\x89\x51\x04"
                         rb"\xf7\x80(....)\x00\x00\x20\x01\x74\x15\x56\x8b\xb0(....)", re.S)
    offsets = set()
    for section in sections:
        if section["name"] != "D3D" or not section["executable"]:
            continue
        start = int(section["raw_addr"], 0)
        for match in pattern.finditer(binary[start:start + section["raw_size"]]):
            count, flags, field = (int.from_bytes(v, "little") for v in match.groups())
            if count % 4 or not 12 < count < 65520 or (flags, field) != (count - 12, count + 16):
                raise ValueError("invalid display field layout")
            offsets.add(count)
    if len(offsets) > 1:
        raise ValueError("ambiguous display field layout")
    return next(iter(offsets), 0)


def complete_frames(binary, sections, rows):
    """Recover a split frame only when it decodes exactly up to the next entry."""
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32, CS_GRP_CALL, CS_GRP_JUMP, CS_GRP_RET
    from capstone.x86 import X86_OP_IMM

    cs = Cs(CS_ARCH_X86, CS_MODE_32)
    cs.detail = True
    known = {int(row["start"], 0) for row in rows}
    changed = 0
    for row, alias, following in zip(rows, rows[1:], rows[2:]):
        # A speculative call target can land inside an instruction. Keep its
        # independent dispatch entry, but don't let it cut off the outer frame.
        if (not row["has_prologue"] or alias["detection_method"] != "call_target"
                or alias["called_by"]):
            continue
        start, middle, limit = (int(r["start"], 0) for r in (row, alias, following))
        end = int(row["end"], 0)
        if not start < middle < end < limit <= start + 65536:
            continue
        for section in sections:
            base = int(section["virtual_addr"], 0)
            if section["executable"] and base <= start and limit <= base + section["raw_size"]:
                offset = int(section["raw_addr"], 0) - base
                break
        else:
            continue
        code = binary[offset + start:offset + limit]
        if not code.startswith((b"\x55\x8b\xec", b"\x55\x89\xe5")):
            continue
        ins = list(cs.disasm(code, start))
        if (len(ins) < 4 or ins[-2].mnemonic != "leave" or ins[-1].mnemonic != "ret"
                or ins[-1].address + ins[-1].size != limit
                or not any(i.address < middle < i.address + i.size == end for i in ins)):
            continue
        # Require known callees and local branches to instruction boundaries.
        targets = {i.address for i in ins[:-1]}
        for i in ins[:-1]:
            if i.group(CS_GRP_RET) or i.mnemonic in ("int3", "ud2", "jmp"):
                break
            if i.group(CS_GRP_CALL) or i.group(CS_GRP_JUMP):
                valid = known if i.group(CS_GRP_CALL) else targets
                if i.operands[0].type != X86_OP_IMM or i.operands[0].imm not in valid:
                    break
        else:
            row.update(end=following["start"], size=limit - start, num_instructions=len(ins))
            changed += 1
    return changed


def kernel_source(source):
    # Partition2\ names the root of the mounted system volume. Only the
    # bare device is a raw image. Preserve all other partition rules.
    anchor = "    rest = xbox_path + len + 1;"
    if source.count(anchor) != 1:
        raise ValueError("unexpected SDK partition resolver")
    return source.replace(anchor, anchor + "\n" +
                          r"    if (digit == '2' && (*rest == '\\' || *rest == '/')) return 0;")


def window_source(source):
    # Discovery uses a real swap chain. Only interactive sessions show it.
    style = " | WS_VISIBLE,"
    if source.count(style) != 2:
        raise ValueError("unexpected SDK window creation")
    return source.replace(style, ' | (getenv("RECOMP_FB_WINDOW") ? WS_VISIBLE : 0),')


def sample_source(source):
    # Convert coordinates exactly once, before host render scaling. The
    # texture pitch and resolve coordinates already describe physical samples.
    edits = [
        ('#include "nv2a_backend_common.h"', '#include "nv2a_backend_common.h"\n#include "sample_grid.h"'),
        ("UINT w = g->clip_x + g->clip_w, h = g->clip_y + g->clip_h;",
         "UINT w = (g->clip_x + g->clip_w) * sample_columns(g->format);\n"
         "    UINT h = (g->clip_y + g->clip_h) * sample_rows(g->format);"),
        ("nv2a_vp_consts_fill(v, format, rt->w, rt->h, rt->pad, vc);",
         "nv2a_vp_consts_fill(v, format, rt->w, rt->h, rt->pad, vc);\n"
         "    vc->c[0] *= sample_columns(format);\n"
         "    vc->c[1] *= sample_rows(format);"),
    ]
    for op, box in (("draw", "cb"), ("clear", "b")):
        edits.append((f"nv2a_{op}_box(g, rt->w, rt->h, {box})",
                      f"sample_box(g->format, {box}, nv2a_{op}_box(g, rt->w / sample_columns(g->format), "
                      f"rt->h / sample_rows(g->format), {box}))"))
    for anchor, replacement in edits:
        if source.count(anchor) != 1:
            raise ValueError("unexpected SDK sample grid")
        source = source.replace(anchor, replacement)
    return source


def video_source(backend, bridge):
    # The SDK shows the hardware video overlay only in its GDI window, behind
    # a register trap this host does not install. See video_overlay.h.
    edits = [
        ("static void present_blit(RenderTarget *rt, int filter, unsigned overscan, int internal)\n{",
         "static void native_video_place(const RenderTarget *rt, struct nv2a_rect r,\n"
         "                               struct nv2a_crop c, UINT cw, UINT ch);\n"
         "static void present_blit(RenderTarget *rt, int filter, unsigned overscan, int internal)\n{"),
        ("#ifdef XBOXRECOMP_ENHANCE\n    s_ovl_place = r;\n#endif\n",
         "    native_video_place(rt, r, c, cw, ch);\n"),
        ("static void d3d11_flip(uint32_t surface_offset, uint32_t pitch)\n{",
         '#include "video_overlay.h"\n\n'
         "static void d3d11_flip(uint32_t surface_offset, uint32_t pitch)\n{"),
        # Its geometry is the scaling blit's, never that of the raw copies.
        ("int blit = !stock && (eo->overscan", "int blit = native_video_shown() || !stock && (eo->overscan"),
        ("    s_presents++;\n    dump_frame();", "    s_presents++;\n    native_video_flip();\n    dump_frame();"),
        ("static void d3d11_on_poll(void)\n{", "static void d3d11_on_poll(void)\n{\n    native_video_idle();"),
    ]
    for anchor, replacement in edits:
        if backend.count(anchor) != 1:
            raise ValueError("unexpected SDK presentation")
        backend = backend.replace(anchor, replacement)
    clock = "    InterlockedIncrement(&g_vblank_total);\n"
    if bridge.count(clock) != 1:
        raise ValueError("unexpected SDK vblank clock")
    return backend, bridge.replace(clock, "    extern void native_video_vblank(void);\n"
                                          "    native_video_vblank();\n" + clock)


def strict_stubs(source):
    result = re.sub(
        r"void (\w+)\(void\) \{ RECOMP_STUB_HIT\((0x[\dA-Fa-f]+u)\); .*?\}",
        r'void \1(void) { recomp_unimpl("unresolved AOT target", \2); }', source)
    if "g_esp +=" in result or "RECOMP_STUB_HIT(0x" in result:
        raise ValueError("unexpected unresolved stub")
    return result


def write_if_changed(path, text):
    if not path.exists() or path.read_text(encoding="utf8") != text:
        path.write_text(text, encoding="utf8", newline="\n")


def memory_source(memory):
    edits = [
        # Concurrent streams can each own a worker. Keep the defensive limit
        # and allocate on demand from the same bounded guest heap.
        ("#define XBOX_MAX_THREAD_STACKS  32", "#define XBOX_MAX_THREAD_STACKS  64"),
        # A title far ahead of the GPU sleeps until a software method wakes it.
        # The SDK delivers method 5, the number of later XDKs. Direct3D 3948
        # and older push 0x310 instead, to a handler with the same protocol.
        ("!nv2a_gr_notify_wanted(param, g_gr_notify_mask)",
         "(param != 0x310u && !nv2a_gr_notify_wanted(param, g_gr_notify_mask))"),
    ]
    for anchor, replacement in edits:
        if memory.count(anchor) != 1:
            raise ValueError("unexpected SDK memory layout")
        memory = memory.replace(anchor, replacement)
    return memory


def generate(work, sdk, entries):
    image = work / "source.xbe"
    binary = image.read_bytes()
    metadata = json.loads((work / "metadata.json").read_text(encoding="utf8"))
    sections = metadata["sections"]
    values = (int(metadata["entry_point"], 0), *bindings(binary, sections))
    values += (frame_counter(binary, sections, values[1]),)
    names = "AOT_ENTRY DEVICE SUBMITTED FENCE_PTR SWAP_POSTED SWAP_DONE FRAME_COUNTER".split()
    write_if_changed(work / "layout.h", "".join(
        f"#define {k} {v}u\n" for k, v in zip(names, values)))
    source = (sdk / "src/kernel/kernel_path.c").read_text(encoding="utf8")

    memory = (sdk / "src/kernel/xbox_memory_layout.c").read_text(encoding="utf8")
    write_if_changed(work / "xbox_memory_layout.c", memory_source(memory))
    hal = (sdk / "src/kernel/kernel_hal.c").read_text(encoding="utf8")
    path, hal = mount_source(kernel_source(source), hal)
    write_if_changed(work / "kernel_path.c", path)
    links = (sdk / "src/kernel/kernel_io.c").read_text(encoding="utf8")
    write_if_changed(work / "kernel_io.c", link_source(links))
    gate = "int xbox_IrqlBlocksInterrupts(void)\n{"
    if hal.count(gate) != 1:
        raise ValueError("unexpected SDK interrupt gate")
    write_if_changed(work / "kernel_hal.c", hal.replace(gate, gate + """
    extern volatile LONG xbox_native_masked_threads;
    if (InterlockedCompareExchange(&xbox_native_masked_threads, 0, 0)) return 1;"""))
    bridge = (sdk / "src/kernel/kernel_bridge.c").read_text(encoding="utf8")
    window = (sdk / "src/d3d/d3d11_host_win32.c").read_text(encoding="utf8")
    write_if_changed(work / "d3d11_host_win32.c", window_source(window))
    backend = (sdk / "src/d3d/nv2a_pb_d3d11.c").read_text(encoding="utf8")
    backend, bridge = video_source(sample_source(backend), bridge_source(bridge))
    write_if_changed(work / "nv2a_pb_d3d11.c", backend)
    write_if_changed(work / "kernel_bridge.c", bridge)
    missing = work / "gen/recomp_stubs_unresolved.c"
    stubs = strict_stubs(missing.read_text(encoding="utf8")) if missing.exists() else ""
    observed = translate(work, image, binary, sections, entries)
    # A recovered tail jump can have a direct call stub as well as a
    # dispatch entry. Remove the stub only after successful translation.
    definitions = set(re.findall(r"^void (sub_[0-9A-F]+)\(void\)\s*\{", observed, re.M))
    stubs = re.sub(r"^void (sub_[0-9A-F]+)\(void\) \{ recomp_unimpl\(.*$",
                   lambda m: "" if m[1] in definitions else m[0], stubs, flags=re.M)
    from audio_mmio import lower_audio
    observed = lower_audio(observed)
    write_if_changed(work / "missing.c", stubs)
    write_if_changed(work / "observed.c", observed)


def translate(work, image, binary, sections, entries):
    from capstone import Cs, CS_ARCH_X86, CS_MODE_32, CS_GRP_RET, CS_GRP_JUMP, CS_GRP_CALL
    from capstone.x86 import X86_OP_IMM
    from tools.recomp import config
    from tools.recomp.translator import FunctionTranslator, load_label_db

    config.configure_from_xbe(str(image))
    dispatch = (work / "gen/recomp_dispatch.c").read_text(encoding="utf8")
    known = {int(i, 16) for i in re.findall(r"\{\s*0x([0-9a-f]+)u,", dispatch, re.I)}
    if not known or known.intersection(entries):
        raise ValueError("inconsistent dispatch table")
    rows = json.loads((work / "meta/functions.json").read_text(encoding="utf8"))
    db = {int(row["start"], 0): dict(row, end=int(row["end"], 0)) for row in rows}
    labels = load_label_db(str(work / "meta/labels.json"))
    cs = Cs(CS_ARCH_X86, CS_MODE_32)
    cs.detail = True

    def body(entry):
        for section in sections:
            base = int(section["virtual_addr"], 0)
            limit = base + section["raw_size"]
            if section["executable"] and base <= entry < limit:
                break
        else:
            raise ValueError(f"target outside executable section {entry:x}")
        offset = int(section["raw_addr"], 0) - base
        pending, seen, calls = [entry], set(), set()
        end = entry
        while pending:
            pc = pending.pop()
            while pc not in seen and pc not in known:
                if len(seen) >= 8192 or not entry <= pc < min(limit, entry + 65536):
                    raise ValueError(f"invalid edge {entry:x} -> {pc:x}")
                seen.add(pc)
                chunk = binary[offset + pc:offset + min(pc + 15, limit)]
                ins = next(cs.disasm(chunk, pc, count=1), None)
                if not ins:
                    raise ValueError(f"bad decode {pc:x}")
                pc += ins.size
                end = max(end, pc)
                if ins.group(CS_GRP_RET) or ins.mnemonic in ("int3", "ud2"):
                    break
                if ins.group(CS_GRP_CALL) or ins.group(CS_GRP_JUMP):
                    if ins.operands[0].type == X86_OP_IMM:
                        dst = ins.operands[0].imm & 0xffffffff
                        if ins.group(CS_GRP_CALL) or not entry <= dst < limit:
                            calls.add(dst)
                        else:
                            pending.append(dst)
                    if ins.mnemonic == "jmp":
                        break
        db[entry] = dict(start=hex(entry), _addr=entry, end=end, name=f"sub_{entry:08X}",
                         size=end-entry, section=section["name"])
        return calls

    pending = set(entries) | recover(binary, sections, known, cs.disasm)
    extra = set()
    while pending:
        start = pending.pop()
        extra.add(start)
        if len(extra) > 1024:
            raise ValueError("excessive indirect closure")
        pending.update(body(start) - known - extra)
    translator = FunctionTranslator(binary, db, labels)
    targets = sorted(extra)
    output = ['#define RECOMP_GENERATED_CODE', '#include "recomp_funcs.h"', '#include <math.h>']
    output.extend(f"void sub_{va:08X}(void);" for va in targets)
    for va in targets:
        code = translator.translate_function(va, db[va])
        if not code:
            raise ValueError(f"translation failed for {va:x}")
        output.append(code)
    output.append("recomp_func_t lookup_observed(uint32_t addr) {\n switch(addr){")
    output.extend(f" case 0x{va:08X}u: return sub_{va:08X};" for va in targets)
    output.append(" default: return NULL;\n }\n}\n")
    return "\n".join(output)
