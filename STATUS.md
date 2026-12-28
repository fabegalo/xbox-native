# xbox-native

The local library supports read-only identification of standalone XBEs, extracted games and uncompressed XDVDFS images. Inspection checks the certificate and section extents and reads metadata directly from the source. It does not authenticate executables or prepare them for execution.

The system reader follows FATX cluster chains on the retail system partition of standalone QCOW2 v3 disks. It reads the active mapping only. Backing files, compressed clusters, encrypted disks and incompatible features are unsupported.

## Original dashboard on Windows x64

The 4034, 4817, 4920 and 5659 dashboards reached their original menus with scripted USB input. A fresh 5659 preparation opened Music with an empty tray. Headless D3D11 captures still show incomplete frames and roughly 2–3 fps in the main menu. On 4817 the experimental D3D11 path reduced the median frame interval from 834 to 537 ms in a short headless capture with audio processing enabled. Both paths are below real time.

A local XDVDFS disc handed off to a second XBE via quick reboot. Scripted USB input reached chapter selection and the opening 3D scene. A subsequent indirect branch into non-executable memory stopped the test. Dashboard-to-game launch, gameplay and return remain unverified. Audio underruns and intermittent failures in controller initialization remain.

The installed Windows x64 preset includes the AOT tools. Run `cmake --install .local/build/win-amd64 --config Release --prefix .local/install` on the build machine with internet access. Keep the installed tree together. In its `bin` directory use `xbox-native check`, `xbox-native prepare <xbe-or-iso> <output>` and `xbox-native run <output>/session`. A missing Microsoft compiler environment triggers a consent prompt for the signed Build Tools installer. Windows handles elevation. No system Python, pip, Git or developer shell is needed by the installed CLI.

For source development only, use Python 3.12+ with `capstone==5.0.6`, Visual Studio 2022 x64 C++ tools, LLVM 23.1.7, Ninja, CMake 3.25+ and a clean [xboxrecomp checkout](https://github.com/sp00nznet/xboxrecomp/tree/e71693bb389e604cefd2f39dc35cc18b1a8ff5c2) at `e71693bb389e604cefd2f39dc35cc18b1a8ff5c2`. The SDK is an evaluation dependency. Its [NOTICE](https://github.com/sp00nznet/xboxrecomp/blob/e71693bb389e604cefd2f39dc35cc18b1a8ff5c2/NOTICE) includes LGPL components. The private install includes the pinned open-source runtime and its notices. No proprietary code or prepared executable is bundled.

For the Windows x64 preset put LLVM under `.local/toolchains/llvm-23.1.7/bin` and Ninja in `.local/toolchains/ninja-1.13.2` or on PATH. The CLI uses clang++ and the generated C host uses the clang-cl driver. Use a Developer PowerShell with the Windows SDK installed.

```powershell
cmake --preset win-amd64
cmake --build --preset win-amd64
ctest --preset win-amd64
$cli = ".local/build/win-amd64/Release/xbox-native.exe"
python -B src/aot/prepare.py prepare bios/system/C/xboxdash.xbe .local/system --sdk .local/xboxrecomp --cli $cli
python -B src/aot/prepare.py run .local/system/session
```

Use only trusted local media. Preparation executes bounded native probes with your permissions. It copies the XBE directory or extracts the disc into a new output directory. For an uncompressed image, supply the ISO instead of the XBE. All root XBEs are prepared by default. Repeat `--module name.xbe` to limit the secondary modules. Each is translated offline. A completed probe does not certify playability.

`run` verifies the host, runtime and media, leaving writable state separate. Use `--disc path/to/disc/session` to mount a prepared disc on a system session or `--d3d11` to opt into experimental hardware rasterization. Unsupported draw states use software. The installed content CLI remains independent of this developer workflow.
