<p align="center">
  <img src="share/mmoam.svg" alt="MMO Addon Manager" width="96">
</p>

# MMO Addon Manager

![Browse view with a sample add-on catalog](screenshot.png)

A small, keyboard-first Omarchy app for managing **The Elder Scrolls Online**
add-ons: browse the mmoui catalog, install and update add-ons, resolve their
dependencies, remove them with a backup, and take snapshots of your
SavedVariables. Version 0.1.0.

MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0.

v1 is ESO-only. A World of Warcraft profile is planned as the second game, and
a Tamriel Trade Centre price-table helper is deferred; see [Roadmap](#roadmap).

## Features

- Searchable, cached browse view over the public mmoui ESO file and category
  lists, with multi-select installs, checksum-verified downloads and safe
  archive extraction.
- Update detection against mmoui's canonical version, explicit per-add-on and
  bulk updates, and confirmed removal — both backed up first.
- Transitive dependency resolution from each archive's manifest after it has
  been unpacked into staging, with a confirm/decline dialog before anything is
  moved into AddOns.
- Recursive SavedVariables snapshots with add-on/file mapping, a pre-restore
  safety snapshot, rollback on failure, and an explicit "ESO must be closed"
  check before restoring.
- Follows Omarchy's light or dark palette, language and window rounding live;
  Danish is shipped, and Arabic/Hebrew/Persian/Urdu content mirrors.
- Keyboard-first: every action has a key, `?` shows the overlay, `Q` quits.

## The views

### Browse

Searches by name or author, filters by category and installed state, and
selects several add-ons at once. `Space` toggles the current row, `Return`
installs the selection, `Ctrl+R` refreshes the catalog. Each download is
verified against its MD5, unpacked into a staging directory inside AddOns, and
only moved into place after the dependency dialog is answered.

### Installed

Lists every folder in AddOns, merging folders that share one catalog `UIDir`.
"Updates only" narrows the list to releases that differ from mmoui's
`UIVersion`. `U` updates the selected add-on, `Delete` asks before backing up
and removing it, `Return` updates all. Missing dependencies get a badge and an
Install dependencies action.

### Backups

![Backups view](backups.png)

Lists every dated snapshot under the chosen backup folder, newest first, with a
type badge, a locale-formatted date and Restore/Delete actions. `B` takes a new
SavedVariables snapshot, `R` refreshes the list. Restore explains what will be
replaced and which missing add-ons can be reinstalled before doing anything.

### Settings, About, shortcuts

Settings detects ESO folders under Steam/Wine locations, edits the AddOns,
backup and server (`live`/`liveeu`) folders, and saves atomically. The About
view shows the attribution, version and a site link; `A` opens the About
dialog. `?` opens the shortcut overlay. `--version` prints `mmoam 0.1.0` and
`--help` prints usage; neither needs a display.

## Install on Arch / Omarchy

The PKGBUILD builds straight from this checkout — no tarball or AUR package is
needed:

```sh
git clone <this repository's URL> mmoam
cd mmoam
makepkg -si
```

`makepkg -f` rebuilds the package in place; `check()` runs the Qt test suite
offscreen as part of the build. Generated files live in `.makepkg/`, `build/`
and the final `mmoam-*.pkg.tar.zst`, all gitignored. `makepkg --printsrcinfo`
prints the generated source info (no `.SRCINFO` is committed).

If you first tried the app from `~/.local` as described under Development,
remove that copy after installing the package, or its desktop entry keeps
shadowing the packaged one:

```sh
xargs rm < build/install_manifest.txt
```

Uninstall with:

```sh
sudo pacman -R mmoam        # add -ns to also remove unneeded dependencies
```

## Development

```sh
bin/build                  # cmake into build/, then make
bin/test                   # build + ctest, offscreen
/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml
cmake --install build --prefix ~/.local   # try it in the launcher
```

The tests use temporary config directories, fake homes, a local `QTcpServer`
for the catalog and downloads, and real zip fixtures written with libarchive;
they never touch your ESO files or need network access. The look harness can
also feed fixtures without touching real settings: `MMOAM_CONFIG_DIR` overrides
the settings directory, `XDG_CACHE_HOME` relocates `~/.cache/mmoam` and
`MMOAM_API_BASE` replaces the mmoui endpoint.

Dependencies: Qt 6 (Core, Network, Concurrent, Qml, Quick, QuickControls2,
DBus, Svg, Wayland), libarchive and CMake, plus a C++ compiler and make from
`base-devel`. The offscreen tests need a real font, listed as `noto-fonts` in
`checkdepends`.

## Files and settings

| Location | Contents |
| --- | --- |
| `~/.config/mmoam/settings.json` | `addonDir`, `backupDir`, `serverDir` (`live`/`liveeu`) and `setupComplete`. Written atomically; nothing is applied without Save. |
| `~/.cache/mmoam/` | `index.json`, `categories.json`, `details/<UID>.json` and `downloads/<UID>.zip`; the catalog is considered stale after 24 hours. |
| `<backupDir>/savedvars/<epoch-ms>/` | `SavedVariables/` (the whole tree), `AddOnSettings.txt` and `manifest.json` with the UTC time, server directory, owning add-ons and unmapped files. |
| `<backupDir>/addons/<epoch-ms>/` | The backed-up `<folder>/` trees plus `manifest.json` with UID, folders, kind (`update` or `remove`) and UTC time. |

A refresh failure keeps the cached catalog and shows the error in the window.
A snapshot made immediately before a restore is labelled `pre-restore`, so a
restore can always be undone. Delete removes only the chosen dated directory
and refuses paths outside the backup folder.

## Shortcuts

Single-key shortcuts are disabled while a text field or dialog has focus.
`Escape` dismisses the first-run gate, About, the shortcut overlay and
confirmation dialogs; in the dependency dialog it cancels the install and
removes staging.

| Key | Action |
| --- | --- |
| `?` | Show or hide the shortcut overlay |
| `Q` | Quit |
| `Ctrl+,` | Open Settings |
| `1` / `2` / `3` / `4` / `5` | Browse / Installed / Backups / Settings / About |
| `Space` (Browse) | Toggle selection of the current add-on |
| `Return` (Browse) | Install the selected add-ons |
| `Ctrl+R` (Browse) | Refresh the catalog |
| `Space` (Installed) | Toggle the updates-only filter |
| `Return` (Installed) | Update all add-ons with an update |
| `U` (Installed) | Update the selected add-on |
| `Delete` (Installed) | Ask before backing up and removing the selected add-on |
| `Ctrl+R` (Installed) | Rescan installed add-ons |
| `B` (Backups) | Back up SavedVariables now |
| `R` (Backups) | Refresh the backup list |
| `A` | About this app |
| `Return` (dependency dialog) | Install with dependencies |
| `Escape` (dependency dialog) | Cancel; nothing is installed |

## Backups and restore

"Back up now" (`B`) copies the whole `<server>/SavedVariables` folder and
`AddOnSettings.txt` into a new, never-overwritten dated directory. The
manifest maps each add-on's declared `SavedVariables` /
`SavedVariablesPerCharacter` names to files in the snapshot and records files
that match no add-on. The copy runs on a worker thread.

Restoring asks first: it names the add-ons that own the saved files, which are
missing, which missing ones can be reinstalled from mmoui, and which cannot.
**Close The Elder Scrolls Online before restoring** — the app refuses to
restore while the game is running. Current SavedVariables are saved as a new
`pre-restore` snapshot before any file is replaced; the old folder is moved
aside and swapped back in if the restore fails. Missing add-ons are then sent
through the normal install pipeline, including the dependency dialog. Add-on
backups from updates and removals restore the same way: current versions are
backed up before the saved folders are copied back.

## Roadmap

- **Done (M2–M6):** window shell, settings and first-launch gate, catalog
  browse and install, Installed view with update detection, dependency
  resolver, SavedVariables and add-on backups with restore, packaging and
  docs.
- **World of Warcraft** as a second game profile alongside ESO.
- **TTC price-table helper** — showing Tamriel Trade Centre prices in the add-on
  details — is deferred until the game profiles are in place.
- **Enable/disable add-ons** by editing `AddOnSettings.txt` from the Installed
  view, instead of only installing and removing folders.
- **KDE/GNOME theming:** outside Omarchy there is no theme file to follow, so
  the app uses its dark fallback palette with the `#FFD60A` accent; it does not
  read KDE or GNOME color schemes.
- **Other distributions:** apt, dnf, zypper and Nix packages after the Arch
  recipe is stable.

## Attribution and license

Licensed under Apache-2.0, Copyright 2026 UriX3. Starter files from the
Omarchy app templates (Omacut, Monologue and the other Omarchy apps) are
Copyright (c) David Heinemeier Hansson under the MIT license; that attribution
is retained in `LICENSE`, along with the Omacut portal picker attribution.
