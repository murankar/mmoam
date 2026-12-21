# Windows portable packaging for mmoam

A **portable zip**: no installer, no registry entries, nothing written to
`Program Files`. The user unzips the archive anywhere and runs `mmoam.cmd`.
This is the packaging path for handing a build to a Windows tester.

**Never built on Windows yet.** The script has been syntax-checked and its
logic exercised on Linux, but `windeployqt` and the resulting zip have not
been run on a real Windows machine. See [What still needs a Windows
run](#what-still-needs-a-windows-run).

| | |
| --- | --- |
| Script | [`package-windows.ps1`](package-windows.ps1) |
| Launcher | [`mmoam.cmd`](mmoam.cmd) |
| Output | `build/packages/mmoam-<version>-windows-x86_64.zip` |
| Needs | Windows, PowerShell 5.1+, CMake, a Qt 6 install, MSVC or MinGW |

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

From a **Developer Command Prompt** (so `cl`/`link` are on the PATH), with a
Qt 6 install that matches the compiler you build with:

```bat
git clone <this repository's URL> mmoam
cd mmoam

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=C:/Qt/6.8.0/msvc2022_64
cmake --build build --config Release

powershell -ExecutionPolicy Bypass -File packaging\windows\package-windows.ps1
```

The zip lands in `build\packages\`:

```bat
build\packages\mmoam-0.1.0-windows-x86_64.zip
```

### Script options

| Option | Default | Meaning |
| --- | --- | --- |
| `-BuildDir` | `build` | The CMake build directory. |
| `-SourceDir` | the repository root | Where `CMakeLists.txt`, `LICENSE` and `share\` live. |
| `-QtDir` | discovered | The Qt 6 root, e.g. `C:\Qt\6.8.0\msvc2022_64`. |
| `-OutputDir` | `<BuildDir>\packages` | Where the zip is written. |
| `-Version` | from `CMakeLists.txt` | The version in the file name. |

```bat
powershell -ExecutionPolicy Bypass -File packaging\windows\package-windows.ps1 ^
    -QtDir C:\Qt\6.8.0\msvc2022_64 -OutputDir D:\out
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
   `QtQuick.Layouts`) are deployed along with the Qt DLLs, the `qwindows`
   platform plugin and the VC++ runtime. It then checks that
   `platforms\qwindows.dll` really landed, because the app cannot start
   without it.
5. Copies `LICENSE`, `share\mmoam.svg` and `mmoam.cmd`.
6. Writes the `portable` marker file.
7. Writes a short `README.txt` for whoever receives the zip.
8. Zips the staging directory with `Compress-Archive` into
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
  platforms\       qwindows.dll and the other Qt plugins
  qml\             the QtQuick, Controls, Material and Layouts modules
  styles\          the Qt Quick Controls styles
  data\            created on first run
    config\
    state\
    cache\
```

## What still needs a Windows run

Everything below was checked on Linux against the real sources, but none of
it has been executed on Windows:

- **`windeployqt` itself.** The script's arguments were verified against the
  Qt 6 documentation, but the tool has never run here. In particular,
  whether the deployment lands where the script expects with `--dir` on a
  real Windows path needs one real run.
- **The resulting zip.** Unzip it on a clean Windows machine (no Qt
  installed) and check that `mmoam.cmd` starts the window.
- **The QML modules.** `windeployqt --qmldir src` should pull in
  `QtQuick`, `QtQuick.Controls`, `QtQuick.Controls.Material` and
  `QtQuick.Layouts`. The views import exactly those four. If the Material
  style turns out to be missing at runtime, the `qml\` tree in the staging
  directory is the place to look.
- **The `portable` marker.** The state directory resolution
  (`logging::stateDir()`) was verified on Linux — with the marker next to
  the executable, `mmoam.log` is written next to it. The Windows path is the
  same code.
- **The ESO path.** `QStandardPaths::DocumentsLocation` on a real Windows
  install, especially with OneDrive redirection, is unverified (see the
  Windows section of the top-level `AGENTS.md`).
- **The `.cmd` file.** Its syntax and the env vars it sets were exercised
  through `wine cmd` on Linux; the CRLF line endings are pinned by
    `.gitattributes` in this directory so `cmd.exe` parses it the way it
  expects.
