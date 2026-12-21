# Technical notes

These notes cover build internals and other technical details that aren't needed for normal use of MMO Addon Manager. See the [README](README.md) for the main documentation.

## Installation

### Arch / Omarchy

- The PKGBUILD builds straight from this checkout — no tarball or AUR package is needed.
- `makepkg -f` rebuilds the package in place.
- `check()` runs the Qt test suite offscreen as part of the build.
- Generated files live in `.makepkg/`, `build/` and the final `mmoam-*.pkg.tar.zst`, all gitignored.
- `makepkg --printsrcinfo` prints the generated source info (no `.SRCINFO` is committed).
- If you first tried the app from `~/.local` as described under Development, remove that copy after installing the package, or its desktop entry keeps shadowing the packaged one:
  ```sh
  xargs rm < build/install_manifest.txt
  ```
- Uninstall with `sudo pacman -R mmoam` (add `-ns` to also remove unneeded dependencies).

### Debian / Ubuntu

- The `.deb` is built with CMake CPack from the same `install()` rules the Arch recipe uses, so the file layout is identical in all three formats.
- `cpack -G DEB` can be run directly from the build directory.
- Building the `.deb` needs no extra tooling.

### Fedora / openSUSE

- The `.rpm` comes from the same `bin/package` run and the same `install()` rules.
- `cpack -G RPM` can be run directly from the build directory.
- Building the `.rpm` needs `rpmbuild`; `bin/package` skips the RPM generator when `rpmbuild` is not installed.
- The `.rpm` was test-installed on Fedora 45: the package installs with `dnf`, the binary reports `mmoam 0.1.0`, and the TTC user unit lands in `/usr/lib/systemd/user/mmoam-ttc.service`, where `systemctl --user cat mmoam-ttc.service` finds it.

### Flatpak

- Buildable from this repository, not published yet. There is no Flathub listing and no remote to install from; the manifest in `packaging/flatpak/` builds the app from this checkout.
- It has been built and installed locally as `com.uritechlab.mmoam` 0.1.0.
- The app uses the KDE runtime (`org.kde.Platform//6.11`), which already carries the Qt 6 stack the app needs.
- `cmake` and `ninja` come from the SDK, so the build happens inside the Flatpak sandbox and needs no host build tools.
- The Flatpak gets filesystem access to your home directory because the app detects Elder Scrolls Online through Steam's `libraryfolders.vdf` — Steam libraries are often on a different disk, which no fixed list of allowed paths could cover — and because the backup folder is a free-text field that defaults to your home directory.
- Persistent TTC mode needs a systemd user unit on the host, because systemd does not read unit files from inside a Flatpak; see [`packaging/flatpak/README.md`](packaging/flatpak/README.md) for the exact unit and the full list of permissions and their reasons.

### Windows (portable zip)

- The archive layout after unzipping:

  ```bat
  mmoam\
    mmoam.cmd        <- run this
    mmoam.exe
    portable
    Qt6*.dll, platforms\, qml\, styles\
    data\            <- created on first run
  ```

- `data\config` holds the settings, `data\state` the log and the TTC state, and `data\cache` the add-on catalog.
- The tested build setup is an MSYS2 UCRT64 shell (Qt 6.12.1, gcc 16.2, CMake and Ninja).
- The archive lands in `build\packages\mmoam-0.1.0-windows-x86_64.zip` (50.7 MB; 1410 files, 135 MB unzipped). The script deploys the Qt runtime with `windeployqt` and bundles the MinGW runtime, so the zip needs neither Qt nor MSYS2 on the target machine.
- The zip has been built and tested on Windows: on a clean `PATH` without MSYS2, every import resolves, `mmoam.exe --version` prints `mmoam 0.1.0`, the window starts, and `mmoam.cmd` creates `data\config`, `data\state` and `data\cache`.

## Dependencies

- On a Debian host the shared libraries are resolved by `dpkg-shlibdeps`, which fills in their exact versions; the hand-written `mmoam_deb_depends` list in `CMakeLists.txt` is the fallback for build hosts without `dpkg-deb`. The package names it lists are documented in [the installation docs](docs/installation.md#dependencies).

## Development

```sh
bin/build                  # cmake into build/, then make
bin/test                   # build + ctest, offscreen
bin/package                # build + cpack .deb and .rpm into build/packages/
/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml
cmake --install build --prefix ~/.local   # try it in the launcher
```

The tests use temporary config directories, fake homes, a local `QTcpServer`
for the catalog and downloads, and real zip fixtures written with libarchive;
they never touch your ESO files or need network access. The BBCode converter
and the details model are covered separately (including nested tags, malformed
input, disk-cache reuse, thumbnail fallback and local-manifest fallback). The
look harness can also feed fixtures without touching real settings: `MMOAM_CONFIG_DIR` overrides
the settings directory, `XDG_CACHE_HOME` relocates `~/.cache/mmoam` and
`MMOAM_API_BASE` replaces the mmoui endpoint.

Dependencies: Qt 6 (Core, Network, Concurrent, Qml, Quick, QuickControls2,
DBus, Svg, Wayland), libarchive and CMake, plus a C++ compiler and make from
`base-devel`. The offscreen tests need a real font, listed as `noto-fonts` in
`checkdepends`. CMake also installs the TTC persistent-mode user unit
(`share/mmoam-ttc.service`) into `lib/systemd/user` under the install
prefix (`/usr/lib/systemd/user`); it is enabled per user with
`systemctl --user`, no sudo. The unit directory does not follow
`CMAKE_INSTALL_LIBDIR`: on Fedora that is `lib64`, and systemd's user
instance never looks in `/usr/lib64/systemd/user`.
