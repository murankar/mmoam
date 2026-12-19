# MMO Addon Manager

![MMO Addon Manager shell](screenshot.png)

A small, keyboard-first Omarchy app for managing Elder Scrolls Online add-ons.
Milestone 2 delivers the window shell, settings, first-launch gate, ESO folder
detection, the searchable mmoui add-on catalog and multi-select installation.
Installed and Backups views are placeholders for later milestones.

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
verifying → extracting → done/failed independently, so one failure does not
stop the others. Add-ons are detected as installed by their `UIDir` folders on
startup and after each install.

### Dependencies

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
| `Ctrl+R` | Refresh the add-on catalog (Browse) |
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
