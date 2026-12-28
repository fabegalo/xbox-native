"""Windows x64 developer entry point for trusted local XBEs and XDVDFS media."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import time

from disc import component, modules, unpack
from handoff import launch
from discover import complete_frames, generate

ROOT = Path(__file__).resolve().parent
SDK_REV = "e71693bb389e604cefd2f39dc35cc18b1a8ff5c2"
HOST = "xbox-aot.exe"
CONTRACT = ("prepare.py", "disc.py", "bridge.py", "handoff.py", "discover.py", "host.c", "settings.c", "audio_mmio.py", "callbacks.py", "CMakeLists.txt", "color.inc", "raster.h", "raster.c")


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def tree(root):
    files = {}
    for path in root.rglob("*"):
        if path.is_symlink() or path.is_junction():
            raise ValueError("mounted content cannot contain links")
        if path.is_file():
            files[path.relative_to(root).as_posix()] = sha(path)
    return files


def settings(window):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "XBOX_NATIVE_"))}
    env.update(RECOMP_USB="1", RECOMP_PB_EXEC="1", RECOMP_UNIMPL_TRAP="1",
               RECOMP_VBLANK="1", RECOMP_AC97_READY="1", RECOMP_FLIP_PACING="1")
    if window:
        env["RECOMP_FB_WINDOW"] = "1"
    return env


def identities(bundle):
    return {
        "sdk": SDK_REV,
        "sources": {name: sha(ROOT / name) for name in CONTRACT},
        "host": sha(bundle / HOST),
        "image": sha(bundle / "source.xbe"),
        "media": tree(bundle / "media"),
        "modules": tree(bundle / "modules"),
        "sectors": int((bundle / "sectors").read_text()) if (bundle / "sectors").is_file() else 0,
    }


def verified(bundle):
    manifest = json.loads((bundle / "receipt.json").read_text())
    if manifest["identity"] != identities(bundle):
        raise ValueError("prepared host, media or runtime changed; prepare into a new directory")
    entry = manifest["entry"]
    images = catalog(bundle, entry, manifest["identity"])
    return entry.lower(), images, manifest["identity"]["sectors"]


def run(bundle, disc=None, gpu=False):
    entry, images, sectors = verified(bundle)
    env = settings(True)
    if gpu:
        env["XBOX_NATIVE_D3D11"] = "1"
    system = None if entry == "default.xbe" else entry
    if disc:
        first, modules, sectors = verified(disc)
        if not system or first != "default.xbe" or system in modules:
            raise ValueError("mount a prepared disc on a system session")
        images.update(modules)
        env["XBOX_NATIVE_DISC"] = str(disc / "media")
    elif not system:
        env["XBOX_NATIVE_DISC"] = str(bundle / "media")
    if sectors:
        env["XBOX_NATIVE_SECTORS"] = str(sectors)
    return launch(bundle, images, entry, env, system)


def catalog(bundle, entry, identity):
    if identity["media"].get(component(entry)) != identity["image"]:
        raise ValueError("entry image does not match media")
    images = {entry.lower(): (bundle / HOST, bundle / "source.xbe")}
    for path, digest in identity["media"].items():
        if not path.lower().endswith(".xbe") or path == entry:
            continue
        if digest + "/" + HOST in identity["modules"]:
            if path.lower() in images:
                raise ValueError("ambiguous executable name")
            images[path.lower()] = (bundle / "modules" / digest / HOST, bundle / "media" / path)
    return images


def observe(exe, session, log, seconds, source=None, name=None):
    # Only a failed dispatch can request more code. Never compile
    # or resume within the guest process. A timeout is not a boot verdict.
    env = settings(False)
    env["RECOMP_MUTE"] = "1"
    if source:
        env["XBOX_NATIVE_SOURCE"] = str(source)
        env["XBOX_NATIVE_IMAGE"] = name
        if name.startswith(r"\Device\CdRom0"):
            env["XBOX_NATIVE_DISC"] = str(session / "media")
            if (session / "sectors").exists():
                env["XBOX_NATIVE_SECTORS"] = (session / "sectors").read_text()
    with log.open("wb") as stream, sp.Popen(
        [str(exe)], cwd=session, env=env, stdout=stream, stderr=sp.STDOUT
    ) as child:
        deadline = time.monotonic() + seconds
        try:
            while child.poll() is None:
                if log.stat().st_size > 8 * 1024 * 1024:
                    raise RuntimeError("probe output exceeded limit")
                if time.monotonic() >= deadline:
                    return None
                time.sleep(0.1)
        finally:
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=10)
    if child.returncode == 0:
        return None
    markers = {33: b"missing indirect branch", 32: b"unsupported unresolved AOT target at"}
    marker = markers.get(child.returncode)
    match = marker and re.search(rb"^" + marker + rb" ([0-9A-F]{8})\r?$", log.read_bytes(), re.M)
    if not match:
        raise RuntimeError(f"guest exited {child.returncode}; see {log}")
    return int(match[1], 16)


def toolchain(sdk):
    def git(*args):
        return sp.check_output(["git", "-C", sdk, *args], text=True).strip()

    installed = ROOT.parent / "tools" / ("xboxrecomp-" + SDK_REV)
    if sdk == installed:
        # Hash of the 456 installed source files selected from the locked SDK archive.
        actual = hashlib.sha256(json.dumps(tree(sdk), sort_keys=True).encode()).hexdigest()
        if actual != "490b863bb9391c5d6baff77c2aa9b5a7c6192349ae10616c8d1594f5576f820d":
            raise ValueError("installed xboxrecomp sources changed")
    elif git("rev-parse", "HEAD") != SDK_REV or git("status", "--porcelain"):
        raise ValueError(f"use a clean xboxrecomp checkout at {SDK_REV}")
    import capstone
    if capstone.__version__ != "5.0.6":
        raise ValueError("capstone 5.0.6 required")
    sys.path.insert(0, str(sdk))
    os.environ["PYTHONPATH"] = os.pathsep.join([str(sdk), str(Path(capstone.__file__).parents[1])])
    os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
    os.environ["PYTHONUTF8"] = "1"


def configure(sdk, work):
    private = ROOT.parents[1] / ".local/toolchains"

    def resolve_tool(name, folder):
        candidate = private / folder / name
        if candidate.is_file():
            return candidate
        available = shutil.which(name)
        if not available:
            raise FileNotFoundError(f"{name} missing; install {folder} or add it to PATH")
        return Path(available).resolve()

    if sdk == ROOT.parent / "tools" / ("xboxrecomp-" + SDK_REV):
        clang = sdk.parent / "llvm/bin/clang-cl.exe"
        ninja = sdk.parent / "ninja.exe"
    else:
        clang = resolve_tool("clang-cl.exe", "llvm-23.1.7/bin")
        ninja = resolve_tool("ninja.exe", "ninja-1.13.2")
    return ["-S", ROOT, "-B", work / "build", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_C_COMPILER:FILEPATH={clang}", f"-DCMAKE_MAKE_PROGRAM:FILEPATH={ninja}",
            f"-DSDK:PATH={sdk}", f"-DWORK:PATH={work}"]


def compile_xbe(args, sdk, work, bundle, name):
    prefix = ("\\Device\\CdRom0\\" if (bundle / "media/default.xbe").exists()
              else "\\Device\\Harddisk0\\Partition2\\")
    guest_path = prefix + name.replace("/", "\\")
    if len(guest_path.encode("ascii")) >= 64:
        raise ValueError("guest image path exceeds the runtime limit")

    def stage(name, *command):
        print(name, flush=True)
        log = work / (name + ".log")
        with log.open("wb") as stream:
            result = sp.run(command, cwd=work, stdout=stream, stderr=sp.STDOUT, timeout=3600)
        if result.returncode:
            raise RuntimeError(f"{name} failed; see {log}")

    python = (sys.executable, "-B", "-m")
    stage("parse", *python, "tools.xbe_parser", "source.xbe", "--json", "metadata.json")
    stage("analyze", *python, "tools.disasm", "source.xbe", "--analysis-json", "metadata.json",
          "-o", "meta")
    functions = work / "meta/functions.json"
    rows = json.loads(functions.read_text(encoding="utf8"))
    sections = json.loads((work / "metadata.json").read_text(encoding="utf8"))["sections"]
    if complete_frames((work / "source.xbe").read_bytes(), sections, rows):
        functions.write_text(json.dumps(rows, indent=2), encoding="utf8")
    stage("translate", *python, "tools.recomp", "source.xbe", "--disasm-dir", "meta",
          "-o", "lift", "--all", "--split", "80", "--gen-dir", "gen")

    from audio_mmio import lower_units
    lower_units(work / "gen")
    entries = set()
    exe = work / "build" / HOST
    for iteration in range(17):
        generate(work, sdk, entries)
        if not iteration:
            stage("configure", args.cmake, *configure(sdk, work))
        stage("compile", args.cmake, "--build", "build", "--config", "Release",
              "--target", "xbox-aot", "--parallel", "4")
        target = observe(exe, bundle, work / "probe.log", args.seconds,
                         work / "source.xbe", guest_path)
        if target is None:
            break
        if target in entries:
            raise RuntimeError("dispatch made no progress")
        print(f"observed target {target:08X}", flush=True)
        entries.add(target)
    else:
        raise RuntimeError("discovery budget exceeded")
    return exe, sorted(entries)


def prepare(args, setup=None):
    sdk = args.sdk.resolve(strict=True)
    toolchain(sdk)
    image = args.xbe.resolve(strict=True)
    work = args.output.resolve()
    is_disc = image.suffix.lower() == ".iso"
    if not is_disc and (image.suffix.lower() != ".xbe" or work.is_relative_to(image.parent)):
        raise ValueError("select an ISO or an XBE with output outside its media folder")
    digest = sp.check_output([args.cli.resolve(strict=True), "identify", image], text=True).strip()
    if not re.fullmatch("[0-9a-f]{64}", digest):
        raise ValueError("invalid XBE identity")
    if work.exists():
        raise FileExistsError(work)
    if setup:
        setup()
    work.mkdir(parents=True, exist_ok=False)
    bundle = work / "session"
    bundle.mkdir()
    (bundle / "state").mkdir()
    if is_disc:
        image, sectors = unpack(image, bundle / "media")
        (bundle / "sectors").write_text(str(sectors))
        media = tree(bundle / "media")
    else:
        media = tree(image.parent)
        shutil.copytree(image.parent, bundle / "media")
    shutil.copyfile(image, work / "source.xbe")
    shutil.copyfile(work / "source.xbe", bundle / "source.xbe")
    if (sha(work / "source.xbe") != digest or sha(bundle / "source.xbe") != digest
            or media[image.name] != digest or (not is_disc and tree(bundle / "media") != media)):
        raise ValueError("media changed during preparation")

    exe, entries = compile_xbe(args, sdk, work, bundle, image.name)
    translated = {}
    for name in modules(image.name, media, args.module):
        key = media[name]
        if key in translated:
            continue
        folder = work / "modules" / key
        folder.mkdir(parents=True)
        shutil.copyfile(bundle / "media" / name, folder / "source.xbe")
        child, translated[key] = compile_xbe(args, sdk, folder, bundle, name)
        target = bundle / "modules" / key
        target.mkdir(parents=True)
        shutil.copyfile(child, target / HOST)
    shutil.copyfile(exe, bundle / HOST)
    identity = identities(bundle)
    if identity["image"] != digest or identity["media"] != media:
        raise ValueError("probe modified original media copy")
    cache = work / "build/CMakeCache.txt"
    compiler = re.search(r"^CMAKE_C_COMPILER:[^=]+=(.+)$", cache.read_text(), re.M)
    if not compiler:
        raise ValueError("compiler missing from the build cache")
    receipt = {"compiler_id": "Clang 23.1.7", "identity": identity, "observed": entries,
               "entry": image.name, "secondary": translated,
               "capstone": "5.0.6", "python": sys.version,
               "compiler": sha(Path(compiler[1])), "configuration": sha(cache)}
    (bundle / "receipt.json").write_text(json.dumps(receipt, indent=2))
    print(f"Prepared {bundle}. Check boot with the run command.")
    return 0


def main(setup=None, installed=None):
    parser = argparse.ArgumentParser(prog="xbox-native" if installed else None, description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    prep = commands.add_parser("prepare", help="compile and execute bounded discovery probes")
    prep.add_argument("xbe", type=Path, metavar="XBE_OR_ISO")
    prep.add_argument("output", type=Path)
    if installed:
        prep.set_defaults(**installed)
    else:
        prep.add_argument("--sdk", type=Path, required=True)
        prep.add_argument("--cli", type=Path, required=True)
        prep.add_argument("--cmake", default="cmake")
    prep.add_argument("--module", action="append", default=[], help="select a root XBE instead of preparing all secondary modules")
    prep.add_argument("--seconds", type=int, choices=range(5, 61), metavar="5..60", default=18)
    play = commands.add_parser("run", help="verify and launch a prepared session")
    play.add_argument("session", type=Path)
    play.add_argument("--disc", type=Path, help="verified disc session mounted at startup")
    play.add_argument("--d3d11", action="store_true", help="experimental NV2A hardware rasterization")
    args = parser.parse_args()
    if args.command == "run":
        return run(args.session.resolve(), args.disc.resolve() if args.disc else None, args.d3d11)
    return prepare(args, setup=setup)


if __name__ == "__main__":
    sys.exit(main())
