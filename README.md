# xbox-native

![xbox-native](docs/assets/xbox-native-banner.png)

[Português (Brasil)](README.pt-BR.md)

An offline native recompilation project for the **original Xbox**. The goal is to start games from the original dashboard, preserve saves and return to the same session.

<p align="center">
  <img src="docs/assets/screenshots/half-life-2-train.png" alt="Half-Life 2 on the train to City 17" width="49%" />
  <img src="docs/assets/screenshots/underground-2-race.png" alt="Night race in Need for Speed Underground 2" width="49%" />
</p>

*Half-Life 2 and Need for Speed Underground 2 on the experimental AOT runtime, December 28, 2026.*

The [Windows x64 runtime](STATUS.md) also starts the original dashboard and reached gameplay in Mortal Kombat Shaolin Monks. Compatibility and return to the dashboard vary by game.

[Download the Windows preview](https://github.com/fabegalo/xbox-native/releases) · [Setup guide](https://fabegalo.github.io/native-projects/tutorials/#xbox-native)

The v0.9.0 preview opens a command window. Extract the complete ZIP, open `xbox-native.exe` and type `check`. The graphical launcher described below was added after that preview.

## Build from source

Use a C++20 compiler and Python 3.12+. The bootstrap verifies Kitware CMake and CTest 4.5.2 in the private `.local/toolchains` cache. On Windows PowerShell, run `$env:PATH = "$(python src/aot/bootstrap_cmake.py);$env:PATH"` before the CMake commands. Linux also needs the OpenSSL development package (libcrypto 1.1 or newer). From the repository root, with a single-configuration generator such as Ninja, run

```sh
cmake_bin="$(python3 src/aot/bootstrap_cmake.py)" && export PATH="$cmake_bin:$PATH"
cmake -S . -B .local/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build .local/build
ctest --test-dir .local/build --output-on-failure
.local/build/xbox-native init .
```

For Visual Studio, omit `-G Ninja`, build with `--config Release`, test with `-C Release` and run `.local/build/Release/xbox-native.exe init .`.

| Folder | Add your own files |
| --- | --- |
| `games/` | Disc images or extracted games, one directory per extracted game |
| `bios/` | Original Xbox BIOS dumps, kept separate by revision |

Replace `.` after `init` with any writable library path. Running the command again preserves existing files. Both input folders are ignored by Git at the repository root. Keep original files and personal data private.

Run `xbox-native inspect <path>` on an XBE, an extracted folder containing `default.xbe`, or an uncompressed XDVDFS image. It reads the title, ID, version, region mask and section count in place. Identification does not imply that a game is playable.

Use `xbox-native identify <path>` to get the SHA-256 of the executable alone. The same XBE has the same identity in a folder or on a disc. Assets and system files are separate inputs.

Use `xbox-native dashboard <disk.qcow2>` to inspect `C:\xboxdash.xbe` on a standalone QCOW2 v3 Xbox disk without mounting it. The filename alone does not establish that the original Microsoft dashboard is present.

## Desktop launcher

On Windows x64, **xbox-launcher.exe** keeps a library of your discs, extracted games and dashboards, prepares them and starts their sessions. It is included in packages built from this revision on.

- Covers are fetched by game ID from [MobCat](https://mobcat.zip/XboxIDs/CoverFlow.php) and cached offline. Turn downloads off in **Settings**. A matching image beside the disc or extracted folder, or in a nearby `covers/` folder, takes priority.
- **Prepare** copies the media, translates its code and compiles it. It also runs each executable muted and without a window for a few seconds to discover code. Leave free space for a full copy of the disc.
- **Play** starts the prepared session. Under **System**, the original dashboard is prepared and started the same way.
- While a dashboard runs, choose a prepared game in the bottom bar to insert its disc. The dashboard starts it, and **Eject** returns to the dashboard. **Disc at startup** under **System** starts with a disc already in the drive.
- Use an Xbox-compatible controller or the keyboard: arrows for the D-pad, **Z** and **X** for A and B, **C** and **V** for X and Y, **Enter** for Start, **Backspace** for Back, **WASD** and **IJKL** for the sticks, **1** and **3** for the triggers, **Q** and **E** for White and Black.
- Preparing again keeps the saves. Library, sessions and saves stay in the `.local` folder; originals are only read.

Being identified or prepared does not mean that a game is playable. The first preparation offers Microsoft's installer when the Visual Studio 2022 C++ tools are missing.

To build it, install the pinned Qt 6.12.1 kit with `python .github/release/qt.py kit` (needs 7-Zip on `PATH`) and pass the printed path as `CMAKE_PREFIX_PATH`. `-DXBOX_LAUNCHER=ON` requires the launcher and `OFF` skips it; by default it builds when CMake finds Qt 6.5 or newer. In a checkout, install the `win-amd64` build into `.local/install` to add the preparation tools.

[Development status](STATUS.md) · [BSD 3-Clause](LICENSE)
