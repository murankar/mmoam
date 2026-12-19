# MMO Addon Manager

![MMO Addon Manager shell](screenshot.png)

A small, keyboard-first Omarchy app for managing Elder Scrolls Online add-ons.
It delivers the window shell, settings, first-launch gate, ESO folder
detection, the searchable mmoui add-on catalog, multi-select installation, and
an Installed view with update detection, user-initiated updates, backed-up
removal and a dependency resolver with a confirm/decline dialog, plus a
Backups view for whole-folder SavedVariables snapshots and their restore.

MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0.

## Settings

On first launch a modal gate sends you to Settings: choose the ESO `AddOns`
folder (both `live` and `liveeu` are supported) and a backup folder, then Save.
Settings are written atomically to `~/.config/mmoam/settings.json`.

Detected Steam/Wine add-on folders are offered as buttons. Steam libraries are
found under `~/.local/share/Steam`, `~/.steam/steam`, `~/Steam` and the extra
paths in `steamapps/libraryfolders.vdf`. Selecting one fills the fields; nothing
is applied without Save. Directory pickers use the XDG desktop portal.

## Catalog and installs

Browse fetches the public `api.mmoui.com/v3/game/ESO` file list and category
list without authentication. Results can be searched by name or author,
filtered by category and by installed state, and several add-ons can be
selected at once. The catalog is cached under `~/.cache/mmoam/` (`index.json`,
`categories.json`, `details/<UID>.json`, `downloads/`) and considered stale
after 24 hours. Refresh uses the button or `Ctrl+R`; a failed refresh keeps the
cached catalog and shows the error in the window.

Each install downloads `UIDownload` from the add-on's filedetails, verifies its
MD5 against `UIMD5` (case-insensitively), unpacks into a staging directory
inside AddOns, validates the expected `UIDir` folders, then renames them into
place. Existing folders are backed up until the replacement is in place and
restored if a move fails. Zip entries with `..`, absolute paths, links or
special files are rejected. Items move through queued → downloading →
verifying → extracting → staged → done/failed independently, so one failure
does not stop the others. Nothing is moved into AddOns until dependencies have
been read from the staged manifests and the user has answered the dialog.
Add-ons are detected as installed by their `UIDir` folders on startup and
after each install.

### Add-on dependencies

mmoui's filedetails do not carry `DependsOn`, so dependencies are read from the
manifest of each archive *after* MD5 verification and extraction into staging.
The resolver walks `DependsOn` transitively (matching folder or manifest title
case-insensitively, honouring `>=` constraints and ignoring
`OptionalDependsOn`), and missing libraries are staged from the catalog before
the dialog opens — including dependencies of dependencies. Cycles are cut by a
visited set. The dialog lists what is already installed, what will be added and
names that are not in the catalog. "Install with dependencies" moves libraries
first; "Install without dependencies" still installs the requested add-ons but
shows a warning, and the Installed view keeps a "Missing dependency" badge
with an Install dependencies action. Escape cancels everything and removes
staging; Enter accepts. An install with no missing dependencies proceeds
without a dialog.

## Installed add-ons, updates and removal

The Installed view rescans `<AddOnsDir>` on launch, after every install, update
and removal, and when the catalog refreshes. Each folder is read from its
`<Folder>.txt` manifest (`.xml` and `.addon` are accepted too); a folder with no
manifest is still listed as unknown/invalid. A catalog `UIDir` may own several
folders, so those are shown as one row with a folder list; a folder that matches
nothing in mmoui is shown as unknown. Search matches title, author and folder,
and "Updates only" narrows the list to add-ons with a new release.

mmoui's `UIVersion` is the source's canonical version. The installed
manifest's `Version` is trimmed and compared first as text, then as
numeric/alphabetic tokens (`2.0` equals `2.00`), so `2.0 r43` is a different
release from `2.0`. A difference is reported as "installed → available"; this
is deliberately conservative: ESO manifests often carry a more verbose local
version than the catalog, and a difference means a different release, not
necessarily a downgrade. Nothing is ever updated automatically.

Update and Update all are explicit user actions. They reuse the install
pipeline (details, MD5, staging, `UIDir` validation, rename into place), but
before replacing anything they move the old folders to
`<backupDir>/addons/<timestamp>/<folder>/` and write a `manifest.json` listing
the UID, folders, kind (`update` or `remove`) and UTC time. Removal asks for
confirmation first, backs up the same way, then deletes the folders from
AddOns. If a backup cannot be made, removal is aborted and nothing is deleted.
SavedVariables in the live SavedVariables folder are left untouched.

