"""Offline completion of direct and observed indirect edges for x86 XBEs."""
import json
import re

# Match the subtraction and wraparound comparisons in the D3D fence wait
# and outstanding-swap loop. The device slot and all fields are operands.
WAIT = re.compile(
    rb"\x8b\x3d(.{4})\x0f\x84....\x8b\x87(.{4})\x8b\x08\x8b\x47(.)"
    rb"\x8b\xd0\x2b\xd1\x8b\xc8\x2b\xce\x3b\xca\x0f\x83", re.S)
SWAP = re.compile(
    rb"\x8b\x35(.{4})\x6a\x02\xe8....\x8b\x86(.{4})\x8b\x8e(.{4})"
    rb"\x2b\xc8\x83\xf9\x02\x72", re.S)


def bindings(binary, sections):
    matches = set()
    for section in sections:
        if section["name"] != "D3D" or not section["executable"]:
            continue
        start = int(section["raw_addr"], 0)
        code = binary[start:start + section["raw_size"]]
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
    if (device % 4 or len(set(fields)) != 4 or fields[0] >= 128
            or any(x % 4 or x >= 65536 for x in fields)):
        raise ValueError("invalid device fields")
    return (device, *fields)


def kernel_source(source):
    # Partition2\ names the root of the mounted system volume. Only the
    # bare device is a raw image. Preserve all other partition rules.
    anchor = "    rest = xbox_path + len + 1;"
    if source.count(anchor) != 1:
        raise ValueError("unexpected SDK partition resolver")
    return source.replace(anchor, anchor + "\n" +
                          r"    if (digit == '2' && (*rest == '\\' || *rest == '/')) return 0;")


def present_source(source, window):
    size = re.search(r"s_fb_width = (\d+), s_fb_height = (\d+);", window)
    if not size:
        raise ValueError("unknown framebuffer dimensions")
    # A resolve can change the render target before FLIP. Keep the scale
    # with the completed surface, alongside its saved offset and pitch.
    edits = [
        ("drawn_w, drawn_h, drawn_bpp;", "drawn_w, drawn_h, drawn_bpp, drawn_scale_y;"),
        ("s_gpu.drawn_bpp = surface_bpp();",
         "s_gpu.drawn_bpp = surface_bpp();\n"
         "    s_gpu.drawn_scale_y = s_gpu.aa_sy > 1.5f ? 2 : 1;\n"
         "    if (s_gpu.clip_w == 2 * DISPLAY_WIDTH && s_gpu.clip_h == 2 * DISPLAY_HEIGHT &&\n"
         "        !s_gpu.clip_x && !s_gpu.clip_y && s_gpu.drawn_bpp == 4 &&\n"
         "        s_gpu.pitch == s_gpu.clip_w * s_gpu.drawn_bpp) s_gpu.drawn_scale_y = 2;"),
        ("xbox_FramebufferWindowSetAA(s_gpu.aa_sy > 1.5f ? 2 : 1);\n"
         "                xbox_FramebufferWindowPresent",
         "xbox_FramebufferWindowSetAA(s_gpu.drawn_offset ? s_gpu.drawn_scale_y\n"
         "                    : (s_gpu.aa_sy > 1.5f ? 2 : 1));\n"
         "                xbox_FramebufferWindowPresent"),
    ]
    for old, new in edits:
        if source.count(old) != 1:
            raise ValueError("unexpected SDK presentation code")
        source = source.replace(old, new)
    return source.replace("DISPLAY_WIDTH", size[1]).replace("DISPLAY_HEIGHT", size[2])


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


def generate(work, sdk, entries):
    image = work / "source.xbe"
    binary = image.read_bytes()
    metadata = json.loads((work / "metadata.json").read_text(encoding="utf8"))
    sections = metadata["sections"]
    values = (int(metadata["entry_point"], 0), *bindings(binary, sections))
    names = "AOT_ENTRY DEVICE SUBMITTED FENCE_PTR SWAP_POSTED SWAP_DONE".split()
    write_if_changed(work / "layout.h", "".join(
        f"#define {k} {v}u\n" for k, v in zip(names, values)))
    source = (sdk / "src/kernel/kernel_path.c").read_text(encoding="utf8")
    write_if_changed(work / "kernel_path.c", kernel_source(source))
    gpu = (sdk / "src/kernel/nv2a_pb_exec.c").read_text(encoding="utf8")
    window = (sdk / "src/video/fb_present.c").read_text(encoding="utf8")
    write_if_changed(work / "nv2a_pb_exec.c", present_source(gpu, window))
    missing = work / "gen/recomp_stubs_unresolved.c"
    stubs = strict_stubs(missing.read_text(encoding="utf8")) if missing.exists() else ""
    write_if_changed(work / "missing.c", stubs)
    write_if_changed(work / "observed.c", translate(work, image, binary, sections, entries))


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

    pending, extra = set(entries), set()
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
