"""Pinned Qt 6 for the desktop launcher (Windows x64).

  qt.py kit               install the kit in .local/qt/msvc2022_64 and print its path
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

VERSION = "6.8.3"
QT = Path(__file__).resolve().parents[2] / ".local/qt"
KIT = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_683/qt6_683"
SOURCES = f"https://download.qt.io/archive/qt/6.8/{VERSION}/submodules"
KIT_ARCHIVES = {
    "qtbase": ("qt.qt6.683.win64_msvc2022_64/6.8.3-0-202503201308qtbase-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z",
        "41688269fac0565db956c66d9eecae777d16197e0c02cd81b88640c1f5d73d3f"),
    "qtdeclarative": ("qt.qt6.683.win64_msvc2022_64/6.8.3-0-202503201308qtdeclarative-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z",
        "c2f9f481bf6e8fb004530f20b820fbc77d4ee6dcca24d1ea1d1863d99c5dabf1"),
    "qtsvg": ("qt.qt6.683.win64_msvc2022_64/6.8.3-0-202503201308qtsvg-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z",
        "48d1d798894cbf8696a0010fcfdeafea652b35159c56ea2060ee85ce3d0048f7"),
    "qtimageformats": ("qt.qt6.683.addons.qtimageformats.win64_msvc2022_64/6.8.3-0-202503201308qtimageformats-Windows-Windows_11_23H2-MSVC2022-Windows-Windows_11_23H2-X86_64.7z",
        "55f4d6aeb3270da0d3f88318e704aadf73dbd4c64b6dd17811cc5988062a5cd0"),
}
SOURCE_ARCHIVES = {
    "qtbase": "56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80",
    "qtdeclarative": "1f03a2b8f5588b4face7da87926e9b2c1372b3a32157c52df07a75067a9db1af",
    "qtsvg": "35eb516460f00f264eb504baa253432384351cf23fb9980a5857190e8deef438",
    "qtimageformats": "049bfb99845e4801672aca07c3c4fc4c140f932a3a33faa899419579e33ef1c8",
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


def kit():
    prefix = QT / "msvc2022_64"
    if (prefix / "lib/cmake/Qt6/Qt6Config.cmake").is_file():
        return prefix
    # LZMA 7z archives: the tar of Windows Server 2022 lacks that codec, 7-Zip reads them everywhere.
    sevenzip = shutil.which("7z")
    if not sevenzip:
        raise SystemExit("7-Zip (7z) is required on PATH to extract Qt")
    extracted = QT / "msvc2022_64.extract"
    shutil.rmtree(extracted, ignore_errors=True)
    extracted.mkdir(parents=True)
    for name, digest in KIT_ARCHIVES.values():
        subprocess.run([sevenzip, "x", "-y", "-bso0", "-bsp0", f"-o{extracted}", fetch(f"{KIT}/{name}", digest)],
                       check=True, timeout=900)
    if not (extracted / "lib/cmake/Qt6/Qt6Config.cmake").is_file():
        raise ValueError("Unexpected Qt archive layout")
    shutil.rmtree(prefix, ignore_errors=True)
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
