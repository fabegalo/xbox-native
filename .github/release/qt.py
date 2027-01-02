"""Pinned Qt 6 for the desktop launcher (Windows x64).

  qt.py kit               install the kit in .local/qt/<version>/msvc2022_64 and print its path
  qt.py licenses <dest>   write the license texts, attributions and source offer of the shipped Qt

Every archive comes from download.qt.io and is checked against its SHA-256 before use.
"""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import urllib.request

VERSION = "6.12.1"
QT = Path(__file__).resolve().parents[2] / ".local/qt"
KIT = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64"
SOURCES = f"https://download.qt.io/archive/qt/6.12/{VERSION}/submodules"
KIT_ARCHIVES = {
    "qtbase": ("qt.qt6.6121.win64_msvc2022_64/6.12.1-0-202611180427qtbase-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z",
        "7e96dac9569f350c4e328be9f4a53ed18175ebfeec3e997cdd16832582ceb71e"),
    "qtdeclarative": ("qt.qt6.6121.win64_msvc2022_64/6.12.1-0-202611180427qtdeclarative-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z",
        "00e0c3b59893fdb19379a50d695a795ba0264c5038c99b6f291f5b42752ebbe1"),
    "qtsvg": ("qt.qt6.6121.win64_msvc2022_64/6.12.1-0-202611180427qtsvg-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z",
        "a45551f4e5876ad1b2cd8d969967f78f5040f3c31cf9991892a3da130b8ee739"),
    "qtimageformats": ("qt.qt6.6121.addons.qtimageformats.win64_msvc2022_64/6.12.1-0-202611180427qtimageformats-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z",
        "5f757033000aba6f7e60b0886333c2baf8fd81b94be0f4d7bd48e4732b094612"),
}
SOURCE_ARCHIVES = {
    "qtbase": "cd837bb9fd631e20439a04eaa0c2f252f19ad92fdf5adf10229d0fbc2fab2d53",
    "qtdeclarative": "91853e52d7ba958bfd85ea46b5efcf4a3b28b02e7bcd0e7c97a7b797ed6d1ecc",
    "qtsvg": "6a7157a9a0556a129ae6582c7fbe57a0d6c0b83083cfcbd38d5d4a93b30c46e1",
    "qtimageformats": "20a40732228cf0734c5b2335d4a816c1cab97dcdcc6d13073c0b1065e1c6c608",
}


def fetch(url, digest):
    """One pinned archive, downloaded once and verified every time."""
    path = QT / "downloads" / url.rsplit("/", 1)[1]

    def matches(file):
        if not file.is_file():
            return False
        with file.open("rb") as stream:
            return hashlib.file_digest(stream, "sha256").hexdigest() == digest

    if not matches(path):
        path.parent.mkdir(parents=True, exist_ok=True)
        partial = path.with_name(path.name + ".part")
        with urllib.request.urlopen(url, timeout=120) as response, partial.open("wb") as stream:
            shutil.copyfileobj(response, stream, 1 << 20)
        if not matches(partial):
            partial.unlink()
            raise ValueError(f"Incorrect archive digest: {path.name}")
        partial.replace(path)
    return path


def check_kit(prefix):
    config = prefix / "lib/cmake/Qt6/Qt6ConfigVersionImpl.cmake"
    if not config.is_file() or f'set(PACKAGE_VERSION "{VERSION}")' not in config.read_text():
        raise ValueError(f"Expected Qt {VERSION} in {prefix}")
    for file in ("lib/cmake/Qt6/Qt6Config.cmake", "bin/Qt6Quick.dll", "bin/Qt6Svg.dll", "plugins/imageformats/qwebp.dll"):
        if not (prefix / file).is_file():
            raise ValueError(f"Incomplete Qt kit: missing {file}")


def kit():
    prefix = QT / VERSION / "msvc2022_64"
    if prefix.exists():
        check_kit(prefix)
        return prefix
    # LZMA 7z archives: the tar of Windows Server 2022 lacks that codec, 7-Zip reads them everywhere.
    sevenzip = shutil.which("7z")
    if not sevenzip:
        raise SystemExit("7-Zip (7z) is required on PATH to extract Qt")
    extracted = prefix.with_suffix(".extract")
    shutil.rmtree(extracted, ignore_errors=True)
    extracted.mkdir(parents=True)
    for name, digest in KIT_ARCHIVES.values():
        subprocess.run([sevenzip, "x", "-y", "-bso0", "-bsp0", f"-o{extracted}", fetch(f"{KIT}/{name}", digest)],
                       check=True, timeout=900)
    check_kit(extracted)
    extracted.replace(prefix)
    return prefix


def licenses(dest):
    offer = [f"Qt {VERSION} is used under the LGPL-3.0, dynamically linked and replaceable.",
             "Complete corresponding sources, with the SHA-256 verified when this package was built:", ""]
    for module, digest in SOURCE_ARCHIVES.items():
        url = f"{SOURCES}/{module}-everywhere-src-{VERSION}.tar.xz"
        target = dest / module
        target.mkdir(parents=True)
        attributions = []
        with tarfile.open(fetch(url, digest)) as archive:
            for item in archive:
                parts = Path(item.name).parts[1:]
                if not item.isfile() or not parts or ".." in parts:
                    continue
                if len(parts) == 2 and parts[0] == "LICENSES":
                    (target / parts[1]).write_bytes(archive.extractfile(item).read())
                elif parts[-1] == "qt_attribution.json":
                    attributions.append(f"== {'/'.join(parts)} ==\n" + archive.extractfile(item).read().decode("utf-8"))
        if attributions:
            (target / "ATTRIBUTIONS.txt").write_text("\n".join(sorted(attributions)), encoding="utf-8", newline="\n")
        offer.append(f"{url}\n  sha256 {digest}")
    (dest / "SOURCES.txt").write_text("\n".join(offer) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    if sys.argv[1:] == ["kit"]:
        print(kit().as_posix())
    elif len(sys.argv) == 3 and sys.argv[1] == "licenses":
        licenses(Path(sys.argv[2]))
    else:
        raise SystemExit(__doc__)
