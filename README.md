<p align="center">
  <img src="share/mmoam.svg" alt="MMO Addon Manager" width="96">
</p>

# MMO Addon Manager

![Browse view with the mmoui add-on catalog](docs/screenshots/browse.png)

MMO Addon Manager (`mmoam`) is a keyboard-first, native add-on manager for
**The Elder Scrolls Online**: browse the mmoui catalog, install and update
add-ons, resolve their dependencies, remove them with backups, and snapshot
SavedVariables. It is built with Qt 6 Quick and C++17, builds for Arch,
Debian/Ubuntu, Fedora/openSUSE, Flatpak and a portable Windows zip, and follows
the Omarchy light/dark palette live.

**Current version: 0.1.0** — see the [Changelog](CHANGELOG.md).

## Contents

- [Highlights](#highlights)
- [Screenshots](#screenshots)
- [Installation](#installation)
- [Documentation](#documentation)
- [Attribution and license](#attribution-and-license)

## Highlights

- Browse the mmoui catalog with cached search, category and installed-state
  filters, and install several add-ons at once.
- Master–detail pane with the ESOUI image, metadata, a plain-text description
  and a collapsible changelog; details are cached on disk, so they keep working
  offline.
- Update detection against mmoui's canonical version, with explicit per-add-on
  and bulk updates — there are no auto-updates.
- Transitive dependency resolution from each archive's manifest, with a
  confirm/decline dialog before anything is moved into AddOns.
- Backups of SavedVariables and of add-on folders, with a pre-restore safety
  snapshot and rollback on failure.
- Dependency-aware removal: add-ons needed by others cannot be removed, and
  libraries left unused by a removal are offered up with a backed-up cleanup.
- Every action has a key; every binding can be changed in Settings and is
  listed in the Help view.
- Follows Omarchy's light or dark palette, language and window rounding live.

## Screenshots

| Browse | Installed | Backups |
| --- | --- | --- |
| ![Browse](docs/screenshots/browse.png) | ![Installed](docs/screenshots/installed.png) | ![Backups](docs/screenshots/backups.png) |
| Help | Settings | About |
| ![Help](docs/screenshots/help.png) | ![Settings](docs/screenshots/settings.png) | ![About](docs/screenshots/about.png) |

See [The views](docs/views.md) for what each view does.

## Installation

There are no ready-made downloads yet, so you build the app from this
repository. Pick your system:

- **Arch / Omarchy:** run `makepkg -si` in the checkout; uninstall with
  `sudo pacman -R mmoam`.
- **Debian / Ubuntu:** run `bin/package`, then
  `sudo apt install ./build/packages/mmoam_0.1.0_amd64.deb`.
- **Fedora / openSUSE:** run `bin/package`, then
  `sudo dnf install ./build/packages/mmoam-0.1.0-1.x86_64.rpm`.
- **Flatpak (not published yet):** build
  `packaging/flatpak/com.uritechlab.mmoam.json` with `flatpak-builder`.
- **Windows (portable zip):** build with
  `packaging/windows/package-windows.ps1`, unzip the archive and run
  `mmoam.cmd`.

Full instructions, dependencies and caveats:
[docs/installation.md](docs/installation.md).

## Documentation

- [The views](docs/views.md) — Browse, Installed, Backups, Help, Settings,
  About and the planned Lookup tool.
- [Configuration](docs/configuration.md) — files and settings, shortcuts,
  backups and restore.
- [Installation details](docs/installation.md) — per-platform build and install
  steps, dependencies.
- [Roadmap](ROADMAP.md) — what is done and what is coming next.
- [Changelog](CHANGELOG.md)
- [Technical notes](tech-notes.md) — build internals, development and testing.

## Attribution and license

Licensed under Apache-2.0, Copyright 2026 UriX3. Starter files from the
Omarchy app templates (Omacut, Monologue and the other Omarchy apps) are
Copyright (c) David Heinemeier Hansson under the MIT license; that attribution
is retained in `LICENSE`, along with the Omacut portal picker attribution.
