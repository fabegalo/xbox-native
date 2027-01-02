"""Windows x64 developer entry point for trusted local XBEs and XDVDFS media."""
import argparse
import hashlib
import importlib.metadata
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile
import time

from bootstrap_cmake import checked_cmake, ensure_cmake
from disc import component, modules, unpack
from handoff import DISC, SYSTEM, address, launch, requested
from discover import complete_frames, generate
from drive import Drive, requests

ROOT = Path(__file__).resolve().parent
SDK_REV = "1e143c6ed4807d5e596b3e23a3d610f2e2e12584"
CAPSTONE_VERSION = "5.0.9"
HOST = "xbox-aot.exe"
CONTRACT = ("prepare.py", "disc.py", "bridge.py", "handoff.py", "drive.py", "discover.py", "host.c",
            "settings.c", "audio_mmio.py", "callbacks.py", "sample_grid.h",
            "video_overlay.h", "CMakeLists.txt")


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
    # Keep guest threads on one CPU, with device workers scheduled separately.
    # Use the session's cache partition across quick reboots into another XBE.
    # No network adapter is emulated, so the console reports an unplugged cable.
    env.update(RECOMP_GUEST_CPUS="one", RECOMP_STORAGE_RAM_CACHE="0",
               RECOMP_USB="1", RECOMP_PB_EXEC="1", RECOMP_UNIMPL_TRAP="1",
               RECOMP_VBLANK="paced", RECOMP_TITLE_KEVENTS="1",
               RECOMP_PB_BACKEND="d3d11", RECOMP_AC97_READY="1", RECOMP_FLIP_PACING="1",
               RECOMP_ETH_LINK="0")
    if window:
        # The keys add to the first controller, or stand in for one.
        env.update(RECOMP_FB_WINDOW="1", RECOMP_KEYBOARD="1")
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
    device = volume(entry)
    return address(device, entry).lower(), images, manifest["identity"]["sectors"]


def run(bundle, disc=None):
    entry, images, sectors = verified(bundle)
    env = settings(True)
    system = entry if entry.startswith(SYSTEM.lower()) else None
    if not system:
        if disc:
            raise ValueError("mount a prepared disc on a system session")
        return launch(bundle, images, entry, env, disc=(images, bundle / "media", sectors))
    return launch(bundle, images, entry, env, system, disc=mounted(disc) if disc else None,
                  lines=requests(), load=mounted)


def mounted(session):
    first, images, sectors = verified(session.resolve())
    if not first.startswith(DISC.lower()):
        raise ValueError("this session is not a prepared disc")
    return images, session.resolve() / "media", sectors


def volume(entry):
    return DISC if entry.lower() == "default.xbe" else SYSTEM


def catalog(bundle, entry, identity):
    # Map lowercase console paths to the host, original image and exact path.
    device = volume(entry)
    if identity["media"].get(component(entry)) != identity["image"]:
        raise ValueError("entry image does not match media")
    name = address(device, entry)
    images = {name.lower(): (bundle / HOST, bundle / "source.xbe", name)}
    for path, digest in identity["media"].items():
        if not path.lower().endswith(".xbe") or path == entry:
            continue
        if digest + "/" + HOST in identity["modules"]:
            name = address(device, path)
            if name.lower() in images:
                raise ValueError("ambiguous executable name")
            images[name.lower()] = (bundle / "modules" / digest / HOST, bundle / "media" / path, name)
    return images


