"""Checked launch-page handoff between already translated local XBEs."""
from pathlib import Path
import subprocess as sp
import tempfile

from disc import component


def requested(page, images, system=None):
    if len(page) != 4096:
        raise ValueError("incomplete launch page")
    field = page[8:528]
    if b"\0" not in field:
        raise ValueError("unterminated launch path")
    path = field.split(b"\0", 1)[0].decode("ascii").replace(";", "\\").replace("/", "\\")
    if system and path.lower() == ("\\Device\\Harddisk0\\Partition2\\" + system).lower():
        return system
    prefix = "\\Device\\CdRom0\\"
    if not path.lower().startswith(prefix.lower()):
        raise ValueError("unsupported launch device")
    key = "/".join(component(x) for x in path[len(prefix):].split("\\")).lower()
    if key == system or key not in images:
        raise ValueError(f"no prepared module for {key}")
    return key


def launch(bundle, images, entry, env, system=None):
    with tempfile.TemporaryDirectory(dir=bundle / "state") as folder:
        output = Path(folder) / "out"
        previous = Path(folder) / "in"
        env["XBOX_NATIVE_OUT"] = str(output)
        while True:
            exe, source = images[entry]
            env["XBOX_NATIVE_SOURCE"] = str(source)
            if entry == system:
                env["XBOX_NATIVE_IMAGE"] = "\\Device\\Harddisk0\\Partition2\\" + entry
            else:
                env["XBOX_NATIVE_IMAGE"] = "\\Device\\CdRom0\\" + entry.replace("/", "\\")
            status = sp.call([str(exe)], cwd=bundle, env=env)
            if status or not output.exists():
                return status
            entry = requested(output.read_bytes(), images, system)
            output.replace(previous)
            env["XBOX_NATIVE_IN"] = str(previous)
