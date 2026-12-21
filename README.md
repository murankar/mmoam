<p align="center">
  <img src="share/mmoam.svg" alt="MMO Addon Manager" width="96">
</p>

# MMO Addon Manager

![Browse view with a sample add-on catalog](docs/screenshots/browse.png)

MMO Addon Manager (`mmoam`) is a small, keyboard-first desktop app for managing
**The Elder Scrolls Online** add-ons. It browses the public mmoui catalog,
installs and updates add-ons, resolves their dependencies, removes them with a
backup, and snapshots your SavedVariables. It is a native Linux alternative to
the existing ESO add-on managers, with a keyboard workflow.

Highlights:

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

MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0.

v1 is ESO-only. A World of Warcraft profile is planned as the second game; see
[Roadmap](#roadmap).

## Version

**Current version: 0.1.0** — the first release.

0.1.0 includes the milestone set marked **Done (M2–M8)** in the
[Roadmap](#roadmap):

- The window shell, the settings view and the first-launch setup gate.
- Catalog browse and install, with add-on details panes.
- The Installed view, with update detection against mmoui's `UIVersion`.
- The dependency resolver, with a confirm/decline dialog before install.
- SavedVariables and add-on backups, and restore with a safety snapshot.
- The Help view, and customizable keybindings.
- Dependency-aware removal, and optional PTS server support.
- The native TTC price-table updater — work in progress; its section is greyed
  out as **Coming soon** in the current UI (see [Lookup](#lookup)).
- Packaging for Arch (`.pkg.tar.zst`), Debian/Ubuntu (`.deb`) and
  Fedora/openSUSE (`.rpm`), plus a Flatpak manifest that builds from this
  checkout, plus the documentation.

## Features

- Searchable, cached browse view over the public mmoui ESO file and category
  lists, with multi-select installs, checksum-verified downloads and safe
  archive extraction.
- A master–detail pane in Browse and Installed: click a row or press `D`/Enter
  to see the ESOUI image, metadata, a BBCode-to-plain-text description and a
  collapsible changelog. Details are cached on disk, so opened add-ons keep
  working offline; a missing image falls back to the app icon.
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
  Every binding can be changed in Settings and is listed in the Help view.
- Extraction-safe removal: add-ons needed by others cannot be removed, and
  libraries left unused by a removal are offered up with a backed-up cleanup.

## The views

### Browse

![Browse view with the mmoui add-on catalog](docs/screenshots/browse.png)

Searches by name or author, filters by category and installed state, and
selects several add-ons at once. `Space` toggles the current row, `Return`
installs the selection, `Ctrl+R` refreshes the catalog. The right-hand details
pane (`D`) opens for the selected row: its image loads asynchronously with an
app-icon fallback, and its description and changelog are converted from ESOUI
BBCode into selectable plain text. Arrow keys move the list selection and
update the pane; `Enter` on a focused row opens it and `Escape` closes it. The
pane also has Install (disabled for an already-installed add-on) and **View on
ESOUI** actions. Each download is verified against its MD5, unpacked into a
staging directory inside AddOns, and only moved into place after the dependency
dialog is answered.

### Installed

![Installed add-ons](docs/screenshots/installed.png)

Lists every folder in AddOns, merging folders that share one catalog `UIDir`.
Add-ons installed by other managers are tracked like any other: folders with
no catalog UID appear as ordinary unknown-source rows with
no special indicator, and can be refreshed, updated and removed. "Updates
only" narrows the list to releases that differ from mmoui's `UIVersion`. `U`
updates the selected add-on, `Delete` asks before backing up and removing it,
`Return` updates all. Missing dependencies get a badge and an
Install dependencies action. Clicking a row (or `D`) opens the same details
pane: it prefers catalog data when the folder matches a UID, and otherwise
shows only the local manifest's Description, with no image.

### Backups

![Backups view with dated snapshots](docs/screenshots/backups.png)

Lists every dated snapshot under the chosen backup folder, newest first, with a
type badge, a locale-formatted date and Restore/Delete actions. `B` takes a new
SavedVariables snapshot, `R` refreshes the list. Restore explains what will be
replaced and which missing add-ons can be reinstalled before doing anything.

### Help

![Help view with the keyboard shortcut table](docs/screenshots/help.png)

The Help view has three read-only sections. **Keyboard shortcuts** is a table
of every action and its current binding, grouped by scope (Global, Browse,
Installed, Backups); it reads the same registry as Settings, so a rebind shows
up immediately. **How removal works** states the rules below. **Paths** shows
the detected AddOns folder, any other detected server, the typical path for
your platform, the SavedVariables folder and the chosen backup folder — each
selectable, with a Copy button.

### Settings, About, shortcuts

![Settings view with detected locations and key bindings](docs/screenshots/settings.png)

Settings detects ESO folders (shown as **Live NA** for `live`, **Live EU** for
`liveeu`, and **PTS** for `pts` once **Enable PTS** is on; the switch is off by
default), edits the AddOns, backup and server folders, and saves atomically.
On Linux the game runs through Steam/Proton, so the app looks in the Steam
library roots (read from `libraryfolders.vdf`, so libraries on other disks are
found too) and in a plain Wine `Documents` folder. On Windows the native
install puts ESO in your **Documents** folder, so the app looks there —
`<Documents>\Elder Scrolls Online\live\AddOns` — following the folder even when
Windows has redirected it to OneDrive. With **Enable PTS** on, the sibling `pts` folder
is offered in the server combo and `pts/AddOns`, `pts/SavedVariables` and
`pts/AddOnSettings.txt` are managed exactly like `live`/`liveeu`; turning the
switch off falls back to the `live` server folder. Until a permanent choice
exists, enabling PTS asks whether to copy the current add-ons, `SavedVariables`
and `AddOnSettings.txt` into `pts` — the current folder is never modified, and
a non-empty `pts` folder is never overwritten — then, after a successful copy,
whether to switch the app to PTS. Both dialogs have a **Make this a permanent
choice (undo in Settings)** checkbox that stores the answer immediately and
applies it silently on later enables; **Reset PTS choice** (shown only when a
permanent choice exists) restores the prompts. Its **Key bindings** section
lists every action; **Rebind** captures a new combination (Escape cancels),
conflicts are refused with an explanation, and **Reset**/**Reset all** restore
defaults. Changes are saved to `settings.json` at once and take effect without
a restart. The About view shows the attribution, version and a site link; `A`
opens the About dialog. `?` opens the shortcut overlay. `7` opens the Lookup view
directly (also rebindable as *Go to Lookup*). `--version` prints `mmoam 0.1.0` and
`--help` prints usage; neither needs a display.

![About view](docs/screenshots/about.png)

### Lookup

**Status: work in progress (not ready).** In the production UI the Lookup
section is greyed out as **Coming soon** with its controls disabled, while the
TTC backend remains in the project. The only native part is the price-table
download; it still needs verification because the TTC endpoint rate-limited us
(HTTP 429) and must be re-checked after 2026-12-20 (~24 h from 2026-12-19
19:18 UTC). The native updater is not verified end to end. The addon itself
works in-game — the SavedVariables are written and the price table is read by
the addon; the stale price table is the pain point.

**Uploads are deliberately out of scope for now.** TTC's web upload posts to
public web-client endpoints (e.g. `/api/PC/Trade/PostAutoRecordedEntry`) but is
gated by Google reCAPTCHA, so a headless native uploader cannot obtain a token
legitimately and we will not bypass it. `Client.exe` remains the sanctioned
uploader. Deferred options: keep the official TTC client under Wine, open TTC's
WebClient page in the browser for a manual upload, or embed a web view (Qt
WebEngine).

The sidebar's **Lookup** section (index 6, shortcut `7`) keeps Tamriel Trade
Centre price tables fresh. Controls sit at the top: **Mode** (Off / While MMO
Addon Manager is open / Persistent), update interval in seconds (default 21600
= 6 hours; clamped to 900–86400, i.e. 15 minutes–24 hours), auto-off hours
(default 6, 0 = never), region (NA / EU / NA and EU) and **Update now**. The
updater downloads price tables from the public TTC endpoints for the selected
region, extracts only `PriceTable*.lua` entries (strict allowlist; rejected
entries are logged with their pathname), atomically replaces them inside
`<AddOns>/TamrielTradeCentre/`, and refuses to run while ESO is running. A
region whose existing price table is younger than the interval is skipped
without downloading; TTC rate-limits (HTTP 429) rapid downloads and publishes
about once a day, so failed downloads trigger an exponential backoff starting
at the interval and capped at 1 hour, reset on success. The price and trader
searches read SavedVariables on demand when a search starts, never on a timer,
so results reflect the game data as of that search (files are re-read only when
they changed on disk). It never touches
add-on source files, `Client/` or SavedVariables. The bottom of the view shows
the service state, status message and a read-only log pane.

Persistent mode uses the systemd user service `mmoam-ttc.service`
(`share/mmoam-ttc.service`, installed to `lib/systemd/user` under the
install prefix, i.e. `/usr/lib/systemd/user`) running `mmoam --ttc-headless`
without a window or display. The on/off control uses `systemctl --user` (no
sudo).
On Windows there is no systemd, so the same job is done by a **Scheduled
Task** created with `schtasks.exe`: one per-user task that runs
`"<path to mmoam.exe>" --ttc-headless` at logon, is started on demand when
you switch persistent mode on, and is deleted again when you switch it off.
Auto-off stops the service after the configured hours; opening mmoam touches a
heartbeat that resets the deadline. If the service was stopped when mmoam
opens, it shows as off and is not silently restarted. The updater is a
clean-room implementation from public TTC formats only; it does not use the
community `Linux_Tamriel_Trade_Center.sh` script, which remains unmodified and
keeps working.

## Focus and navigation

The sidebar owns the keyboard when the app opens: Up/Down move the highlighted
item and Enter opens it while focus stays on the sidebar. **Ctrl+Right** (the
rebindable *Focus content* action) moves focus into the right pane's search
field or list; **Escape** brings it back to the sidebar. Number shortcuts
still work silently but are no longer printed on the sidebar.

## Removal rules

Removing an add-on is always explicit. If another installed add-on lists it in
`DependsOn` (folder name or Title, case-insensitive), removal is **hard
blocked** and the dialog names the dependents — there is no override and
nothing is changed. Otherwise the usual confirmation backs each add-on folder
up before deleting it from AddOns. After the removal, libraries that were
needed only through the removed add-on are collected transitively; if any are
left with no remaining dependent, a dialog offers **Remove them too** (each is
backed up and removed through the same safe path) or **Keep them**. Every
outcome, including a kept library, is explained in the status line.

## Installation

The app is built and packaged from this checkout. There is no binary release
and no AUR, Flathub or Nix package yet — pick the format that matches your
distribution below. The Flatpak manifest exists in the repository and builds,
but it is not published to any remote.

### Arch / Omarchy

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

### Debian / Ubuntu

The `.deb` is built with CMake CPack from the same `install()` rules the Arch
recipe uses, so the file layout is identical in all three formats.

```sh
bin/package                  # builds the app, then cpack DEB and RPM
```

The package lands in `build/packages/`:

```sh
sudo apt install ./build/packages/mmoam_0.1.0_amd64.deb
```

`cpack -G DEB` can also be run directly from the build directory. Building
the `.deb` needs no extra tooling.

### Fedora / openSUSE

The `.rpm` comes from the same `bin/package` run and the same `install()` rules:

```sh
bin/package                  # builds the app, then cpack DEB and RPM
```

The package lands in `build/packages/`:

```sh
sudo dnf install ./build/packages/mmoam-0.1.0-1.x86_64.rpm
```

`cpack -G RPM` can also be run directly from the build directory. Building the
`.rpm` needs `rpmbuild`; `bin/package` skips the RPM generator when `rpmbuild`
is not installed. The `.rpm` was test-installed on Fedora 45: the package
installs with `dnf`, the binary reports `mmoam 0.1.0`, and the TTC user unit
lands in `/usr/lib/systemd/user/mmoam-ttc.service`, where
`systemctl --user cat mmoam-ttc.service` finds it.

### Flatpak

**Buildable from this repository, not published yet.** There is no Flathub
listing and no remote to install from — the manifest in
[`packaging/flatpak/`](packaging/flatpak/) builds the app from this checkout,
for the immutable systems the roadmap cares about (Bazzite, Silverblue,
Kinoite, Aurora, Bluefin). It has been built and installed locally as
`com.uritechlab.mmoam` 0.1.0.

The app ID is **`com.uritechlab.mmoam`** and it uses the KDE runtime
(`org.kde.Platform//6.11`), which already carries the Qt 6 stack the app
needs. Building requires `flatpak-builder` and the runtime and SDK:

```sh
sudo pacman -S flatpak-builder                 # Arch; flatpak itself is required too
flatpak install --user flathub \
    org.kde.Platform//6.11 org.kde.Sdk//6.11

flatpak-builder --install --user --force-clean \
    build-flatpak packaging/flatpak/com.uritechlab.mmoam.json
flatpak run com.uritechlab.mmoam
```

The `--user` install needs a **user-level** `flathub` remote; if your
`flathub` remote is system-level only, add one:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/
```

`cmake` and `ninja` come from the SDK, so the build happens inside the
Flatpak sandbox and needs no host build tools.

The Flatpak gets filesystem access to your home directory, because the app
detects Elder Scrolls Online through Steam's `libraryfolders.vdf` — Steam
libraries are often on a different disk, which no fixed list of allowed paths
could cover — and because the backup folder is a free-text field that defaults
to your home directory. The app's own settings, catalog cache and TTC log
stay inside the Flatpak's private `~/.var/app/com.uritechlab.mmoam` directory.

Persistent TTC mode needs a systemd user unit on the host, because systemd
does not read unit files from inside a Flatpak; see
[`packaging/flatpak/README.md`](packaging/flatpak/README.md) for the exact
unit and the full list of permissions and their reasons.

### Windows (portable zip)

There is **no installer** — the app ships as a portable zip that you unzip
anywhere and run. Nothing is written to `Program Files` and nothing is
installed on the machine.

To use a build someone handed you: unzip the archive (for example into
`C:\Tools\mmoam`) and run **`mmoam.cmd`**.

```bat
:: the layout after unzipping
mmoam\
  mmoam.cmd        <- run this
  mmoam.exe
  portable
  Qt6*.dll, platforms\, qml\, styles\
  data\            <- created on first run
```

Everything the app writes stays inside that folder: `data\config` holds the
settings, `data\state` the log and the TTC state, and `data\cache` the
add-on catalog. The add-ons themselves are still installed into Elder
Scrolls Online's `AddOns` folder, which the app finds in your Documents
folder.

To build the zip yourself, on a Windows machine with Qt 6 and a compiler
installed, the tested setup is an **MSYS2 UCRT64** shell (Qt 6.12.1, gcc
16.2, CMake and Ninja):

```sh
cmake -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build
powershell -ExecutionPolicy Bypass -File packaging/windows/package-windows.ps1
```

The archive lands in `build\packages\mmoam-0.1.0-windows-x86_64.zip` (50.7 MB;
1410 files, 135 MB unzipped). The script deploys the Qt runtime with
`windeployqt` and bundles the MinGW runtime, so the zip needs neither Qt nor
MSYS2 on the target machine. See
[`packaging/windows/README.md`](packaging/windows/README.md) for the options
and the details.

**The zip has been built and tested on Windows**: on a clean `PATH` without
MSYS2, every import resolves, `mmoam.exe --version` prints `mmoam 0.1.0`, the
window starts, and `mmoam.cmd` creates `data\config`, `data\state` and
`data\cache`.

### Dependencies

The package manager pulls the runtime dependencies in; you do not install them
by hand.

- **Arch / Omarchy** — `qt6-base`, `qt6-declarative`, `qt6-svg`,
  `qt6-wayland`, `libarchive` (from the PKGBUILD's `depends`).
- **Debian / Ubuntu** — the `.deb` declares a `Depends` on the Qt 6 runtime
  libraries and `libarchive`: `libqt6core6t64` (or `libqt6core6`),
  `libqt6gui6`, `libqt6network6`, `libqt6qml6`, `libqt6quick6`,
  `libqt6quickcontrols2-6`, `libqt6dbus6`, `libqt6svg6`,
  `libqt6waylandclient6` and `libarchive13t64` (or `libarchive13`). On a
  Debian host the shared libraries are resolved by `dpkg-shlibdeps`, which
  fills in their exact versions; the hand-written list above is the
  fallback for build hosts without `dpkg-deb`.
- **Fedora / openSUSE** — the `.rpm` declares `Requires` on `qt6-qtbase`,
  `qt6-qtdeclarative`, `qt6-qtsvg`, `qt6-qtwayland` and `libarchive`.
- **Flatpak** — nothing to install on the host beyond the runtime and SDK;
  the app and its Qt 6 and libarchive dependencies come from
  `org.kde.Platform//6.11`.
- **Windows (portable zip)** — nothing to install: the archive carries the
  Qt 6 runtime, the platform plugin and the QML modules with it. Building
  the zip needs Qt 6 and a compiler on the build machine.

These distro package names are best-effort per distribution and may need
adjusting for your release.

### Not available yet

AppImage and Nix packages are planned but do not exist yet — there is nothing
to install from those channels at the moment. See
[Roadmap](#roadmap) for the intended order.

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

## Files and settings

| Location | Contents |
| --- | --- |
| `~/.config/mmoam/settings.json` | `addonDir`, `backupDir`, `serverDir` (`live`/`liveeu`/`pts`), `setupComplete`, `ptsEnabled` (off by default) and the PTS dialog defaults `ptsCopyDefault` (`copy`/`skip`/empty) and `ptsSwitchDefault` (`switch`/`stay`/empty), written as soon as a dialog's permanent-choice box is ticked. TTC keys: `ttcMode` (`off`/`whileOpen`/`persistent`), `ttcIntervalSeconds` (default 21600 = 6 h, clamped 900–86400), `ttcAutoOffHours` (default 6, 0 = never) and `ttcRegion` (`na`/`eu`/`both`). Written atomically; the rest is applied only on Save. |
| `~/.cache/mmoam/` | `index.json`, `categories.json`, `details/<UID>.json` and `downloads/<UID>.zip`; the catalog is considered stale after 24 hours. |
| `~/.local/state/mmoam/mmoam.log` | Application log: one line per event (`2026-12-20 14:31:02.123 [WARN] mmoam.ttc: message`). It rotates at 1 MB and keeps two older generations (`mmoam.log.1`, `mmoam.log.2`). Set `MMOAM_DEBUG=1` to also record debug lines. |
| `~/.local/state/mmoam/ttc.log` | TTC updater log; its sibling `ttc-heartbeat` records the last time mmoam was open so persistent mode can auto-off after `ttcAutoOffHours` without activity. |
| `<backupDir>/savedvars/<epoch-ms>/` | `SavedVariables/` (the whole tree), `AddOnSettings.txt` and `manifest.json` with the UTC time, server directory, owning add-ons and unmapped files. |
| `<backupDir>/addons/<epoch-ms>/` | The backed-up `<folder>/` trees plus `manifest.json` with UID, folders, kind (`update` or `remove`) and UTC time. |

The state directory above is `MMOAM_STATE_DIR` when that variable is set, and
the executable's own directory when a file named `portable` sits next to the
executable (portable mode). On Windows the default is
`%LOCALAPPDATA%\mmoam`.

The cache directory above is `MMOAM_CACHE_DIR` when that variable is set, and
`QStandardPaths::CacheLocation` otherwise — `~/.cache/mmoam` on Linux and
macOS, `%LOCALAPPDATA%\mmoam\cache` on Windows. `XDG_CACHE_HOME` moves it on
Linux and macOS only; Qt never reads that variable on Windows, which is why
the Windows portable build sets `MMOAM_CACHE_DIR` instead.

A refresh failure keeps the cached catalog and shows the error in the window.
A snapshot made immediately before a restore is labelled `pre-restore`, so a
restore can always be undone. Delete removes only the chosen dated directory
and refuses paths outside the backup folder.

## Shortcuts

Every key below is a default. Open Settings → Key bindings to change any of
them; the Help view shows the current bindings. Single-key shortcuts are off
while a text field or dialog has focus. Escape also returns focus from the
content pane to the sidebar.

| Key | Action | Scope |
| --- | --- | --- |
| `?` | Shortcuts overlay | Global |
| `Q` | Quit | Global |
| `Ctrl+,` | Open Settings | Global |
| `A` | About this app | Global |
| `Up` / `Down` / `Enter` | Move sidebar selection / open view | Global |
| `Ctrl+Right` | Focus content (changeable) | Global |
| `D` | Show/hide add-on details (changeable) | Global |
| `Up` / `Down` / `Enter` (row selection) | Move the list selection / open details | Browse, Installed |
| `Escape` | Back to sidebar (also cancels dialogs) | Global |
| `1`–`7` | Browse / Installed / Backups / Settings / About / Help / Lookup (silent) | Global |
| `Space` (Browse) | Toggle selection | Browse |
| `Return` (Browse) | Install selected add-ons | Browse |
| `Ctrl+R` (Browse) | Refresh the catalog | Browse |
| `Space` (Installed) | Toggle the updates filter | Installed |
| `Return` (Installed) | Update all | Installed |
| `U` (Installed) | Update the selected add-on | Installed |
| `Delete` (Installed) | Ask before removing the selected add-on | Installed |
| `Ctrl+R` (Installed) | Rescan installed add-ons | Installed |
| `B` (Backups) | Back up SavedVariables now | Backups |
| `R` (Backups) | Refresh the backup list | Backups |
| `Return` (dependency dialog) | Install with dependencies | Dialog |
| `Escape` (dependency dialog) | Cancel; nothing is installed | Dialog |

## Backups and restore

"Back up now" (`B`) copies the whole `<server>/SavedVariables` folder and
`AddOnSettings.txt` into a new, never-overwritten dated directory. `<server>`
follows the configured AddOns folder, so with PTS selected both backup and
restore target `pts/SavedVariables` and `pts/AddOnSettings.txt`. The
manifest maps each add-on's declared `SavedVariables` /
`SavedVariablesPerCharacter` names to files in the snapshot and records files
that match no add-on. The copy runs on a worker thread.

Restoring asks first: it names the add-ons that own the saved files, which are
missing, which missing ones can be reinstalled from mmoui, and which cannot.
**Close The Elder Scrolls Online before restoring** — on Linux the app
refuses to restore while the game is running. On Windows it cannot tell
whether the game is running, so it never blocks the restore and says so
instead of pretending to check; close the game yourself. Current
SavedVariables are saved as a new `pre-restore` snapshot before any file is
replaced; the old folder is moved aside and swapped back in if the restore
fails. Missing add-ons are then sent
through the normal install pipeline, including the dependency dialog. Add-on
backups from updates and removals restore the same way: current versions are
backed up before the saved folders are copied back.

## Roadmap

- **Done (M2–M8):** window shell, settings and first-launch gate, catalog
  browse and install, add-on details panes, Installed view with update
  detection, dependency resolver, SavedVariables and add-on backups with
  restore, Help view, customizable keybindings, dependency-aware removal,
  optional PTS server support, native TTC price-table updater, packaging
  (Arch, `.deb`, `.rpm`) and docs.
- **World of Warcraft** as a second game profile alongside ESO.
- **Enable/disable add-ons** by editing `AddOnSettings.txt` from the Installed
  view, instead of only installing and removing folders.
- **KDE/GNOME theming:** outside Omarchy there is no theme file to follow, so
  the app uses its dark fallback palette with the `#FFD60A` accent; it does not
  read KDE or GNOME color schemes.
- **Other distributions and package formats:** `.rpm` and `.deb` are done —
  CMake CPack builds both from the same install rules as the Arch recipe (see
  [Installation](#installation)); the dependency lists are
  best-effort per distro. The **Flatpak manifest is written** and lives in
  [`packaging/flatpak/`](packaging/flatpak/) — it builds from this checkout
  as `com.uritechlab.mmoam` on `org.kde.Platform//6.11`, and has been built
  and installed locally as `com.uritechlab.mmoam` 0.1.0, but it is **not
  published to Flathub or any remote**, so there is nothing to install yet.
  Next is publishing it (and then optionally AppImage as a universal
  fallback, and Nix packages). On immutable systems, persistent TTC mode
  would run a systemd user unit from `~/.config/systemd/user` whose
  `ExecStart` is
  `flatpak run --command=mmoam com.uritechlab.mmoam --ttc-headless`; the
  Flatpak needs filesystem access to the ESO AddOns path.
- **Windows support:** the Qt 6/C++ core is portable, and the app compiles and
  starts on Windows. **ESO path detection is done**: on Windows the app looks
  in the **Documents** known folder for
  `Elder Scrolls Online\{live,liveeu,pts}\AddOns`, following the folder even
  when Windows has redirected it to OneDrive. **The TTC background service is
  done too**: on Windows persistent mode uses a Scheduled Task
  (`schtasks.exe`) that runs `mmoam --ttc-headless` at logon, instead of the
  systemd unit the Unix build uses. The installer also follows the Windows
  file-name rules (reserved device names, forbidden characters) and keeps
  extracted files writable, because Windows maps a missing write bit to the
  read-only attribute. **The portable zip is built and tested**:
  `packaging/windows/package-windows.ps1` produced
  `mmoam-0.1.0-windows-x86_64.zip` on a Windows VM (MSYS2 UCRT64, Qt 6.12.1,
  gcc 16.2); the `mmoam.cmd` launcher keeps the settings, the state and the
  catalog cache next to the executable, so the folder can be moved anywhere.
  On a clean `PATH` without MSYS2 every import resolves, `--version` prints
  `mmoam 0.1.0`, the window starts and the launcher creates the `data` tree.
  **Not verified yet**: the Scheduled Task command lines and the logon
  trigger on a real install.
  **Still to do**: Windows CI.

## Attribution and license

Licensed under Apache-2.0, Copyright 2026 UriX3. Starter files from the
Omarchy app templates (Omacut, Monologue and the other Omarchy apps) are
Copyright (c) David Heinemeier Hansson under the MIT license; that attribution
is retained in `LICENSE`, along with the Omacut portal picker attribution.
