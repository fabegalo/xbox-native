# xbox-native

The local library supports read-only identification of standalone XBEs, extracted games and uncompressed XDVDFS images. Inspection checks the certificate and section extents and reads metadata directly from the source. It does not authenticate executables or prepare them for execution.

The system reader follows FATX cluster chains on the retail system partition of standalone QCOW2 v3 disks. It reads the active mapping only. Backing files, compressed clusters, encrypted disks and incompatible features are unsupported.

## Original dashboard on Windows x64

The experimental x86 AOT host opens the original menu from extracted system media. The 4034 and 4817 builds reached the original 640×480 menu and responded to scripted USB controller input. Selecting Settings opened the original submenu on both builds. This is software NV2A rendering, below real time. The tested path uses the Direct3D synchronization layout from XDK 3944. Unknown layouts fail during preparation. This does not establish complete translation, retail hardware boot, game support or distribution readiness.

Use Python 3.12+ with `capstone==5.0.6`, Visual Studio 2022 x64 C++ tools, CMake 3.21+ and a clean [xboxrecomp checkout](https://github.com/sp00nznet/xboxrecomp/tree/e71693bb389e604cefd2f39dc35cc18b1a8ff5c2) at `e71693bb389e604cefd2f39dc35cc18b1a8ff5c2`. The SDK is an evaluation dependency. Its [NOTICE](https://github.com/sp00nznet/xboxrecomp/blob/e71693bb389e604cefd2f39dc35cc18b1a8ff5c2/NOTICE) includes LGPL components. No SDK, proprietary code or prepared executable is bundled.

From the repository root after building the CLI, replace the example media and SDK paths below. Use only trusted local files. Preparation runs bounded native probes with your user permissions and copies the XBE’s containing folder into an isolated working directory. Each observed indirect target is translated offline before a fresh process starts. Use a new output directory when rebuilding.

```powershell
python -B src/aot/prepare.py prepare "bios/system/C/xboxdash.xbe" .local/aot --sdk .local/xboxrecomp --cli .local/build/Release/xbox-native.exe
python -B src/aot/prepare.py run .local/aot/session
```

Subsequent boots verify the executable, original media copy and host contract without rebuilding. Writable state is separate. A completed probe alone does not verify visible output. Validate the actual window and navigation. The installed CLI remains independent of this developer workflow.

**Next milestone** — Verify additional XDK layouts and accurate NV2A presentation at interactive speed before selecting a production backend.
