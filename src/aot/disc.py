"""Stage a validated XDVDFS file tree without writing to the original disc."""
import ntpath
from pathlib import PureWindowsPath
import shutil


def component(text):
    reserved = (ntpath.isreserved(text) if hasattr(ntpath, "isreserved")
                else PureWindowsPath(text).is_reserved())
    if (not text or text in (".", "..") or text.endswith((" ", ".")) or reserved
            or any(ord(c) < 32 or c in '<>:"/\\|?*' for c in text)):
        raise ValueError("invalid disc file name")
    return text


def unpack(source, target):
    from tools.xiso.xdvdfs import Xiso

    target.mkdir()
    with Xiso(str(source)) as disc:
        extent = source.stat().st_size - disc.base
        if extent <= 0 or extent % 2048:
            raise ValueError("incomplete XDVDFS sector")
        entries = {}
        required = 0
        for parent, entry in disc.walk():
            parts = [component(x) for x in parent.split("/")] if parent else []
            path = target.joinpath(*parts, component(entry.name))
            if path in entries or not path.is_relative_to(target):
                raise ValueError("duplicate or unsafe disc entry")
            entries[path] = entry
            if not entry.is_dir:
                if entry.sector * 2048 + entry.size > extent:
                    raise ValueError("file exceeds disc size")
                required += entry.size
        if required > source.stat().st_size or required > shutil.disk_usage(target).free:
            raise ValueError("invalid or oversized disc contents")
        for path, entry in entries.items():
            if entry.is_dir:
                path.mkdir(parents=True, exist_ok=True)
            else:
                disc.extract(entry, str(path))
    image = next((p for p in entries if p.parent == target and p.name.lower() == "default.xbe"), None)
    if image is None or not image.is_file():
        raise ValueError("disc lacks a root executable")
    return image, extent // 2048

def modules(entry, files, selected):
    # No title database. A disc may hand off to any other root executable.
    # System software also keeps its own modules in folders beside the entry.
    nested = entry.lower() != "default.xbe"
    catalog = {path.lower(): path for path in files
               if (nested or "/" not in path) and path.lower().endswith(".xbe")
               and path.lower() != entry.lower()}
    if not selected:
        return sorted(catalog.values())
    names = dict.fromkeys("/".join(component(x) for x in item.split("/")).lower()
                          for item in selected)
    if not names.keys() <= catalog.keys():
        raise ValueError("unknown secondary executable")
    return [catalog[key] for key in names]
