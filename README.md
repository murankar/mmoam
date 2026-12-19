# MMO Addon Manager

![MMO Addon Manager shell](screenshot.png)

A small, keyboard-first Omarchy app for managing Elder Scrolls Online add-ons.
Milestone 1 delivers the window shell, settings, first-launch gate and ESO
folder detection; Browse, Installed and Backups are placeholders for later
milestones.

MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0.

## Settings

On first launch a modal gate sends you to Settings: choose the ESO `AddOns`
folder (both `live` and `liveeu` are supported) and a backup folder, then Save.
Settings are written atomically to `~/.config/mmoam/settings.json`.

Detected Steam/Wine add-on folders are offered as buttons. Steam libraries are
found under `~/.local/share/Steam`, `~/.steam/steam`, `~/Steam` and the extra
paths in `steamapps/libraryfolders.vdf`. Selecting one fills the fields; nothing
is applied without Save. Directory pickers use the XDG desktop portal.

## Shortcuts

| Key | Action |
| --- | --- |
| `?` | Show or hide the shortcuts |
| `Q` | Quit |
| `Ctrl+,` | Open Settings |
| `1`–`5` | Switch sections |
| `A` | About this app |
| `Escape` | Dismiss a dialog |

## Development

`bin/build` compiles the app; `bin/test` runs the Qt tests offscreen. The
tests use temporary config directories and fake homes. The icon is
`share/mmoam.svg` (an angular Ayleid arch shaped like an M, with an accent
keystone).

Licensed under Apache-2.0, Copyright 2026 UriX3. Starter files from the
Omarchy app templates (Omacut, Monologue and the other Omarchy apps) are
Copyright (c) David Heinemeier Hansson under the MIT license; that attribution
is retained in `LICENSE`, along with the Omacut portal picker attribution.
