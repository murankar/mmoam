# Flatpak packaging for mmoam

**Not published.** This directory holds a Flatpak manifest that builds the app
from this checkout; it has been built and installed locally as
`com.uritechlab.mmoam` 0.1.1, and it has been built and smoke-tested on the
**Debian 13** (trixie) and **Fedora 45** VMs. There is no Flathub listing, no
remote, and no binary release yet — see the [Flatpak section in the installation docs](../../docs/installation.md#flatpak)
for the user-facing wording.

| | |
| --- | --- |
| App ID | `com.uritechlab.mmoam` |
| Runtime | `org.kde.Platform//6.11` |
| SDK | `org.kde.Sdk//6.11` |
| Command | `mmoam` |
| Manifest | [`com.uritechlab.mmoam.json`](com.uritechlab.mmoam.json) |
| Metainfo | [`com.uritechlab.mmoam.metainfo.xml`](com.uritechlab.mmoam.metainfo.xml) |

## Why the KDE runtime

The app is Qt 6 Quick (QML) plus C++17, linking Qt Core, Gui, Network,
Concurrent, Qml, Quick, QuickControls2, DBus, Svg and Wayland, plus
`libarchive`.

- **`org.kde.Platform` instead of `org.freedesktop.Platform` + a Qt6
  extension.** The KDE runtime already carries a complete Qt 6 stack, so the
  app needs no `org.freedesktop.Sdk.Extension.qt6` dependency and no
  `LD_LIBRARY_PATH` juggling around the extension's `usr/lib` layout. A
  freedesktop-runtime variant would need the Qt6 extension listed in
  `sdk-extensions` *and* in the module's `build-extensions`, and the Qt
  Quick/QML plugins still have to be picked up explicitly.
- **The app has no KDE dependency.** It uses a Material style and a dark
  fallback palette outside Omarchy, and it does not read KDE or GNOME colour
  schemes. The KDE runtime is a *packaging* choice, not a dependency: it is
  simply the runtime that already ships everything the app links against.
- **Branch `6.11`.** Confirmed present on the configured `flathub` remote
  (`flatpak remote-ls --runtime flathub` lists `org.kde.Platform` and
  `org.kde.Sdk` at `6.10` and `6.11`, plus the legacy `5.15-25.08`). `6.11`
  is the newest branch on the remote and carries a recent Qt 6; the upstream
  `org.kde.kate` manifest on Flathub pins the same branch. Bump to a newer
  branch when one appears; the manifest has no other version coupling
  besides `runtime-version` and `sdk`.

The freedesktop-runtime alternative (`org.freedesktop.Platform//25.08` +
`org.freedesktop.Sdk.Extension.qt6//25.08`) is viable but adds the Qt6
extension plumbing and buys nothing here.

## How the app-ID-named files are produced

A Flatpak's exported desktop file and icon must be prefixed with the app ID.
The manifest uses flatpak-builder's standard `rename-*` properties, the same
way the upstream Flathub `org.kde.kate` manifest does:

- `"rename-desktop-file": "mmoam.desktop"` — the CMake `install()` rules put
  `share/mmoam.desktop` into `/app/share/applications/`; flatpak-builder
  renames it to `com.uritechlab.mmoam.desktop` during the cleanup phase.
- `"rename-icon": "mmoam"` — the icon lands in
  `/app/share/icons/hicolor/scalable/apps/mmoam.svg` and is renamed to
  `com.uritechlab.mmoam.svg`. flatpak-builder also **rewrites the `Icon=`
  key** in the desktop file to the app ID, so the two stay in step.
- The metainfo is installed by `post-install` as
  `/app/share/metainfo/com.uritechlab.mmoam.metainfo.xml`. flatpak-builder
  looks for exactly that name (`<app-id>.metainfo.xml`), so no rename is
  needed and the `<launchable>` already names the right desktop file.

**The repo's `share/mmoam.desktop` is not renamed.** The Arch recipe, the
`.deb` and the `.rpm` all install it as `mmoam.desktop`; renaming it in the
repo would break them. Instead a `shell` source rewrites one line of the
*copy* inside the build tree:

```json
{ "type": "shell", "commands": ["sed -i 's/^Exec=mmoam %f$/Exec=mmoam/' share/mmoam.desktop"] }
```

The app accepts no file argument, so the `%f` field code is meaningless
inside a Flatpak; dropping it keeps the launcher clean. Everything else in
the desktop file (`Name`, `Comment`, the Danish translations,
`StartupWMClass=mmoam`) is kept as it is.

The `cleanup` list removes `/lib/systemd` — the CMake rules install the TTC
persistent-mode unit into `lib/systemd/user`, which becomes
`/app/lib/systemd/user`, where systemd will never look (see
[Persistent TTC mode](#persistent-ttc-mode)).

## Build

`flatpak-builder` is required and is not installed by default. On Arch:

```sh
sudo pacman -S flatpak-builder     # flatpak itself is already required
```

Then, from the repository root:

```sh
flatpak-builder --install --user --force-clean \
    build-flatpak packaging/flatpak/com.uritechlab.mmoam.json
flatpak run com.uritechlab.mmoam
```

The manifest builds from the local checkout (`"type": "dir"`, `"path":
"../.."`, resolved relative to the manifest's own directory), so there is no
tarball or git URL to fetch. `flatpak-builder` still needs the runtime and
SDK; if they are not installed it pulls them:

```sh
flatpak install --user flathub org.kde.Platform//6.11 org.kde.Sdk//6.11
```

The `--user` install needs a **user-level** `flathub` remote. If your
`flathub` remote is system-level only, `flatpak install --user` fails with
`No remote refs found for 'flathub'`; add one with:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/
```

On **Flatpak 1.16** (Debian 13) that URL fails with a missing Flathub GPG
key. Add the remote with the `flathub.flatpakrepo` descriptor instead, which
embeds the key:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
```

Newer Flatpak versions (Fedora 45 ships 1.18.6) usually already have the key
present, so the plain `repo/` URL works there.

**Low-memory machines:** the default parallel build can be OOM-killed while
compiling (`cc1plus` dies). On a 2 GB VM build single-threaded:

```sh
flatpak-builder --jobs=1 --install --user build-flatpak packaging/flatpak/com.uritechlab.mmoam.json
```

A 4 GB swapfile helps as well.

`flatpak-builder` runs the build inside the SDK sandbox, so `cmake` and
`ninja` come from `org.kde.Sdk` — no host build tools are needed.

This manifest has been built and installed here as `com.uritechlab.mmoam`
0.1.1 on `org.kde.Platform//6.11`; `flatpak run com.uritechlab.mmoam
--version` prints `mmoam 0.1.1`. The build needed no manifest changes: the
runtime provides all four QML imports the app uses, and `ldd` on
`/app/bin/mmoam` reports no missing libraries.

It was also built and smoke-tested on two other VMs:

| VM | flatpak | flatpak-builder |
| --- | --- | --- |
| Debian 13.8 (trixie) | 1.16.6 | 1.4.4 |
| Fedora 45 KDE | 1.18.6 | 1.4.12 |

Both used `org.kde.Platform//6.11` + `org.kde.Sdk//6.11`, and both passed the
checks in [Validation](#validation).

To build without installing:

```sh
flatpak-builder --force-clean build-flatpak packaging/flatpak/com.uritechlab.mmoam.json
```

The resulting bundle is `build-flatpak/com.uritechlab.mmoam.flatpak`; export
it with `flatpak build-bundle` if you want a single file to hand around.

### Notes for a future Flathub submission

A `type: dir` source is fine for building from a checkout, but the Flatpak
documentation says to avoid it when submitting to a software store. The
manifest therefore uses a `git` source pinned to a released tag and its
commit:

```json
{
  "type": "git",
  "url": "https://github.com/murankar/mmoam.git",
  "commit": "<sha>",
  "tag": "v0.1.1"
}
```

The `skip` list on the `dir` source only exists because the copy takes the
whole checkout; a `git` source needs no `skip`.

## finish-args

| Argument | Why |
| --- | --- |
| `--socket=wayland` | The app is Qt Quick and uses the Wayland platform plugin when available. |
| `--socket=fallback-x11` | X11 fallback for sessions without Wayland (Xorg, nested sessions, some portals). |
| `--share=ipc` | Required for X11 and for the Wayland shared-memory path; without it the window may fail to map. |
| `--device=dri` | GPU access for the Qt Quick RHI scene graph. |
| `--share=network` | The catalog comes from `https://api.mmoui.com/v3/game/ESO`, and the TTC updater downloads price tables. No network access means no catalog. |
| `--talk-name=org.freedesktop.portal.Desktop` | The folder picker talks to the XDG desktop portal over D-Bus (`PortalFilePicker`). Without this the folder picker falls back to a plain text field. |
| `--filesystem=home` | See the tradeoff below. |
| `--filesystem=xdg-documents` | Explicit for the plain-Wine ESO layout (`~/Documents/Elder Scrolls Online`); a subset of `home`, kept for clarity. |
| `--filesystem=xdg-download` | Users commonly point the backup folder at `~/Downloads`. |

### The filesystem tradeoff

`--filesystem=home` is the broad option and it is deliberate:

- The app **detects** the Elder Scrolls Online folder by reading
  `libraryfolders.vdf` from the Steam roots, and Steam libraries are often on
  **another disk** (`/mnt/games/steamapps`, `/run/media/.../SteamLibrary`).
  A manifest cannot enumerate paths that are only known at runtime, so any
  fixed list of `--filesystem=` paths will miss those installs.
- The **backup folder is a free-text field** that defaults to the home
  directory; users point it wherever they like, and the app writes
  SavedVariables snapshots and add-on archives there.
- The app also **writes into the Steam compatdata prefix** (AddOns,
  SavedVariables, `AddOnSettings.txt`, and the TTC `PriceTable*.lua` files),
  which lives under `~/.local/share/Steam`.

The narrow alternative is a fixed list, for example:

```json
"--filesystem=~/.local/share/Steam",
"--filesystem=~/.steam/steam",
"--filesystem=~/Steam",
"--filesystem=~/Documents/Elder Scrolls Online"
```

That is tighter, but Steam libraries on other disks are then invisible, so
auto-detection finds nothing and the user has to type the AddOns path by
hand — and the backup folder still needs somewhere writable that is not
covered. The narrow list is the right trade only if the app is shipped with
a first-launch folder chooser that can request access through the portal.

The app's own settings, catalog cache and TTC log need **no** extra
permission: `~/.config/mmoam`, `~/.cache/mmoam` and `~/.local/state/mmoam`
resolve to the app's own `~/.var/app/com.uritechlab.mmoam` sandbox, because
Flatpak points `XDG_CONFIG_HOME`, `XDG_CACHE_HOME` and `XDG_STATE_HOME`
there. The app derives those paths from `QDir::homePath()` and
`QStandardPaths`, so they follow automatically.

### Omarchy theme and language

Outside Omarchy the app falls back to its dark palette with the `#FFD60A`
accent, which is what a Flatpak user on Bazzite or GNOME gets. Reading a
real Omarchy theme would need
`--filesystem=~/.local/state/omarchy:ro` (the theme directory) and
`--filesystem=~/.config/omarchy:ro` (the language file); both are Omarchy-
specific, so they are **not** in the manifest. Add them if an Omarchy user
wants the app to pick up the live theme.

## Persistent TTC mode

The TTC updater's persistent mode runs a systemd **user** unit
(`share/mmoam-ttc.service`) as `mmoam --ttc-headless`. A systemd user unit
cannot be installed from inside the Flatpak — the host's `systemd --user`
does not read `/app/lib/systemd/user`. The manifest therefore removes the
unit from the image, and the host unit has to be created by hand:

```sh
mkdir -p ~/.config/systemd/user
cat > ~/.config/systemd/user/mmoam-ttc.service <<'EOF'
[Unit]
Description=MMO Addon Manager TTC price table updater
After=network-online.target

[Service]
Type=simple
ExecStart=flatpak run --command=mmoam com.uritechlab.mmoam --ttc-headless
Restart=on-failure
Nice=10

[Install]
WantedBy=default.target
EOF

systemctl --user daemon-reload
systemctl --user enable --now mmoam-ttc.service
```

`--command=mmoam` bypasses the `command` wrapper so the unit runs the binary
directly, and the trailing `--ttc-headless` reaches the app's own argument
parser. The unit needs no sandbox permissions of its own: the app's own
`finish-args` apply to it, so it gets the same filesystem and network
access. `~/.config/systemd/user` is outside the Flatpak's own sandbox and
is read by the host's systemd, which is why the unit lives there and not in
the image.

Note that the TTC section in the app's UI is currently greyed out as
**Coming soon** (see the [Lookup section in the views docs](../../docs/views.md#lookup)),
so persistent mode is not reachable from the UI yet — the unit above is the
way to run the headless updater.

## Validation

```sh
python3 -m json.tool packaging/flatpak/com.uritechlab.mmoam.json > /dev/null
jq -e . packaging/flatpak/com.uritechlab.mmoam.json > /dev/null
appstreamcli validate --no-net packaging/flatpak/com.uritechlab.mmoam.metainfo.xml
```

`appstreamcli validate` without `--no-net` also checks that the homepage and
the screenshot URLs resolve; that needs working DNS.

The expected `/app` layout after a build:

```
/app/bin/mmoam
/app/share/applications/com.uritechlab.mmoam.desktop
/app/share/icons/hicolor/scalable/apps/com.uritechlab.mmoam.svg
/app/share/metainfo/com.uritechlab.mmoam.metainfo.xml
/app/share/licenses/com.uritechlab.mmoam/LICENSE
```

### What was checked on Debian 13 and Fedora 45

The same four checks passed on both VMs:

- **Version** — `flatpak run com.uritechlab.mmoam --version` prints
  `mmoam 0.1.0`.
- **Headless start** — started with `QT_QPA_PLATFORM=offscreen`, the app
  stayed running for 15 s without crashing.
- **Exported layout** — the exported desktop file carries `Exec=mmoam`,
  `Categories=Game;Utility;` and `Icon=com.uritechlab.mmoam`; the TTC unit
  is correctly absent from the image (`/app/lib/systemd` does not exist).
- **AppStream** — the metainfo passes
  `appstreamcli validate --no-net`.
