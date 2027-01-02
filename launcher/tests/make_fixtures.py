"""Synthetic launcher test content: header-only XBEs, a minimal XDVDFS image, an extracted
game with a secondary executable and ROM-sized files. None of it is console software; it
only exercises identification."""
import json
import locale
import shutil
import struct
import sys
from pathlib import Path


def xbe(title, title_id, region=7, version=1):
    """One executable section after a 4 KiB header: what src/content/inspect.cpp requires."""
    base, headers = 0x10000, 0x1000
    data = bytearray(headers + 16)
    data[0:4] = b'XBEH'
    struct.pack_into('<IIII', data, 0x104, base, headers, headers * 2, 0x178)
    struct.pack_into('<III', data, 0x118, base + 0x178, 1, base + 0x400)   # certificate, sections
    struct.pack_into('<I', data, 0x178, 0x1D0)
    struct.pack_into('<I', data, 0x180, title_id)
    data[0x184:0x184 + 80] = title.encode('utf-16-le').ljust(80, b'\0')
    struct.pack_into('<I', data, 0x178 + 0xA0, region)
    struct.pack_into('<I', data, 0x178 + 0xAC, version)
    struct.pack_into('<IIIII', data, 0x400, 4, base + headers, 16, headers, 16)
    return bytes(data)


def xdvdfs(executable):
    """Volume descriptor at sector 32, a one-entry root directory and the executable."""
    sector = 2048
    data = bytearray(sector * 34)
    magic = b'MICROSOFT*XBOX*MEDIA'
    data[32 * sector:32 * sector + 20] = magic
    struct.pack_into('<II', data, 32 * sector + 20, 33, sector)
    data[33 * sector - 20:33 * sector] = magic
    name = b'default.xbe'
    entry = struct.pack('<HHIIBB', 0, 0, 34, len(executable), 0x20, len(name)) + name
    data[33 * sector:34 * sector] = entry.ljust(sector, b'\xff')
    padded = executable + bytes(-len(executable) % sector)
    return bytes(data) + padded


# A saved language other than the system's shows whether the window applies it at start.
def settings(root):
    language = 'en' if (locale.getlocale()[0] or '').lower().startswith(('pt', 'portuguese')) else 'pt-BR'
    (root / 'data').mkdir(parents=True)
    (root / 'data/settings.json').write_text(json.dumps({'schema': 1, 'language': language, 'downloadCovers': False}), encoding='utf-8')


if __name__ == '__main__':
    root = Path(sys.argv[1])
    shutil.rmtree(root, ignore_errors=True)
    settings(root)
    games, bios = root / 'content/games', root / 'content/bios'
    dashboard = bios / 'dashboards/1.0-test/C'
    extracted = games / 'Launcher Folder (Japan)'
    for folder in (extracted, dashboard):
        folder.mkdir(parents=True)
    (games / 'Launcher Disc (USA) (En,Fr).xiso.iso').write_bytes(xdvdfs(xbe('LAUNCHER DISC', 0x4E4C0001, 1)))
    (extracted / 'default.xbe').write_bytes(xbe('LAUNCHER FOLDER', 0x4E4C0002, 2))
    (extracted / 'loader.xbe').write_bytes(xbe('LAUNCHER LOADER', 0x4E4C0002, 2))
    (extracted / 'data.bin').write_bytes(bytes(512))  # game data, not a ROM: never listed
    (games / 'Broken.iso').write_bytes(bytes(777))
    (games / 'notes.txt').write_text('ignored by folder scans\n')
    (dashboard / 'xboxdash.xbe').write_bytes(xbe('Xbox Dashboard', 0xFFFE0000, 0x7FFFFFFF))
    (bios / 'boot.bin').write_bytes(bytes(512))
    (bios / 'other.bin').write_bytes(bytes(513))  # not a ROM size: ignored
    print('fixtures:', root / 'content')