## Backups and restore

The Backups view lists every dated directory under `<backupDir>/addons` and
`<backupDir>/savedvars`, newest first, with a type badge, a locale-formatted
date, the add-ons or file count inside, and Restore and Delete actions. "Back
up now" (or `B`) takes a snapshot of the whole
`<ESO server>/SavedVariables` folder — recursively — plus `AddOnSettings.txt`,
into `<backupDir>/savedvars/<epoch-ms>/`. Its `manifest.json` records the
server directory, a UTC timestamp, the add-ons whose declared
`SavedVariables` / `SavedVariablesPerCharacter` variables map to `.lua` files
in the snapshot, and an `unmappedFiles` list. Nothing is ever overwritten: a
second snapshot in the same millisecond gets a numeric suffix, and files are
copied to staging and renamed into place. The work runs on a worker thread,
so a large SavedVariables folder never blocks the window.

Restoring asks first and spells out which add-ons own the files, which of them
are missing from AddOns, which missing ones can be reinstalled from mmoui,
and that the game must be closed. It refuses outright with an in-window error
while The Elder Scrolls Online is running. Before any file is replaced, the
current SavedVariables are saved as a new `pre-restore` snapshot, so a restore
can always be undone. The old folder is moved aside and the new one swapped in
with a rollback on failure; missing add-ons are then handed to the normal
install pipeline, including the dependency dialog. An add-on absent from the
catalog is reported but its files are still restored. Add-on backups from
updates and removals can be restored too: current versions are backed up
first, then the saved folders are copied back into AddOns. Delete removes
only the chosen dated directory and refuses paths outside `<backupDir>`.

### Build dependencies

Qt 6 Core, Network, Concurrent, Qml, Quick, QuickControls2, DBus and Svg come
with Omarchy's `qt6-base`, `qt6-declarative` and `qt6-svg` packages. Archive
handling uses **libarchive** linked directly (`archive.h`, `libarchive.so`).
`pacman -Qo /usr/bin/bsdtar` shows libarchive is already present on Omarchy
(it is a dependency of pacman in Arch's base install), so no `unzip`, `7z`,
`bsdtar` subprocess or Python is needed at run time. HTTPS uses Qt Network.

The look harness can feed fixtures without touching real settings:
`MMOAM_CONFIG_DIR` overrides the settings directory, `XDG_CACHE_HOME` relocates
`~/.cache/mmoam` and `MMOAM_API_BASE` replaces the mmoui endpoint (used to
check the failed-refresh state with an unreachable server).

## Shortcuts

| Key | Action |
| --- | --- |
| `?` | Show or hide the shortcuts |
| `Q` | Quit |
| `Ctrl+,` | Open Settings |
| `1`–`5` | Switch sections |
| `Space` | Toggle selection of the current add-on (Browse) |
| `Return` | Install the selected add-ons (Browse) |
| `Ctrl+R` | Refresh the catalog (Browse) or rescan installed add-ons (Installed) |
| `Space` | Toggle selection (Browse) or the updates-only filter (Installed) |
| `Return` | Install selected (Browse) or update all (Installed) |
| `Return` | Confirm "Install with dependencies" in the dependency dialog |
| `Escape` | Cancel the dependency dialog (nothing is installed) |
| `U` | Update the selected add-on (Installed) |
| `Delete` | Ask before removing the selected add-on (Installed) |
| `B` | Back up SavedVariables (Backups) |
| `R` | Refresh the backup list (Backups) |
| `A` | About this app |
| `Escape` | Dismiss a dialog |

## Development

`bin/build` compiles the app; `bin/test` runs the Qt tests offscreen. The
tests use temporary config directories, fake homes, a local `QTcpServer` for
the catalog and downloads, and real zip fixtures written with libarchive. The
icon is
`share/mmoam.svg` (an angular Ayleid arch shaped like an M, with an accent
keystone).

Licensed under Apache-2.0, Copyright 2026 UriX3. Starter files from the
Omarchy app templates (Omacut, Monologue and the other Omarchy apps) are
Copyright (c) David Heinemeier Hansson under the MIT license; that attribution
is retained in `LICENSE`, along with the Omacut portal picker attribution.
