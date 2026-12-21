# Installation

See the [README](../README.md) for the main documentation.

MMO Addon Manager is still early. There are no ready-made downloads yet, so you'll build it from this repository. Choose your system below — on Linux, you'll use a terminal for a few commands.

## Arch / Omarchy

If you use Arch Linux or Omarchy, build and install from the repository:

```sh
git clone <this repository's URL> mmoam
cd mmoam
makepkg -si
```

Uninstall with:

```sh
sudo pacman -R mmoam
```

## Debian / Ubuntu

Build the package:

```sh
bin/package
```

Then install the `.deb` from `build/packages/`:

```sh
sudo apt install ./build/packages/mmoam_0.1.0_amd64.deb
```

## Fedora / openSUSE

Build the package:

```sh
bin/package
```

Then install the `.rpm` from `build/packages/` (Fedora example):

```sh
sudo dnf install ./build/packages/mmoam-0.1.0-1.x86_64.rpm
```

Building the RPM needs `rpmbuild`. If it isn't installed, `bin/package` still builds the `.deb` and skips the RPM.

## Flatpak

The Flatpak isn't published yet, so it must be built from this repository. It's intended for immutable systems such as Bazzite, Silverblue, Kinoite, Aurora, and Bluefin.

You'll need `flatpak-builder`, the KDE runtime, and the SDK. On Arch:

```sh
sudo pacman -S flatpak-builder
flatpak install --user flathub \
    org.kde.Platform//6.11 org.kde.Sdk//6.11
```

If `flathub` is set up only for your whole system, add a user-level remote first:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/
```

Build and run the app:

```sh
flatpak-builder --install --user --force-clean \
    build-flatpak packaging/flatpak/com.uritechlab.mmoam.json
flatpak run com.uritechlab.mmoam
```

The app needs access to your home folder to find ESO through Steam and to use your chosen backup folder. Its settings, cache, and log stay inside `~/.var/app/com.uritechlab.mmoam`. For persistent TTC mode and the full list of permissions, see [`../packaging/flatpak/README.md`](../packaging/flatpak/README.md).

## Windows (portable zip)

There's no installer for Windows. Unzip the archive wherever you like — for example, `C:\Tools\mmoam` — and run `mmoam.cmd`.

Everything the app saves stays inside that folder, while ESO add-ons are still placed in the game's `AddOns` folder in your Documents.

To build the zip yourself, you'll need Windows with Qt 6, a C++ compiler, CMake, and Ninja (the tested setup is MSYS2 UCRT64). Then run:

```sh
cmake -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build
powershell -ExecutionPolicy Bypass -File packaging/windows/package-windows.ps1
```

The finished zip is created in `build\packages\`. See [`../packaging/windows/README.md`](../packaging/windows/README.md) for details.

## Dependencies

The installer brings in what the app needs to run, so you don't need to install runtime libraries by hand. If you're building from source, you'll need Qt 6, libarchive, CMake, a C++ compiler, and make.

<details>
<summary>Package names by system</summary>

- **Arch / Omarchy** — `qt6-base`, `qt6-declarative`, `qt6-svg`,
  `qt6-wayland`, `libarchive` (from the PKGBUILD's `depends`).
- **Debian / Ubuntu** — the `.deb` declares a `Depends` on the Qt 6 runtime
  libraries and `libarchive`: `libqt6core6t64` (or `libqt6core6`),
  `libqt6gui6`, `libqt6network6`, `libqt6qml6`, `libqt6quick6`,
  `libqt6quickcontrols2-6`, `libqt6dbus6`, `libqt6svg6`,
  `libqt6waylandclient6` and `libarchive13t64` (or `libarchive13`).
- **Fedora / openSUSE** — the `.rpm` declares `Requires` on `qt6-qtbase`,
  `qt6-qtdeclarative`, `qt6-qtsvg`, `qt6-qtwayland` and `libarchive`.
- **Flatpak** — nothing to install on the host beyond the runtime and SDK;
  the app and its Qt 6 and libarchive dependencies come from
  `org.kde.Platform//6.11`.
- **Windows (portable zip)** — nothing to install: the archive carries the
  Qt 6 runtime, the platform plugin and the QML modules with it. Building
  the zip needs Qt 6 and a compiler on the build machine.

</details>

These distro package names are best-effort per distribution and may need
adjusting for your release.

## Not available yet

AppImage and Nix packages are planned but don't exist yet. See the
[Roadmap](../ROADMAP.md) for what's coming next.
