"""Installed Windows x64 CLI. Only the build machine fetches the private tools."""
import ctypes
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

import prepare
from bootstrap_cmake import checked_cmake

BIN = Path(__file__).resolve().parent.parent
TOOLS = BIN / "tools"
SDK = TOOLS / ("xboxrecomp-" + prepare.SDK_REV)
CMAKE = TOOLS / "cmake/bin/cmake.exe"
SYSTEM = Path(os.environ.get("SystemRoot", "C:/Windows")) / "System32"
VC_COMPONENT = "Microsoft.VisualStudio.Component.VC.Tools.x86.x64"


def development_environment():
    locator = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if not locator.is_file():
        return None
    installation = sp.check_output([locator, "-latest", "-version", "[17.0,18.0)",
                                    "-products", "*", "-requires", VC_COMPONENT,
                                    "-property", "installationPath", "-utf8"], encoding="utf-8-sig").strip()
    if not installation:
        return None
    script = Path(installation) / "Common7/Tools/VsDevCmd.bat"
    if not script.is_file():
        return None
    # Keep a private environment for this process and its compiler children.
    env = os.environ.copy()
    env["XBOX_VC_SETUP"] = str(script)
    env["PATH"] = os.pathsep.join(map(str, (SYSTEM, SYSTEM.parent, SYSTEM / "Wbem",
                                          SYSTEM / "WindowsPowerShell/v1.0")))
    cmd = 'call "%XBOX_VC_SETUP%" -no_logo -arch=x64 -host_arch=x64 >nul && set'
    # cmd.exe does not interpret the C runtime's backslash-escaped quotes.
    interpreter = SYSTEM / "cmd.exe"
    result = sp.run(f'"{interpreter}" /d /u /c {cmd}', executable=interpreter, env=env,
                    stdout=sp.PIPE, stderr=sp.DEVNULL, timeout=60)
    if result.returncode:
        return None
    values = {k.upper(): v for line in result.stdout.decode("utf-16-le").splitlines()
              for k, sep, v in [line.partition("=")] if sep and k}
    for var, files in (("INCLUDE", ("vcruntime.h", "windows.h", "stdlib.h")),
                       ("LIB", ("kernel32.lib", "libcmt.lib", "ucrt.lib"))):
        roots = [Path(f) for f in values.get(var, "").split(";") if f]
        if not all(any((folder / name).is_file() for folder in roots) for name in files):
            return None
    return values


def request_build_tools():
    message = ("A preparação precisa das ferramentas C++ da Microsoft e do Windows SDK. "
               "Abrir o instalador oficial com os componentes selecionados? "
               "O Windows pode solicitar permissão de administrador.")
    if ctypes.windll.user32.MessageBoxW(None, message, "xbox-native", 0x124) != 6:
        raise RuntimeError("Preparation cancelled before installing build tools")
    # Let Microsoft's signed bootstrapper handle licensing, elevation and progress.
    with tempfile.TemporaryDirectory(prefix="xbox-build-tools-") as folder:
        script = r"""
$ErrorActionPreference = "Stop"
$env:PSModulePath = Join-Path $PSHOME Modules
$file = Join-Path $PWD "vs_buildtools.exe"
Invoke-WebRequest -UseBasicParsing -Uri https://aka.ms/vs/17/release/vs_buildtools.exe -OutFile $file
$signature = Get-AuthenticodeSignature -LiteralPath $file
if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(^|,\s*)O=Microsoft Corporation(,|$)') {
    throw 'Invalid Microsoft installer signature'
}
if ([Diagnostics.FileVersionInfo]::GetVersionInfo($file).ProductVersion -notmatch '2022|^17\.') {
    throw 'Unexpected Visual Studio version'
}
$p = Start-Process -FilePath $file -ArgumentList @('--wait','--add','Microsoft.VisualStudio.Workload.VCTools','--includeRecommended') -PassThru -Wait
exit $p.ExitCode
"""
        proc = sp.run([SYSTEM / "WindowsPowerShell/v1.0/powershell.exe",
                       "-NoProfile", "-NonInteractive", "-Command", script], cwd=folder)
        if proc.returncode == 3010:
            raise RuntimeError("Restart requested by Microsoft. Retry preparation after restart.")
        proc.check_returncode()


def configure():
    values = development_environment()
    if values is None:
        request_build_tools()
        values = development_environment()
    if not values:
        raise RuntimeError("Windows SDK or C++ build tools unavailable after setup")
    os.environ.update(values)
    os.environ["PATH"] = os.pathsep.join([str(TOOLS / "llvm/bin"), str(TOOLS), values["PATH"]])


def check():
    prepare.toolchain(SDK)
    for tool in ("tools.xbe_parser", "tools.disasm", "tools.recomp"):
        sp.run([sys.executable, "-I", "-B", "-m", tool, "--help"], check=True, stdout=sp.DEVNULL)
    checked_cmake(CMAKE, windows_x64=True)
    for path, version in [(TOOLS / "ninja.exe", "1.13.2"),
                          (TOOLS / "llvm/bin/clang-cl.exe", "23.1.7")]:
        if version not in sp.check_output([path, "--version"], text=True):
            raise ValueError(f"Unexpected version of {path.name}")
    print("Native AOT tools ready")


def interactive():
    """Run only this installation's CLI commands, with Windows argument parsing."""
    from ctypes import wintypes as win
    split = ctypes.windll.shell32.CommandLineToArgvW
    split.argtypes = (win.LPCWSTR, ctypes.POINTER(ctypes.c_int))
    split.restype = ctypes.POINTER(win.LPWSTR)
    free = ctypes.windll.kernel32.LocalFree
    free.argtypes = (win.HLOCAL,)
    free.restype = win.HLOCAL
    programs = ("init", "inspect", "identify", "dashboard", "check", "prepare", "run")
    print("Xbox native | CLI\n"
          "  check                  Check bundled preparation tools\n"
          '  prepare "input" "out"  Compile your XBE or disc image\n'
          '  run "out/session"      Start a prepared session\n'
          "  init, inspect, identify, dashboard, exit\n"
          "Quote paths with spaces. Type exit to close.")
    while True:
        try:
            line = input("xbox-native> ").strip()
        except (EOFError, KeyboardInterrupt):
            return 0
        if line in ("exit", "quit"):
            return 0
        if not line:
            continue
        count = ctypes.c_int()
        values = split("xbox-native " + line, ctypes.byref(count))
        if not values:
            raise ctypes.WinError()
        try:
            args = values[1:count.value]
        finally:
            free(values)
        if args and args[0] in programs:
            result = sp.run([BIN / "xbox-native.exe", *args])
            if result.returncode:
                print(f"Command returned {result.returncode}")
        else:
            print("Available commands:", ", ".join(programs), "exit")


def main():
    if len(sys.argv) == 1:
        return interactive()
    if sys.argv[1:] == ["check"]:
        check()
        return 0
    return prepare.main(setup=configure, installed={
        "sdk": SDK, "cli": BIN / "xbox-native.exe", "cmake": str(CMAKE),
    })


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, RuntimeError, sp.SubprocessError) as error:
        sys.exit(str(error))
