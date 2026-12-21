# Windows portable packaging for mmoam

A **portable zip**: no installer, no registry entries, nothing written to
`Program Files`. The user unzips the archive anywhere and runs `mmoam.cmd`.
This is the packaging path for handing a build to a Windows tester.

**Built and tested on Windows.** The zip was built on a Windows VM with
MSYS2 UCRT64 (Qt 6.12.1, gcc 16.2, CMake, Ninja) and unzipped on a clean
`PATH` without MSYS2. See [What was verified on
Windows](#what-was-verified-on-windows).

| | |
| --- | --- |
| Script | [`package-windows.ps1`](package-windows.ps1) |
| Launcher | [`mmoam.cmd`](mmoam.cmd) |
| Output | `build/packages/mmoam-<version>-windows-x86_64.zip` (50.7 MB, 1410 files, 135 MB unzipped) |
| Needs | Windows, PowerShell 5.1+, CMake, a Qt 6 install, a C++ compiler (MSVC or MinGW; tested with MSYS2 UCRT64: Qt 6.12.1, gcc 16.2, CMake, Ninja) |

## Why PowerShell and not a CMake target

The rest of the repo's packaging is CMake-driven: the `install()` rules in
`CMakeLists.txt` are the single source of truth and CPack repackages them
into `.deb` and `.rpm`. That works because those formats are *installers* —
they put files in fixed system locations.

A portable zip is a different thing: it is a self-contained folder that has
to carry its own Qt runtime, and the file list depends on what
`windeployqt` finds in the binary. There is no fixed layout to declare up
front, so a script that *runs* `windeployqt` and zips whatever it produced
fits better than a CMake target would. The script lives in `packaging/windows/`
next to the Flatpak manifest, which is the same convention: one directory per
packaging format, each with its own README.

## Building the zip

The tested setup is **MSYS2 UCRT64** on Windows (Qt 6.12.1, gcc 16.2, CMake
and Ninja from the same shell). From the UCRT64 shell in the checkout:

```sh
git clone <this repository's URL> mmoam
cd mmoam

cmake -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build

powershell -ExecutionPolicy Bypass -File packaging/windows/package-windows.ps1
```

The zip lands in `build\packages\`:

```bat
build\packages\mmoam-0.1.0-windows-x86_64.zip
```

The script is not tied to MSYS2: it finds Qt from the build tree, then
`CMAKE_PREFIX_PATH`, then `PATH` (see below). Only the UCRT64/MinGW path above
has been exercised; an MSVC/Qt installer build has not.

### Script options

| Option | Default | Meaning |
| --- | --- | --- |
| `-BuildDir` | `build` | The CMake build directory. |
| `-SourceDir` | the repository root | Where `CMakeLists.txt`, `LICENSE` and `share\` live. |
| `-QtDir` | discovered | The Qt 6 root, e.g. `C:\msys64\ucrt64` (or `C:\Qt\6.8.0\msvc2022_64`). |
| `-OutputDir` | `<BuildDir>\packages` | Where the zip is written. |
| `-Version` | from `CMakeLists.txt` | The version in the file name. |

```bat
powershell -ExecutionPolicy Bypass -File packaging\windows\package-windows.ps1 ^
    -QtDir C:\msys64\ucrt64 -OutputDir D:\out
```

### How the script finds Qt

In order:

1. **`Qt6_DIR` in the build's `CMakeCache.txt`** — the Qt install the build
   actually used. `Qt6_DIR` points at `<qt>\lib\cmake\Qt6`, so the root is
   three levels up. This is the right answer by construction: deploying from
   a different Qt than the one you built against is how a portable build ends
   up with mismatched DLLs.
2. **`CMAKE_PREFIX_PATH`** — for a Qt that is not in the build cache.
3. **The `PATH`** — for a Qt that was added to the environment.

`-QtDir` overrides all three.

### What the script does

1. Finds `mmoam.exe` in the build directory (also looking in
   `Release\`, `RelWithDebInfo\` and `MinSizeRel\`, for a Visual Studio
   multi-config generator).
2. Reads the version from `project(mmoam VERSION ...)` in `CMakeLists.txt`.
3. Creates `build\windows-portable\mmoam\` and copies `mmoam.exe` into it.
4. Runs `windeployqt` with `--dir` pointing at the staging directory and
   `--qmldir` pointing at `src\`, so the QML imports the views use
   (`QtQuick`, `QtQuick.Controls`, `QtQuick.Controls.Material`,
   `QtQuick.Layouts`) are deployed along with the Qt DLLs and the `qwindows`
   platform plugin. It then checks that `platforms\qwindows.dll` really
   landed, because the app cannot start without it.
5. Moves the deployed QML modules from `qml\` to `share\qt6\qml\` when the Qt
   install uses that layout (MSYS2). Qt looks for its imports under
   `QLibraryInfo::QmlImportsPath`, which follows the Qt install: the official
   Qt installers use `<prefix>\qml`, MSYS2 uses `<prefix>\share\qt6\qml`.
   Without this the app fails with
   `module "QtQuick.Controls" plugin "qtquickcontrols2plugin" not found`.
6. Copies the MinGW runtime (`libgcc_s_seh-1.dll`, `libstdc++-6.dll`,
   `libwinpthread-1.dll`) next to `mmoam.exe` when they can be found.
   `windeployqt`'s compiler-runtime pass only covers the MSVC redistributable;
   without these DLLs a UCRT64 build exits with `STATUS_DLL_NOT_FOUND` before
   `main()`.
7. Copies `LICENSE`, `share\mmoam.svg` and `mmoam.cmd`.
8. Writes the `portable` marker file.
9. Writes a short `README.txt` for whoever receives the zip.
10. Zips the staging directory with `Compress-Archive` into
    `mmoam-<version>-windows-x86_64.zip`, with `mmoam\` as the single
    top-level folder.

## How the portable app is self-contained

The launcher `mmoam.cmd` sets the environment and then starts `mmoam.exe`:

| Variable | Value | Honored by |
| --- | --- | --- |
| `MMOAM_CONFIG_DIR` | `%~dp0data\config` | `src/backend.cpp` (`defaultConfigDir()`), `src/keybindings.cpp`, `src/ttcmanager.cpp` |
| `MMOAM_STATE_DIR` | `%~dp0data\state` | `src/logging.cpp` (`stateDir()`) — the log, `ttc.log`, `installer.log` and `ttc-heartbeat` |
| `MMOAM_CACHE_DIR` | `%~dp0data\cache` | `src/logging.cpp` (`cacheDir()`) — the catalog index, the categories, the per-add-on details and the downloaded zips |
| `XDG_CACHE_HOME` | `%~dp0data\cache` | `QStandardPaths::CacheLocation`, but **only on Linux and macOS** — Qt never reads it on Windows, which is why `MMOAM_CACHE_DIR` exists |

It also creates `data\config`, `data\state` and `data\cache` if they are
missing, and the `portable` marker file next to the executable.
`logging::stateDir()` looks for that marker and, when it is there, keeps the
state directory next to the executable even without `MMOAM_STATE_DIR`.

The result:

```
mmoam\
  mmoam.exe        the app
  mmoam.cmd        the launcher
  portable         the portable-mode marker
  LICENSE
  mmoam.svg        the icon
  README.txt
  Qt6*.dll         the deployed Qt runtime
  libgcc_s_seh-1.dll, libstdc++-6.dll, libwinpthread-1.dll  the MinGW runtime
  platforms\       qwindows.dll and the other Qt plugins
  qml\             the QtQuick, Controls, Material and Layouts modules
                   (share\qt6\qml\ with an MSYS2 Qt)
  styles\          the Qt Quick Controls styles
  data\            created on first run
    config\
    state\
    cache\
```

## What was verified on Windows

The zip was built on a Windows VM (MSYS2 UCRT64) and tested on a clean
`PATH` with no MSYS2:

- **The archive:** 50.7 MB, 1410 files, 135 MB unzipped, with `mmoam\` as
  the single top-level folder.
- **The imports:** every DLL import resolves without MSYS2 installed (the
  MinGW runtime is bundled).
- **The app:** `mmoam.exe --version` prints `mmoam 0.1.0` and the GUI starts.
- **The launcher:** `mmoam.cmd` creates `data\config`, `data\state` and
  `data\cache`.

Two packaging bugs were found this way and fixed in `package-windows.ps1`:
the missing MinGW runtime DLLs and the QML import path mismatch described
above.

## Still unverified

- **The ESO path.** `QStandardPaths::DocumentsLocation` on a real Windows
  install, especially with OneDrive redirection, is unverified (see the
  Windows section of the top-level `AGENTS.md`).
- **The `portable` marker.** The state directory resolution
  (`logging::stateDir()`) was verified on Linux; the launcher sets
  `MMOAM_STATE_DIR` explicitly, so the marker's Windows path is the same
  code but was not the thing under test.

The `mmoam.cmd` line endings are still pinned to CRLF by `.gitattributes` in
this directory, because `cmd.exe` needs them.
