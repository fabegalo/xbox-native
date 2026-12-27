# xbox-native

![xbox-native](docs/assets/xbox-native-banner.png)

[Português (Brasil)](README.pt-BR.md)

An offline native recompilation project for the **original Xbox**. The goal is to start games from the original dashboard, preserve saves and return to the same session.

**Early development.** The first tool sets up a local library. Booting the console, preparing executables and playing games are still ahead.

## Set up a library

Use CMake 3.20 or newer and a C++20 compiler. From the repository root, with a single-configuration generator such as Ninja, run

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

[Development status](STATUS.md) · [BSD 3-Clause](LICENSE)
