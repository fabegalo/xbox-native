"""Package and exercise the installed Windows x64 files, outside the build."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess as sp
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

project = "xbox-native"
root = Path(".local/distribution").resolve()
out = Path(".local/artifacts").resolve()
out.mkdir(exist_ok=False)
version = os.environ["PROJECT_VERSION"]
archive = out / f"{project}-{version}-windows-x64.zip"
sdk = "tools/xboxrecomp-1e143c6ed4807d5e596b3e23a3d610f2e2e12584"
required = ["LICENSE", "README.md", "README.pt-BR.md", "msvcp140.dll", "vcruntime140.dll",
            project + ".exe", "xbox-launcher.exe", "Qt6Core.dll", "Qt6Quick.dll", "Qt6QuickControls2.dll", "Qt6Svg.dll",
            "Qt6Network.dll", "tls/qschannelbackend.dll", "imageformats/qjpeg.dll",
            "platforms/qwindows.dll", "platforms/qoffscreen.dll", "tools/licenses/Qt/SOURCES.txt",
            "tools/licenses/Qt/qtbase/LGPL-3.0-only.txt", "python/python.exe", "python/LICENSE.txt", "python/python314.zip", "aot/portable.py",
            "tools/ninja.exe", "tools/llvm/bin/clang-cl.exe", "tools/cmake/bin/cmake.exe",
            "aot/bootstrap_cmake.py", "tools/cmake/share/cmake-4.5/Modules/CMake.cmake",
            "tools/licenses/cmake/LICENSE.rst", "tools/licenses/cmake/cmcppdap/NOTICE",
            "tools/licenses/cmake/cmrapidhash/LICENSE",
            "tools/licenses/Clang.txt", "tools/licenses/LLVM.txt", "tools/licenses/Ninja.txt",
            "tools/licenses/Capstone.txt", f"{sdk}/NOTICE", f"{sdk}/LICENSE"]
for item in required:
    if not (root / item).is_file() or not (root / item).stat().st_size:
        raise ValueError(f"Missing file: {item}")


def digest(file):
    with file.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


files = {}
for file in sorted(root.rglob("*")):
    name = file.relative_to(root).as_posix()
    if file.is_symlink() or file.is_junction():
        raise ValueError(name)
    if not file.is_file():
        continue
    if file.suffix.lower() in {".xbe", ".xvd", ".xvc", ".iso", ".pdb", ".pyc", ".rom", ".dmp"}:
        raise ValueError(name)
    if file.suffix.lower() in {".exe", ".dll", ".pyd"}:
        with file.open("rb") as f:
            assert f.read(2) == b"MZ", name
            f.seek(60)
            f.seek(struct.unpack("<I", f.read(4))[0])
            assert f.read(6) == b"PE\0\0\x64\x86", name
    files[name] = digest(file)
manifest = {"project": project, "version": version, "target": "windows-x64",
            "commit": os.environ["GITHUB_SHA"], "ref": os.environ["GITHUB_REF"],
            "run": os.environ["GITHUB_RUN_ID"], "sha256": files}
with ZipFile(archive, "x", ZIP_DEFLATED, compresslevel=5) as z:
    for name in files:
        z.write(root / name, name)
    z.writestr("package.json", json.dumps(manifest, indent=2))
with tempfile.TemporaryDirectory(prefix="Native clean ") as new:
    dest = Path(new) / "Console x64"
    with ZipFile(archive) as z:
        z.extractall(dest)
    assert json.loads((dest / "package.json").read_text()) == manifest
    assert {p.relative_to(dest).as_posix(): digest(p) for p in dest.rglob("*")
            if p.is_file() and p != dest / "package.json"} == files
    env = dict(os.environ, PYTHONHOME="missing", PYTHONPATH="missing",
               PATH=os.path.join(os.environ["SystemRoot"], "System32"),
               XONE_NATIVE_HOME=str(Path(new) / "profile"))

    def invoke(name, *args, stdin=""):
        result = sp.run([dest / name, *args], cwd=new, env=env, timeout=120,
                        input=stdin.encode(), stdout=sp.PIPE, stderr=sp.STDOUT)
        if result.returncode:
            raise RuntimeError((name, result.returncode, result.stdout[-2000:]))
        return result.stdout.decode("utf-8", "replace")

    assert invoke(project + ".exe", "--version").strip() == version
    assert "Native AOT tools ready" in invoke(project + ".exe", "check")
    # The interface, its Qt runtime and the tools beside it, without a display.
    env["XBOX_LAUNCHER_HOME"] = str(Path(new) / "launcher")
    launcher = sp.run([dest / "xbox-launcher.exe", "--self-test"], cwd=new, timeout=180, stdout=sp.PIPE, stderr=sp.STDOUT,
                      env=dict(env, QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software",
                               QT_QPA_FONTDIR=os.path.join(os.environ["SystemRoot"], "Fonts")))
    if launcher.returncode or b"self-test: ok" not in launcher.stdout:
        raise RuntimeError(("xbox-launcher", launcher.returncode, launcher.stdout[-2000:]))
    # Exercise the shipped modules and decoder outside the source checkout.
    contracts = Path(new) / "aot.py"
    contracts.write_bytes(Path("tests/aot.py").read_bytes())
    invoke("python/python.exe", "-I", "-B", contracts)
    # Some SDK subprojects reference files only when generating the build.
    # Configure the real target without shipping or executing guest content.
    invoke("python/python.exe", "-I", "-B", "-c", """
from pathlib import Path
import portable, prepare, subprocess
if not portable.development_environment():
    raise RuntimeError("Missing CI build tools")
portable.configure()
work = Path.cwd() / "AOT probe"
(work / "gen").mkdir(parents=True)
for name in ("missing", "observed", "kernel_bridge", "xbox_memory_layout",
             "kernel_hal", "kernel_path", "kernel_io", "d3d11_host_win32", "nv2a_pb_d3d11"):
    (work / (name + ".c")).touch()
subprocess.run([portable.CMAKE, *prepare.configure(portable.SDK, work)], check=True)
""")
    cmds = 'init "empty folder"\nexit\n'
    assert "Library ready" in invoke(project + ".exe", stdin=cmds)
    assert (Path(new) / "empty folder/games").is_dir()
    assert (Path(new) / "empty folder/bios").is_dir()
    assert "XBE_OR_ISO" in invoke(project + ".exe", "prepare", "--help")
(archive.parent / (archive.name + ".sha256")).write_text(digest(archive) + "  " + archive.name + "\n")
print(f"Verified {archive.name}, {len(files)} files")
