# AGENTS.md — mmoam handoff for coding agents

Canonical agent-facing status document for `mmoam`. `README.md` is the user
manual; keep this file short, factual, and current — update it when the code or
environment changes. Every path, flag, and env var below was checked against
the checked-out code at HEAD.

## 1. What it is

- **MMO Addon Manager (`mmoam`)**, version **0.1.0**: a small, keyboard-first
  Elder Scrolls Online add-on manager — browse the mmoui catalog, install,
  update, resolve dependencies, remove with backups, and snapshot
  SavedVariables.
- Qt **6** Quick + C++17 + CMake. An Omarchy app built to the
  `omarchy-make-app` conventions (`~/.agents/skills/omarchy-make-app/SKILL.md`):
  Material style, live Omarchy light/dark palette, live language and window
  rounding.
- `mmoam` is the binary, CMake project, package name (`pkgname`), desktop
  entry, and `StartupWMClass`; the display name is **MMO Addon Manager**.
- Apache-2.0, © 2026 UriX3 · https://uritechlab.com. `LICENSE` also retains
  the upstream Omarchy template attribution (David Heinemeier Hansson, MIT)
  and the Omacut portal-picker attribution.
- v1 is ESO-only; other games are deferred (see §9).

## 2. Current status (verified at HEAD)