def observe(exe, session, log, seconds, source=None, name=None, *, page=None, output=None):
    # Only a failed dispatch can request more code. Never compile
    # or resume within the guest process. A timeout is not a boot verdict.
    env = settings(False)
    env["RECOMP_MUTE"] = "1"
    if page:
        env["XBOX_NATIVE_IN"] = str(page)
    if output:
        env["XBOX_NATIVE_OUT"] = str(output)
    if source:
        env["XBOX_NATIVE_SOURCE"] = str(source)
        env["XBOX_NATIVE_IMAGE"] = name
        drive = Drive(log.with_suffix(".drive"), env)
        if name.startswith(DISC):
            sectors = session / "sectors"
            drive.insert({}, session / "media", sectors.read_text() if sectors.exists() else 0)
    with log.open("wb") as stream, sp.Popen(
        [str(exe)], cwd=session, env=env, stdout=stream, stderr=sp.STDOUT
    ) as child:
        start = time.monotonic()
        deadline = start + seconds
        # An installer may still be populating Z: for the next executable.
        # Give it one bounded extension, only on multi-module disc boot.
        cache = session / "state/Cache"
        pending = bool(output)
        try:
            while child.poll() is None:
                if log.stat().st_size > 8 * 1024 * 1024:
                    raise RuntimeError("probe output exceeded limit")
                if time.monotonic() >= deadline:
                    if pending and any(p.is_file() for p in cache.rglob("*")):
                        print("Waiting for the disc loader to finish writing the cache", flush=True)
                        deadline = start + 180
                        pending = False
                        continue
                    return None
                time.sleep(0.1)
        finally:
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=60)
    if child.returncode == 0:
        return None
    markers = {33: b"missing indirect branch", 32: b"unsupported unresolved AOT target at"}
    marker = markers.get(child.returncode)
    match = marker and re.search(rb"^" + marker + rb" ([0-9A-F]{8})\r?$", log.read_bytes(), re.M)
    if not match:
        raise RuntimeError(f"guest exited {child.returncode}; see {log}")
    return int(match[1], 16)


def decoder_root():
    import capstone
    # The 5.0.9 Windows wheel still reports 5.0.7 in capstone.__version__.
    # Match the distribution and its actual import to reject shadowed modules.
    package = importlib.metadata.distribution("capstone")
    module = Path(capstone.__file__).resolve()
    if (package.version != CAPSTONE_VERSION
            or package.locate_file("capstone/__init__.py").resolve() != module):
        raise ValueError(f"capstone {CAPSTONE_VERSION} required")
    return module.parents[1]


def toolchain(sdk):
    def git(*args):
        return sp.check_output(["git", "-C", sdk, *args], text=True).strip()

    installed = ROOT.parent / "tools" / ("xboxrecomp-" + SDK_REV)
    if sdk == installed:
        # Verify the installed source subset and notices before importing any tools.
        actual = hashlib.sha256(json.dumps(tree(sdk), sort_keys=True).encode()).hexdigest()
        if actual != "567e83075f0f11d44af33706a81f56df3d4e2b46a3c2e987febe21c6aa1b86cd":
            raise ValueError("installed xboxrecomp sources changed")
    elif git("rev-parse", "HEAD") != SDK_REV or git("status", "--porcelain"):
        raise ValueError(f"use a clean xboxrecomp checkout at {SDK_REV}")
    decoder = decoder_root()
    sys.path.insert(0, str(sdk))
    os.environ["PYTHONPATH"] = os.pathsep.join([str(sdk), str(decoder)])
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


def stage(work, name, *command):
    print(name, flush=True)
    log = work / (name + ".log")
    with log.open("wb") as stream:
        result = sp.run(command, cwd=work, stdout=stream, stderr=sp.STDOUT, timeout=3600)
    if result.returncode:
        raise RuntimeError(f"{name} failed; see {log}")


def compile_xbe(args, sdk, work, bundle, name, *, page=None, output=None):
    python = (sys.executable, "-B", "-m")
    stage(work, "parse", *python, "tools.xbe_parser", "source.xbe", "--json", "metadata.json")
    stage(work, "analyze", *python, "tools.disasm", "source.xbe", "--analysis-json", "metadata.json",
          "-o", "meta")
    functions = work / "meta/functions.json"
    rows = json.loads(functions.read_text(encoding="utf8"))
    sections = json.loads((work / "metadata.json").read_text(encoding="utf8"))["sections"]
    if complete_frames((work / "source.xbe").read_bytes(), sections, rows):
        functions.write_text(json.dumps(rows, indent=2), encoding="utf8")
    stage(work, "translate", *python, "tools.recomp", "source.xbe", "--disasm-dir", "meta",
          "-o", "lift", "--all", "--split", "80", "--gen-dir", "gen")

    from audio_mmio import lower_units
    lower_units(work / "gen")
    return link_xbe(args, sdk, work, bundle, name, page=page, output=output)


