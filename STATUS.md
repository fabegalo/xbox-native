# xbox-native

The local library supports read-only identification of standalone XBEs, extracted games and uncompressed XDVDFS images. Inspection checks the certificate and section extents and reads metadata directly from the source. It does not authenticate executables or prepare them for execution.

The system reader follows FATX cluster chains on the retail system partition of standalone QCOW2 v3 disks. It reads the active mapping only. Backing files, compressed clusters, encrypted disks and incompatible features are unsupported.

## Original dashboard on Windows x64

The Windows x64 AOT uses the pinned xboxrecomp fork and its D3D11 backend. Fresh installed preparations of 4817 and 5659 reached the original menus and accepted scripted USB input. Short muted captures showed about 56–60 fps during navigation. The previous 5659 backend showed incomplete frames at roughly 2–3 fps.

Retail dashboards 4034, 4817, 4920 and 5659 were each prepared and started through the installed launcher. In all four, inserting a prepared Half-Life 2 disc made the dashboard start it, and ejecting closed the game and brought the dashboard back. The disc went in after 45 idle seconds. Need for Speed Underground 2 did the same from 4034 and 5659. A game that asks for the dashboard itself uses the same handoff, but that request has not been exercised from a game's own menu. Short scripted tours of Settings, Music and Memory found no untranslated code. The Xbox Live modules of 4920 and 5659 open, reach their offline screens and return. No network adapter is emulated, so the console reports an unplugged cable, and the original service no longer exists.

Dashboards 4034 and 4817, built with Direct3D 3948 and older, froze after a few idle seconds. Their driver asks for a wake-up from the GPU with a software method number that the SDK did not deliver. It is now delivered, and both stayed responsive in scripted tours of 110 seconds. The keyboard now acts as the first controller in visible sessions.

The movies those modules play through the NV2A video overlay are now presented. Only the YUY2 format is handled; others are reported in the log.

The cache partition now persists across quick reboots. Half-Life 2 followed the original disc loader into the train and responded to camera input. Mortal Kombat Shaolin Monks reached controllable gameplay at about 53 fps over 30 seconds. Need for Speed Underground 2 rendered the full menu after sample-grid correction and reached a race with steering and acceleration. Unrestricted guest scheduling was unstable during loading. Guest threads now share one CPU core. Device workers remain separate.

Reprepare with the updated compiler settings. The generated C uses static thread-local registers in the executable. Removing redundant DLL initialization checks reduced the Half-Life 2 module from 276 MB to 61 MB and the racing executable from 136 MB to 30 MB. In muted, offscreen D3D11 tests the train reached 28.9 and 27.3 fps over 45 seconds, compared with about 17 fps previously. A third run fell to 17.1 fps during concurrent builds. Need for Speed Underground 2 reached 28.9 fps over 45 seconds and its race timer advanced about 20 seconds in 20 seconds of wall time. Both games requested a 30 fps cadence in these scenes. Host load and camera paths varied.

These are short Windows x64 development runs with scripted input. Full playability remains unverified. Race and train performance, audio underruns and frame-time spikes need further work.

The installed Windows x64 preset includes the AOT tools. Run `cmake --install .local/build/win-amd64 --config Release --prefix .local/install` on the build machine with internet access. Keep the installed tree together. In its `bin` directory use `xbox-native check`, `xbox-native prepare <xbe-or-iso> <output>` and `xbox-native run <output>/session`. A missing Microsoft compiler environment triggers a consent prompt for the signed Build Tools installer. Windows handles elevation. No system Python, pip, Git or developer shell is needed by the installed CLI.

For source development only, use Python 3.12+ with `capstone==5.0.9`, Visual Studio 2022 x64 C++ tools, LLVM 23.1.7, Ninja, CMake 3.25+ and a clean [xboxrecomp checkout](https://github.com/apexJCL/xboxrecomp/tree/1e143c6ed4807d5e596b3e23a3d610f2e2e12584) at `1e143c6ed4807d5e596b3e23a3d610f2e2e12584`. The build machine also needs Git to package the pinned SDK sources, including [third-party notices](https://github.com/apexJCL/xboxrecomp/blob/1e143c6ed4807d5e596b3e23a3d610f2e2e12584/NOTICE) and LGPL components. No proprietary code or prepared executable is bundled.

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

`run` verifies the host, runtime and media, leaving writable state separate. Use `--disc path/to/disc/session` to mount a prepared disc on a system session. While that session runs, the lines `insert <disc session>` and `eject` on standard input operate the drive, which is how the launcher changes discs. Changing the disc under a running game restarts the console. Reprepare older sessions after changing the runtime. During multi-module disc preparation, a loader writing the cache partition can receive up to three minutes to complete its handoff.