- Branch `master`, HEAD `24cafdf` ("Add add-on details pane with BBCode
  conversion"), clean working tree at the time of writing.
- `bin/test` is green: 1/1 CTest target (`mmoam_tests`, offscreen, ~11 s).
  `makepkg -f` builds `mmoam-0.1.0-1-x86_64.pkg.tar.zst`, and this VM has the
  package installed: `pacman -Q mmoam` → `mmoam 0.1.0-1`.
- The repo was developed on this VM (`uri@192.168.1.41`) and cloned to the
  desktop host **Uri-Desktop (192.168.1.194)**. The desktop has the real ESO
  install; the VM does not, so tests here use fake homes and zip fixtures.
- Generated artifacts (`build/`, `.makepkg/`, `*.pkg.tar.zst`) are gitignored —
  never commit them. `.makepkg/` is makepkg's `BUILDDIR`; do **not** gitignore
  `/src/`, which is tracked source.

## 3. Build / test / package / inspect

```sh
bin/build                       # cmake -S . -B build -DCMAKE_BUILD_TYPE=Release; cmake --build build
bin/test                        # build + ctest, offscreen
bin/test -V                     # show every Qt test function as it runs
/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml
makepkg -f                      # rebuild the package in place
makepkg -si                     # build + install (desktop needs a sudo password; VM sudo is passwordless)
sudo pacman -R mmoam            # uninstall (-ns also removes unneeded deps)
cmake --install build --prefix ~/.local   # try in the launcher before packaging
[ -f build/install_manifest.txt ] && xargs rm -f < build/install_manifest.txt  # remove a ~/.local shadow after installing the package
```

- `qmllint` emits three harmless `Member "layoutDirection" not found on type
  "QQmlApplication"` warnings (`Main.qml`, `InstalledView.qml`,
  `BackupsView.qml`). They are documented/expected: Qt 6 resolves the property
  at runtime.
- Look harness — never launch the GUI window from an agent shell:

  ```sh
  OMARCHY_PATH=/usr/share/omarchy omarchy agent look app -- ./build/mmoam
  ```

- Fixture/harness env hooks (read in `src/main.cpp`, `backend.cpp`,
  `keybindings.cpp`, `addonindex.cpp`):
  - `MMOAM_CONFIG_DIR` — overrides `~/.config/mmoam` for settings and key bindings.
  - `XDG_CACHE_HOME` — relocates `~/.cache/mmoam` (via `QStandardPaths::CacheLocation`).
  - `MMOAM_API_BASE` — replaces the mmoui API base URL for offline fixtures.
  - `MMOAM_LOOK_DETAILS_IMAGE` — local image path for the details-pane preview (no network).
  - `OMARCHY_LOOK_SCREENSHOT`, `OMARCHY_LOOK_SIZE`, `OMARCHY_LOOK_KEYS`,
    `OMARCHY_LOOK_DELAY_MS` — screenshot output, WxH, shortcut keys, settle delay.
  - `OMARCHY_LOOK_SECTION`, `OMARCHY_LOOK_VIEW` — jump to a section/view whose
    search field would otherwise capture single-key shortcuts.
  - `OMARCHY_LOOK_CONFIRM`, `OMARCHY_LOOK_DEPENDENCIES`, `OMARCHY_LOOK_BLOCK`,
    `OMARCHY_LOOK_ORPHANS`, `OMARCHY_LOOK_RESTORE`, `OMARCHY_LOOK_DELETE`,
    `OMARCHY_LOOK_REBIND`, `OMARCHY_LOOK_CONFLICT` — open that dialog/preview.
  - `OMARCHY_LOOK_ABOUT`, `OMARCHY_LOOK_HELP`, `OMARCHY_LOOK_DETAILS`,
    `OMARCHY_LOOK_CHANGELOG`, `OMARCHY_LOOK_SCROLL` — overlays and details states.
  - `OMARCHY_PATH` — Omarchy data dir (translator locale registry, look
    harness); the theme also uses `HYPRLAND_INSTANCE_SIGNATURE` and
    `XDG_RUNTIME_DIR`.

## 4. Repo layout

`src/` is deliberately flat: CMake globs `src/*.cpp` / `src/*.h` into a static
`mmoam_core` library shared by the app and tests, so a new module needs no
CMake edit; `src/resources.qrc` embeds the QML, i18n catalogs and icon.
`main.cpp` is the app entry only.

- C++ modules (each `.cpp` + `.h`): `backend` (settings, ESO path detection,
  first-launch gate, status), `addonindex` (catalog fetch/cache/search,
  filedetails), `httpclient` (GET with event-loop lock), `installer` (MD5 →
  libarchive → staging → rename, dependency dialog, removal/orphans),
  `dependencyresolver` (transitive `DependsOn` walk), `manifest` (addon `.txt`
  parser, version compare), `installedmodel` (installed scan, updates, badges),
  `backup` (snapshot layout and restore), `backupmanager` (worker jobs, ESO
  guard), `addondetails` (lazy details model/cache), `bbcode` (ESOUI BBCode →
  plain text), `keybindings` (action registry, persistence, conflicts),
  `portalfilepicker` + `filepicker.h` (XDG portal folder picker + fallback),
  `theme` (live palette/window rounding), `translator` (live locale, catalogs).
- QML views: `Main.qml` (shell, sidebar, settings/about dialogs, shortcuts),
  `BrowseView.qml`, `InstalledView.qml`, `BackupsView.qml`, `HelpView.qml`,
  shared `AddonDetailsPane.qml`.
- `tests/mmoam_tests.cpp` — Qt Test suite: temp dirs, fake homes, local
  `QTcpServer`, real zips written with libarchive.
- `src/i18n/en.json`, `src/i18n/da.json` — 234 source strings, kept in sync by tests.
- `share/mmoam.desktop`, `share/mmoam.svg` — launcher entry and icon.
  `PKGBUILD` — Arch recipe (checkout is the source, `.makepkg/` is build dir).
  `bin/build`, `bin/test` — dev scripts. `CMakeLists.txt`, `LICENSE`,
  `README.md`, `.github/workflows/test.yml` (Arch container, unprivileged user,
  `dbus-run-session`).

## 5. Features implemented (v1, ESO)

- **Browse / search / multi-install**: name, author, category and installed
  filters; `Space` toggles rows, `Return` installs them, `Ctrl+R` refreshes.
  Each download's MD5 is checked against filedetails, unpacked with libarchive
  into a `.mmoam-stage-XXXXXX` folder inside AddOns, then renamed into place.
  Zip-slip/absolute paths and symlinks, hardlinks, devices and FIFOs are
  rejected; an already-installed UID is refused before download (double-install
  guard).
- **Installed / updates**: merges folders sharing a catalog `UIDir`;
  tokenized numeric version compare (`manifest::sameVersion`) detects updates
  against mmoui's `UIVersion`. Updates are always explicit (`U`, `Return` for
  all) — there are no auto-updates. Removal asks first and backs up first.
