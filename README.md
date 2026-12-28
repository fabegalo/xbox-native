# xbox-native

![xbox-native](docs/assets/xbox-native-banner.png)

[Português (Brasil)](README.pt-BR.md)

An offline native recompilation project for the **original Xbox**. The goal is to start games from the original dashboard, preserve saves and return to the same session.

**Early development.** The CLI identifies Xbox executables. An experimental [Windows x64 AOT workflow](STATUS.md) can boot the original dashboard from extracted media. Game launch and return are still in development.

## Set up a library

Use CMake 3.20 or newer and a C++20 compiler. Linux also needs the OpenSSL development package (libcrypto 1.1 or newer). From the repository root, with a single-configuration generator such as Ninja, run

```sh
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

[Development status](STATUS.md) · [BSD 3-Clause](LICENSE)