def link_xbe(args, sdk, work, bundle, name, *, page=None, output=None):
    guest_path = address(DISC if (bundle / "media/default.xbe").exists() else SYSTEM, name)
    if len(guest_path.encode("ascii")) >= 64:
        raise ValueError("guest image path exceeds the runtime limit")
    entries = set()
    exe = work / "build" / HOST
    for iteration in range(17):
        generate(work, sdk, entries)
        if not iteration:
            stage(work, "configure", args.cmake, *configure(sdk, work))
        stage(work, "compile", args.cmake, "--build", "build", "--config", "Release",
              "--target", "xbox-aot", "--parallel", "4")
        if output:
            output.unlink(missing_ok=True)
        target = observe(exe, bundle, work / "probe.log", args.seconds,
                         work / "source.xbe", guest_path, page=page, output=output)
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
    # Installed packages supply the bundled executable. Only a developer checkout
    # without an explicit path may provision the official toolchain.
    args.cmake = checked_cmake(args.cmake, windows_x64=True) if args.cmake else ensure_cmake()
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

    secondary = modules(image.name, media, args.module)
    with tempfile.TemporaryDirectory(dir=work) as folder:
        # Only a disc loader hands off on its own. System modules open from menus.
        output = Path(folder) / "launch" if secondary and volume(image.name) == DISC else None
        exe, entries = compile_xbe(args, sdk, work, bundle, image.name, output=output)
        translated = compile_modules(args, sdk, work, bundle, media, secondary, output)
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
               "capstone": CAPSTONE_VERSION, "python": sys.version,
               "compiler": sha(Path(compiler[1])), "configuration": sha(cache)}
    (bundle / "receipt.json").write_text(json.dumps(receipt, indent=2))
    print(f"Prepared {bundle}. Check boot with the run command.")
    return 0


def compile_modules(args, sdk, work, bundle, media, secondary, output):
    first = None
    if output and output.is_file() and output.stat().st_size:
        known = {address(DISC, p).lower(): p for p in media if p.lower().endswith(".xbe")}
        first = known.get(requested(output.read_bytes(), known))
    translated = {}
    for name in secondary:
        key = media[name]
        if key in translated:
            continue
        folder = work / "modules" / key
        folder.mkdir(parents=True)
        shutil.copyfile(bundle / "media" / name, folder / "source.xbe")
        child, translated[key] = compile_xbe(args, sdk, folder, bundle, name,
                                            page=output if name == first else None)
        target = bundle / "modules" / key
        target.mkdir(parents=True)
        shutil.copyfile(child, target / HOST)
    return translated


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
        prep.add_argument("--cmake", type=Path, help="explicit path to the pinned Windows x64 Kitware binary")
    prep.add_argument("--module", action="append", default=[], help="select a secondary XBE instead of preparing all of them")
    prep.add_argument("--seconds", type=int, choices=range(5, 61), metavar="5..60", default=18,
                      help="probe duration (disc loaders writing cache may run for up to 180 s)")
    play = commands.add_parser("run", help="verify and launch a prepared session")
    play.add_argument("session", type=Path)
    play.add_argument("--disc", type=Path, help="verified disc session mounted at startup")
    # Older shortcuts requested the now-default renderer explicitly.
    play.add_argument("--d3d11", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.command == "run":
        return run(args.session.resolve(), args.disc.resolve() if args.disc else None)
    return prepare(args, setup=setup)


if __name__ == "__main__":
    sys.exit(main())