- **Dependency resolver**: after unzip, reads `DependsOn` from the manifest;
  matches installed folder first, then title, then catalog `UIDir`/name;
  supports `>=` / `~` constraints (`manifest::satisfies`) and walks transitively
  with a cycle/round guard. The dialog lists already-installed vs to-add vs
  missing/outdated; decline keeps the requested add-on and badges the missing
  dependency with an "Install dependencies" action. `OptionalDependsOn` is
  parsed but not used for gating.
- **Removal rules**: hard block (dialog names dependents, nothing changes) if
  another installed add-on lists the target in `DependsOn` (folder or title,
  case-insensitive). Otherwise each folder is backed up before deletion;
  transitive orphaned libraries are then offered via "Remove them too" or
  "Keep them", with the outcome in the status line.
- **Backups**: whole `<server>/SavedVariables` tree plus `AddOnSettings.txt`
  → `<backupDir>/savedvars/<epoch-ms>/` with a `manifest.json` mapping add-ons
  to files. Add-on folders → `<backupDir>/addons/<epoch-ms>/` with UID, folders
  and kind (`update` or `remove`). Restore makes a `pre-restore` safety
  snapshot, refuses while ESO is running, rolls back on failure, and reinstalls
  missing add-ons through the normal install pipeline (including the dependency
  dialog).
- **Details pane**: lazy load when opened (filedetails cached on disk),
  BBCode → selectable plain text, image from `UIIMGs` / `UIIMG_Thumbs` with
  `qrc:/mmoam.svg` fallback, collapsible changelog, Install (disabled if
  installed) and View on ESOUI actions. Local-manifest fallback when no UID.
- **Help view**: shortcuts table from the same registry as Settings, removal
  rules, and selectable paths with Copy buttons.
- **Keybindings**: registry in `keybindings.{h,cpp}`, persisted atomically under
  `settings.json → keyBindings`; conflict refusal, Reset / Reset all, live
  effect. `Ctrl+Right` is the rebindable "Focus content" action; `Escape`
  returns focus to the sidebar.
- **First-launch setup gate** (`setupComplete`), **Live NA** / **Live EU**
  labels for `live` / `liveeu`.

## 6. Data / paths

| Location | Contents |
| --- | --- |
| `~/.config/mmoam/settings.json` | `addonDir`, `backupDir`, `serverDir` (`live`/`liveeu`), `setupComplete`, `keyBindings`; written atomically (QSaveFile). `MMOAM_CONFIG_DIR` overrides the directory. |
| `~/.cache/mmoam/` | Default `QStandardPaths::CacheLocation`: `index.json`, `categories.json`, `details/<UID>.json`, `downloads/<UID>.zip`; catalog considered stale after 24 h (`kMaxAgeMs` in `addonindex.h`), and a failed refresh keeps the cached catalog. No dedicated `images/` dir: image URLs come from the cached details JSON and are loaded by QML with an app-icon fallback. `XDG_CACHE_HOME` relocates this tree. |
| `<backupDir>/savedvars/<epoch-ms>/` | Whole `SavedVariables/`, `AddOnSettings.txt`, `manifest.json` (UTC time, server, owning add-ons, unmapped files). |
| `<backupDir>/addons/<epoch-ms>/` | Backed-up folders plus `manifest.json` (UID, folders, kind, UTC time). |

