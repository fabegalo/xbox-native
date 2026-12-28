# NVIDIA MCPX AC'97 bus master. Translate stores addressed relative to a
# channel control register at compile time. The index is still guest data.
import re

CONTROL = 0xFEC0010B
STORE = re.compile(r"^(\s*)MEM8\(((?:e[a-z]{2} \+ )?(-?(?:0x[\dA-Fa-f]+|\d+)))\) = ([^;\n]+);", re.M)
DECL = "extern void native_ac97_write(unsigned int, unsigned char);\n"


def lower_audio(source):
    def replace(match):
        address = int(match[3], 0) & 0xFFFFFFFF
        if not (CONTROL <= address < CONTROL + 128 and (address - CONTROL) % 16 == 0):
            return match[0]
        return f"{match[1]}native_ac97_write({match[2]}, {match[4]});"
    result = STORE.sub(replace, source)
    if source != result and DECL not in result:
        result = DECL + result
    return result


def lower_units(directory):
    # The translator prints signed displacements in decimal and absolute
    # addresses in hex. Only rewrite files containing controller stores.
    candidates = re.compile(rb"MEM8\((?:e[a-z]{2} \+ )?(?:-20971|4273996|0x[Ff][Ee][Cc]001)")
    for unit in directory.glob("recomp_*.c"):
        raw = unit.read_bytes()
        if not candidates.search(raw):
            continue
        text = raw.decode("utf8")
        lowered = lower_audio(text)
        if lowered != text:
            unit.write_bytes(lowered.encode("utf8"))
