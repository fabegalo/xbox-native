"""Windows x64 developer entry point for trusted, locally extracted XBEs."""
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

from discover import generate

ROOT = Path(__file__).resolve().parent
SDK_REV = "e71693bb389e604cefd2f39dc35cc18b1a8ff5c2"
HOST = "xbox-aot.exe"
CONTRACT = ("prepare.py", "discover.py", "host.c", "CMakeLists.txt")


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
    env = {k: v for k, v in os.environ.items() if not k.startswith("RECOMP_")}
    env.update(RECOMP_USB="1", RECOMP_PB_EXEC="1", RECOMP_UNIMPL_TRAP="1")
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
    }


def run(bundle):
    manifest = json.loads((bundle / "receipt.json").read_text())
    if manifest["identity"] != identities(bundle):
        raise ValueError("prepared host, media or runtime changed; prepare into a new directory")
    return sp.call([str(bundle / HOST)], cwd=bundle, env=settings(True))


def observe(exe, session, log, seconds):
    # Only a failed indirect dispatch can request more code. Never compile
    # or resume within the guest process. A timeout is not a boot verdict.
    env = settings(False)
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
    match = re.search(rb"^missing indirect branch ([0-9A-F]{8})\r?$", log.read_bytes(), re.M)
    if child.returncode != 33 or not match:
        raise RuntimeError(f"guest exited {child.returncode}; see {log}")
    return int(match[1], 16)


def toolchain(sdk):
    def git(*args):
        return sp.check_output(["git", "-C", sdk, *args], text=True).strip()

    if git("rev-parse", "HEAD") != SDK_REV or git("status", "--porcelain"):
        raise ValueError(f"use a clean xboxrecomp checkout at {SDK_REV}")
    import capstone
    if capstone.__version__ != "5.0.6":
        raise ValueError("capstone 5.0.6 required")
    sys.path.insert(0, str(sdk))
    os.environ["PYTHONPATH"] = os.pathsep.join([str(sdk), str(Path(capstone.__file__).parents[1])])
    os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
    os.environ["PYTHONUTF8"] = "1"


def prepare(args):
    sdk = args.sdk.resolve(strict=True)
    toolchain(sdk)
    image = args.xbe.resolve(strict=True)
    work = args.output.resolve()
    if image.suffix.lower() != ".xbe" or work.is_relative_to(image.parent):
        raise ValueError("select a standalone XBE and an output outside its media directory")
    digest = sp.check_output([args.cli.resolve(strict=True), "identify", image], text=True).strip()
    if not re.fullmatch("[0-9a-f]{64}", digest) or digest != sha(image):
        raise ValueError("XBE identity mismatch")
    media = tree(image.parent)
    # No cross-build reuse. Only the sealed host is used on subsequent boots.
    work.mkdir(parents=True, exist_ok=False)
    bundle = work / "session"
    bundle.mkdir()
    (bundle / "state").mkdir()
    shutil.copytree(image.parent, bundle / "media")
    shutil.copyfile(image, work / "source.xbe")
    shutil.copyfile(work / "source.xbe", bundle / "source.xbe")
    if (tree(bundle / "media") != media or sha(work / "source.xbe") != digest
            or sha(bundle / "source.xbe") != digest or media[image.name] != digest):
        raise ValueError("media changed during preparation")

    def stage(name, *command):
        print(name, flush=True)
        log = work / (name + ".log")
        with log.open("wb") as stream:
            result = sp.run(command, cwd=work, stdout=stream, stderr=sp.STDOUT, timeout=600)
        if result.returncode:
            raise RuntimeError(f"{name} failed; see {log}")

    python = (sys.executable, "-B", "-m")
    stage("parse", *python, "tools.xbe_parser", "source.xbe", "--json", "metadata.json")
    stage("analyze", *python, "tools.disasm", "source.xbe", "--analysis-json", "metadata.json",
          "-o", "meta")
    stage("translate", *python, "tools.recomp", "source.xbe", "--disasm-dir", "meta",
          "-o", "lift", "--all", "--split", "80", "--gen-dir", "gen")

    entries = set()
    exe = work / "build/Release" / HOST
    for iteration in range(17):
        generate(work, sdk, entries)
        if not iteration:
            stage("configure", args.cmake, "-S", ROOT, "-B", "build", "-G",
                  "Visual Studio 17 2022", "-A", "x64", f"-DSDK:PATH={sdk}", f"-DWORK:PATH={work}")
        stage("compile", args.cmake, "--build", "build", "--config", "Release",
              "--target", "xbox-aot", "--parallel", "4")
        target = observe(exe, bundle, work / "probe.log", args.seconds)
        if target is None:
            break
        if target in entries:
            raise RuntimeError("indirect dispatch made no progress")
        print(f"observed indirect target {target:08X}", flush=True)
        entries.add(target)
    else:
        raise RuntimeError("indirect discovery budget exceeded")
    shutil.copyfile(exe, bundle / HOST)
    identity = identities(bundle)
    if identity["image"] != digest or identity["media"] != media:
        raise ValueError("probe modified original media copy")
    receipt = {"identity": identity, "observed": sorted(entries),
               "capstone": "5.0.6", "python": sys.version,
               "compiler": sha(work / "build/CMakeCache.txt")}
    (bundle / "receipt.json").write_text(json.dumps(receipt, indent=2))
    print(f"Prepared {bundle}. Check boot with the run command.")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    prep = commands.add_parser("prepare", help="compile and execute bounded discovery probes")
    prep.add_argument("xbe", type=Path)
    prep.add_argument("output", type=Path)
    prep.add_argument("--sdk", type=Path, required=True)
    prep.add_argument("--cli", type=Path, required=True)
    prep.add_argument("--cmake", default="cmake")
    prep.add_argument("--seconds", type=int, choices=range(5, 61), metavar="5..60", default=18)
    play = commands.add_parser("run", help="verify and launch a prepared session")
    play.add_argument("session", type=Path)
    args = parser.parse_args()
    return run(args.session.resolve()) if args.command == "run" else prepare(args)


if __name__ == "__main__":
    sys.exit(main())