- mmoui API base: `https://api.mmoui.com/v3/game/ESO`, with
  `filelist.json`, `categorylist.json`, `filedetails/<UID>.json`.
  `MMOAM_API_BASE` overrides it.
- Real Steam ESO layout on the desktop:
  `~/.local/share/Steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/Documents/Elder Scrolls Online/live/`
  with `AddOns/`, `SavedVariables/` (inside `live/`, beside `AddOns`) and
  `AddOnSettings.txt`. `liveeu` = Live EU. A `pts/` folder exists on the
  desktop but is unsupported/untouched.
- Detection: Steam `libraryfolders.vdf` (libraries may be on other disks),
  then a Wine `My Documents` / `Documents` fallback.

## 7. Conventions / gotchas for agents

- Follow `~/.agents/skills/omarchy-make-app/SKILL.md`: C++ for logic and QML
  for layout; Qt properties with `NOTIFY`; async work holding a
  `QEventLoopLocker` so the window cannot quit mid-job; `QSaveFile` for atomic
  writes; `qsTr` / `tr` with `en.json` + `da.json` kept in sync (tests check
  both catalogs); use `theme.radius` / `Material.roundedScale` for rounding.
- Single-key shortcuts are muted while a text field/dialog has focus; number
  shortcuts `1`–`6` work silently but are not advertised on the sidebar.
- Never run the GUI window from an agent shell — use the offscreen harness in
  §3. On the VM, RHI aborts offscreen; the harness's software fallback is
  normal.
- `makepkg -f` keeps its work dir in `.makepkg/` so `-C` can never delete the
  tracked `src/` tree; keep `/src/` out of `.gitignore` (only `/src/build/`
  and `/src/pkg/` are ignored).
- Material popup traps: a `Popup` is not a QQuickItem, so the item-tree walker
  misses it and tests use `findChild`; Repeater delegates are not QObject
  children either. Preserve `objectName`s when editing views (tests and the
  harness depend on them).
- qmllint `layoutDirection` warnings are expected (§3); do not "fix" them by
  removing the RTL property.

## 8. Testing notes

- `bin/test` builds then runs `ctest` with `QT_QPA_PLATFORM=offscreen`;
  `bin/test -V` prints each Qt test function.
- Run one function directly with an offscreen platform (without it the binary
  aborts on this VM, exit 134):
  `QT_QPA_PLATFORM=offscreen ./build/mmoam_tests settingsRoundTrip`
- Tests never touch real ESO files or the network: temp config/cache dirs and
  fake homes, a local `QTcpServer` for the catalog/downloads, `file://` image
  fixtures, and real zips written with libarchive. Translation completeness,
  theme/Hyprland, BBCode, details cache and QML view states are all covered.
- CI (`.github/workflows/test.yml`) runs in an Arch container as an
  unprivileged user under `dbus-run-session` with `en_US.UTF-8`.

## 9. Deferred / next steps

- **World of Warcraft** as a second game profile (introduce a `GameProfile`
  abstraction alongside ESO) — prerequisite for other game work.
- **TTC price-table helper** for details pane, after game profiles. Community
  Linux workaround: with the game closed, download
  `https://us.tamrieltradecentre.com/download/PriceTable` (or `eu`) and unzip
  into the TTC addon folder; `Client.exe` needs .NET/Wine and uploading can be
  done via TTC's web client using `SavedVariables/TamrielTradeCentre.lua`.
- **`pts/` profile** — currently only `live` and `liveeu` are managed.
- **Enable/disable add-ons** by editing `AddOnSettings.txt` from Installed
  (today the app only installs/removes folders).
- **Hover tooltip for descriptions** (the details pane already exists).
- **Non-pacman packaging** (apt, dnf, zypper, Nix) after the Arch recipe is stable.
- **KDE/GNOME portability**: no KDE base dependency; outside Omarchy the app
  uses a dark fallback palette with the `#FFD60A` accent and does not read KDE
  or GNOME color schemes.
