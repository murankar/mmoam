# AGENTS.md — mmoam handoff for coding agents

Canonical agent-facing status document for `mmoam`. `README.md` plus the docs
in `docs/`, `ROADMAP.md`, `CHANGELOG.md` and `tech-notes.md` are the
user-facing documentation; keep this file short, factual, and current — update
it when the code or environment changes. Every path, flag, and env var below
was checked against the checked-out code at HEAD.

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

- Branch `master`, HEAD `25d81fd` ("Add Windows behavior for the TTC task,
  installer and backups"); the working tree carries the Windows-specific
  behavior (phase 3: Scheduled Task instead of systemd, Windows install path
  rules) and the parked `.github/workflows/test.yml`.
- **Phase 4 (the Windows portable zip) is built and verified on Windows.**
  `packaging/windows/package-windows.ps1` stages the app, runs
  `windeployqt` and zips the result; `packaging/windows/mmoam.cmd` is the
  launcher. The build was done on a Windows VM with MSYS2 UCRT64
  (Qt 6.12.1, gcc 16.2, CMake, Ninja), and the script produced
  `mmoam-0.1.0-windows-x86_64.zip` (50.7 MB, 1410 files, 135 MB unzipped).
  Testing the zip on a clean `PATH` (no MSYS2) found and fixed two packaging
  bugs: the missing MinGW runtime DLLs (`libgcc_s_seh-1`, `libstdc++-6`,
  `libwinpthread-1`) and a QML import path mismatch (`windeployqt` writes
  `<app>\qml`, but Qt looks in `<app>\share\qt6\qml` with the MSYS2 prefix).
  Verified: all imports resolve, `mmoam.exe --version` prints `mmoam 0.1.0`,
  the GUI starts, and the launcher creates `data\config`, `data\state` and
  `data\cache`. There is no MSI and no installer — by user decision the zip
  is handed to a Windows tester as-is. This phase also added the
  `MMOAM_CACHE_DIR` env override (`logging::cacheDir()`), because Qt resolves
  `QStandardPaths::CacheLocation` from the LocalAppData known folder on
  Windows and never reads `XDG_CACHE_HOME` there.
- `bin/test` is green offscreen. `makepkg -f` builds
  `mmoam-0.1.0-1-x86_64.pkg.tar.zst`, and this VM has the package installed:
  `pacman -Q mmoam` → `mmoam 0.1.0-1`.
- The Flatpak manifest in `packaging/flatpak/` is written, JSON-valid and
  **built and smoke-tested on Debian 13 and Fedora 45 VMs**: Debian 13.8
  (trixie) with flatpak 1.16.6 / flatpak-builder 1.4.4, and Fedora 45 KDE
  with flatpak 1.18.6 / flatpak-builder 1.4.12 — both on
  `org.kde.Platform//6.11` + `org.kde.Sdk//6.11`. On both, the manifest
  builds and installs as `com.uritechlab.mmoam` 0.1.0;
  `flatpak run com.uritechlab.mmoam --version` prints `mmoam 0.1.0`, a
  headless `QT_QPA_PLATFORM=offscreen` start stays up for 15 s without
  crashing, the exported desktop file has `Exec=mmoam`,
  `Categories=Game;Utility;` and `Icon=com.uritechlab.mmoam`, the metainfo
  passes `appstreamcli validate --no-net`, and the TTC unit is absent from
  the image (`/app/lib/systemd` does not exist).
  A **user-level** `flathub` remote was added for this (the pre-existing one
  was system-level only, so `--user` installs failed with
  `No remote refs found for 'flathub'`); its flathub signing key was
  imported with `flatpak remote-modify --user --gpg-import=...`, so the
  remote stays GPG-verified. On Flatpak 1.16 (Debian 13) the plain
  `https://dl.flathub.org/repo/` URL fails with a missing Flathub GPG key —
  use the descriptor that embeds the key instead,
  `https://dl.flathub.org/repo/flathub.flatpakrepo`. On a 2 GB VM the
  default parallel build is OOM-killed (`cc1plus`); build it with
  `flatpak-builder --jobs=1 ...` (a 4 GB swapfile helps too).
- The repo was developed on this VM (`uri@192.168.1.41`) and cloned to the
  desktop host **Uri-Desktop (192.168.1.194)**. The desktop has the real ESO
  install; the VM does not, so tests here use fake homes and zip fixtures.
- Generated artifacts (`build/`, `.makepkg/`, `build-flatpak/`,
  `*.pkg.tar.zst`) are gitignored — never commit them. `.makepkg/` is
  makepkg's `BUILDDIR`; do **not** gitignore `/src/`, which is tracked
  source.

## 3. Build / test / package / inspect

```sh
bin/build                       # cmake -S . -B build -DCMAKE_BUILD_TYPE=Release; cmake --build build
bin/test                        # build + ctest, offscreen
bin/test -V                     # show every Qt test function as it runs
bin/package                     # build + cpack .deb and .rpm into build/packages/
./build/mmoam --ttc-headless    # TTC updater without a window/display (persistent service entry)
systemctl --user status mmoam-ttc.service   # persistent TTC service state
journalctl --user -u mmoam-ttc.service      # service logs; updater also logs to ~/.local/state/mmoam/ttc.log
/usr/lib/qt6/bin/qmllint --unqualified disable src/*.qml
makepkg -f                      # rebuild the package in place
makepkg -si                     # build + install (desktop needs a sudo password; VM sudo is passwordless)
sudo pacman -R mmoam            # uninstall (-ns also removes unneeded deps)
cmake --install build --prefix ~/.local   # try in the launcher before packaging
[ -f build/install_manifest.txt ] && xargs rm -f < build/install_manifest.txt  # remove a ~/.local shadow after installing the package
cpack -G DEB                    # Debian/Ubuntu package (from the build dir)
cpack -G RPM                    # Fedora/openSUSE package (needs rpmbuild)
flatpak-builder --install --user --force-clean build-flatpak packaging/flatpak/com.uritechlab.mmoam.json  # Flatpak
flatpak run com.uritechlab.mmoam   # run the Flatpak build
powershell -ExecutionPolicy Bypass -File packaging\windows\package-windows.ps1  # Windows portable zip (on Windows)
```

- `qmllint` emits three harmless `Member "layoutDirection" not found on type
  "QQmlApplication"` warnings (`Main.qml`, `InstalledView.qml`,
  `BackupsView.qml`). They are documented/expected: Qt 6 resolves the property
  at runtime.
- **CPack packaging** (`CMakeLists.txt`, after the `install()` rules): the
  `install()` rules are the single source of truth for the file layout; the
  DEB and RPM generators only repackage them. `include(CPack)` **must** stay
  the last line of `CMakeLists.txt` — the module snapshots every `CPACK_*`
  variable that exists at include time, so anything set afterwards is
  silently ignored (this is how the first DEB attempt ended up with no
  maintainer and no dependencies). `bin/package` builds and runs cpack for
  both generators; it skips RPM when `rpmbuild` is missing, since CPackRPM
  needs it to write the package. CPackDeb builds the `.deb` with `ar`/`tar`
  alone, so it works without `dpkg`; `dpkg-shlibdeps` is only enabled when
  `dpkg-deb` is present. The Debian/RPM dependency names in
  `CPACK_DEBIAN_PACKAGE_DEPENDS` / `CPACK_RPM_PACKAGE_REQUIRES` are
  best-effort per distro, derived from the PKGBUILD's `qt6-base`,
  `qt6-declarative`, `qt6-svg`, `qt6-wayland` and `libarchive`.
  - The Debian `Depends` has two sources. With `dpkg-deb` present,
    `dpkg-shlibdeps` resolves the shared libraries with their exact
    versions, so the hand-written list keeps only the two runtime plugin
    packages shlibdeps cannot see (`libqt6svg6`, `libqt6waylandclient6`) —
    listing the rest again only duplicated them in `Depends`. Without
    `dpkg-deb` the hand-written `mmoam_deb_depends` list is the fallback and
    carries the version-agnostic names plus the `t64 | plain` alternatives
    for the older releases.
  - **The Debian Wayland package is `libqt6waylandclient6`**, not
    `libqt6wayland6` — the latter does not exist on Debian/Ubuntu, and a
    `Depends` naming it made `apt install` fail. The RPM side uses
    `qt6-qtwayland`, which is the correct Fedora/openSUSE name.
  - `CPACK_PACKAGE_DESCRIPTION` must stay a **single quoted argument**.
    Several quoted arguments make CMake build a *list* and join it with
    `;`, and the stray `;` then lands in front of every description line
    in the `.deb` control file.
  - **The TTC unit's install directory is `lib/systemd/user`, not
    `${CMAKE_INSTALL_LIBDIR}/systemd/user`.** systemd's *user* instance
    searches `/usr/lib/systemd/user` and nothing else; on Fedora
    `CMAKE_INSTALL_LIBDIR` is `lib64`, so the unit used to land in
    `/usr/lib64/systemd/user` and `systemctl --user cat mmoam-ttc.service`
    answered "No files found". `CMakeLists.txt` asks pkg-config for
    `systemduserunitdir` (Fedora: `/usr/lib/systemd/user`) and falls back to
    the fixed `lib/systemd/user` where systemd ships no `.pc` file (Debian
    ships none); the result is kept relative to the install prefix, so CPack
    stages it correctly. Verified on Fedora 45 and Debian 13.
- **Flatpak packaging** (`packaging/flatpak/`): the manifest builds from the
  checkout (`"type": "dir"`, `"path": "../.."`, resolved relative to the
  manifest's own directory) with `cmake-ninja`, so `cmake`/`ninja` come from
  `org.kde.Sdk` — no host build tools. The app-ID-named exported files come
  from flatpak-builder's `rename-desktop-file` / `rename-icon` properties,
  which also rewrite the desktop file's `Icon=` key; a `shell` source
  rewrites the desktop file's `Exec=` line in the build-tree copy only, so
  the repo's `share/mmoam.desktop` (which the Arch, `.deb` and `.rpm`
  packages install as `mmoam.desktop`) is left untouched. The manifest's
  `cleanup` removes `/lib/systemd`, because the CMake `install()` rules put
  the TTC unit in `/app/lib/systemd/user`, where the host's systemd never
  looks. The Flatpak is **built and installed here**, and it is **verified on
  the Debian 13 and Fedora 45 VMs**: the build produced
  `com.uritechlab.mmoam` 0.1.0 with no missing libraries or QML modules
  (the QML modules live in the runtime's `/usr/lib/qml`, not under `/app`).
  Validate the manifest with
  `python3 -m json.tool` / `jq -e .` and the metainfo with
  `appstreamcli validate --no-net packaging/flatpak/com.uritechlab.mmoam.metainfo.xml`.
  On a low-memory machine the default parallel build is OOM-killed
  (`cc1plus`); use `flatpak-builder --jobs=1 --install --user build-flatpak
  packaging/flatpak/com.uritechlab.mmoam.json` (a 4 GB swapfile helps too).
  On Flatpak 1.16 (Debian 13) `flatpak remote-add --user flathub
  https://dl.flathub.org/repo/` fails with a missing Flathub GPG key; add the
  remote with the key-embedding descriptor
  `https://dl.flathub.org/repo/flathub.flatpakrepo` instead.
- **Windows portable packaging** (`packaging/windows/`): a PowerShell script
  (`package-windows.ps1`) rather than a CMake target, because a portable zip
  is not an installer — there is no fixed file list to declare, and the list
  depends on what `windeployqt` finds in the binary. The script finds the
  Qt install from the build tree's `CMakeCache.txt` (`Qt6_DIR`, three levels
  up), then `CMAKE_PREFIX_PATH`, then the `PATH`, with `-QtDir` overriding
  all three; it stages the app in `build\windows-portable\mmoam\`, runs
  `windeployqt --dir <stage> --qmldir src` (so the QtQuick, Controls,
  Material and Layouts modules are deployed with the DLLs and the `qwindows`
  plugin), checks that `platforms\qwindows.dll` landed, moves the QML
  modules to `share\qt6\qml` when the Qt install uses that layout (MSYS2; Qt
  looks under `QLibraryInfo::QmlImportsPath`, which follows the install),
  copies the MinGW runtime (`libgcc_s_seh-1`, `libstdc++-6`,
  `libwinpthread-1`; `windeployqt` only covers the MSVC redistributable),
  copies `LICENSE`, `share/mmoam.svg` and `mmoam.cmd`, writes the
  `portable` marker, and zips it into
  `build\packages\mmoam-<version>-windows-x86_64.zip`. The launcher
  `mmoam.cmd` sets `MMOAM_CONFIG_DIR`, `MMOAM_STATE_DIR` and
  `MMOAM_CACHE_DIR` to `%~dp0data\{config,state,cache}`, creates the `data`
  tree and the `portable` marker, and runs `mmoam.exe` from its own
  directory. `.gitattributes` in that directory pins `mmoam.cmd` to CRLF,
  because `cmd.exe` needs it. **Built and verified on Windows** with MSYS2
  UCRT64 (Qt 6.12.1, gcc 16.2, CMake, Ninja): the zip (50.7 MB, 1410 files,
  135 MB unzipped) was unzipped on a clean `PATH` without MSYS2, every import
  resolved, `mmoam.exe --version` printed `mmoam 0.1.0`, the GUI started,
  and the launcher created `data\config`, `data\state` and `data\cache`.
- Look harness — never launch the GUI window from an agent shell:

  ```sh
  OMARCHY_PATH=/usr/share/omarchy omarchy agent look app -- ./build/mmoam
  ```

- Fixture/harness env hooks (read in `src/main.cpp`, `backend.cpp`,
  `keybindings.cpp`, `addonindex.cpp`):
  - `MMOAM_CONFIG_DIR` — overrides `~/.config/mmoam` for settings and key bindings.
  - `XDG_CACHE_HOME` — relocates `~/.cache/mmoam` (via `QStandardPaths::CacheLocation`).
  - `MMOAM_CACHE_DIR` — relocates the catalog cache directory; wins over
    `XDG_CACHE_HOME` and over `QStandardPaths::CacheLocation`. This is the
    only cache knob that works on Windows (Qt never reads `XDG_CACHE_HOME`
    there) and the one the Windows portable build uses.
  - `MMOAM_API_BASE` — replaces the mmoui API base URL for offline fixtures.
  - `MMOAM_DEBUG` — `1` adds debug-level lines to `mmoam.log`.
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
  first-launch gate, status), `esolocator` (pure per-platform ESO path
  candidates: Steam/Proton on Unix, Documents known folder on Windows),
  `addonindex` (catalog fetch/cache/search,
  filedetails), `httpclient` (GET with event-loop lock), `installer` (MD5 →
  libarchive → staging → rename, dependency dialog, removal/orphans),
  `dependencyresolver` (transitive `DependsOn` walk), `manifest` (addon `.txt`
  parser, version compare), `installedmodel` (installed scan, updates, badges),
  `backup` (snapshot layout and restore), `backupmanager` (worker jobs, ESO
  guard), `ttcmanager` (TTC price-table download/allowlist replace, persistent
  service, heartbeat/auto-off, log), `ttcservice` (the persistent service's
  per-platform command lines: systemd unit on Unix, Scheduled Task on
  Windows), `installpaths` (the archive-path rules, per platform),
  `addondetails` (lazy details model/cache),
  `bbcode` (ESOUI BBCode →
  plain text), `keybindings` (action registry, persistence, conflicts),
  `portalfilepicker` + `filepicker.h` (XDG portal folder picker + fallback),
  `nativefilepicker` + `filepicker.h` (Qt's own folder picker; built on
  Windows, where there is no desktop portal),
  `theme` (live palette/window rounding), `translator` (live locale, catalogs),
  `logging` (message handler, log categories, state-dir resolver).
- QML views: `Main.qml` (shell, sidebar, settings/about dialogs, shortcuts),
  `BrowseView.qml`, `InstalledView.qml`, `BackupsView.qml`, `HelpView.qml`,
  `TtcView.qml`, shared `AddonDetailsPane.qml`.
- `tests/mmoam_tests.cpp` — Qt Test suite: temp dirs, fake homes, local
  `QTcpServer`, real zips written with libarchive.
- `src/i18n/en.json`, `src/i18n/da.json` — 234 source strings, kept in sync by tests.
- `share/mmoam.desktop`, `share/mmoam.svg`, `share/mmoam-ttc.service` — launcher
  entry, icon and TTC persistent-mode systemd user unit (installed to
  `lib/systemd/user` under the install prefix, i.e. `/usr/lib/systemd/user`).
  **The unit directory must not follow `CMAKE_INSTALL_LIBDIR`**: on Fedora
  that is `lib64`, so the unit would land in `/usr/lib64/systemd/user`,
  which systemd's *user* instance never searches — `systemctl --user cat
  mmoam-ttc.service` answered "No files found" there. `CMakeLists.txt` takes
  the path from pkg-config's `systemduserunitdir` (always
  `/usr/lib/systemd/user`) and falls back to the fixed `lib/systemd/user`
  where systemd ships no `.pc` file (Debian does not); the result is kept
  relative to the install prefix so CPack can stage it.
  The desktop entry is `Categories=Game;Utility;` (main category `Game` first,
  per the Desktop Menu Specification). `desktop-file-validate` exits 0 but
  prints the advisory hint *"contains more than one main category"* — `Utility`
  **is** a main category (§A.1), so the entry legitimately matches both the
  **Games** and the **Utilities** submenu of the KDE Plasma menu
  (`/etc/xdg/menus/plasma-applications.menu`: `<Category>Game</Category>` under
  `<Name>Games</Name>`, `<Category>Utility</Category>` under
  `<Name>Utilities</Name>`). That is intended, and it is the same shape LOOT
  ships upstream (`Categories=Game;Qt;Utility;`). Verified on the Debian VM.
  If the duplicate Utilities entry ever has to go, the spec's purpose-built
  additional category for a game companion app is `GameTool`
  ("Companion apps for games, such as addon managers, remote play clients or
  other tools", related category `Game`) — `Categories=Game;GameTool;` then
  lands under Games only.
  `PKGBUILD` — Arch recipe (checkout is the source, `.makepkg/` is build dir).
  `CMakeLists.txt` also carries the CPack configuration for the DEB and RPM
  packages (§3).
  `packaging/flatpak/` — Flatpak manifest for `com.uritechlab.mmoam` on
  `org.kde.Platform//6.11`, plus the AppStream metainfo and a README
  explaining the finish-args and the build. The app-ID-named desktop file
  and icon are produced by flatpak-builder's `rename-*` properties, not by
  extra files in the tree. Not published to any remote.
  `packaging/windows/` — the Windows **portable zip** path: a PowerShell
  script (`package-windows.ps1`) that stages the app, runs `windeployqt`
  and zips the result, the `mmoam.cmd` launcher that keeps the app's data
  next to the executable, and a README. No installer and no MSI.
  `bin/build`, `bin/test`, `bin/package` — dev scripts. `CMakeLists.txt`,
  `LICENSE`, `README.md` (landing page), `ROADMAP.md`, `CHANGELOG.md`,
  `tech-notes.md`, `docs/` (`views.md`, `installation.md`, `configuration.md`
  and `screenshots/`), `.github/workflows/test.yml` (Arch container,
  unprivileged user, `dbus-run-session`).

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
  against mmoui's `UIVersion`. All non-hidden AddOns folders are tracked
  whichever manager installed them; folders with no catalog UID (e.g.
  Minion-installed) appear as ordinary unknown-source rows with no indicator
  and can be refreshed, updated and removed. Updates are always explicit (`U`,
  `Return` for all) — there are no auto-updates. Removal asks first and backs up
  first.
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
- **First-launch setup gate** (`setupComplete`), **Live NA** / **Live EU** /
  **PTS** labels for `live` / `liveeu` / `pts`.
- **PTS support** (`pts/`): **Enable PTS** switch (default off) makes the
  sibling `pts` folder a server candidate. With no permanent choice yet, the
  first enable prompts to copy the current add-ons, `SavedVariables` and
  `AddOnSettings.txt` into `pts` (source untouched; refuses a non-empty `pts`)
  and then, after a successful copy, whether to switch the app to PTS. Both
  prompts have a "Make this a permanent choice (undo in Settings)" checkbox
  persisted immediately (`ptsCopyDefault`, `ptsSwitchDefault`); **Reset PTS
  choice** clears them. Disabling while on PTS falls back to `live`;
  `pts/AddOns` and `pts/SavedVariables` are managed like `live`/`liveeu`, and
  backup/restore follow the configured AddOns folder.
- **Lookup** (the TTC updater: `ttcmanager`, sidebar section 6, shortcut `7`) —
  **work in
  progress / not ready, needs work**: in the production UI the section is
  greyed out as "Coming soon" with its controls disabled (only a running
  background service's Stop button stays usable), while the backend remains in
  the project. The only native part is the price-table
  download, not verified end to end; the endpoint rate-limited us (HTTP 429)
  and must be re-verified after 2026-12-20. Uploads are out of scope (TTC web
  upload posts to `/api/PC/Trade/PostAutoRecordedEntry` etc., gated by Google
  reCAPTCHA — never bypass; `Client.exe` remains the sanctioned uploader). The
  addon works in-game (SavedVariables written, price table read); the stale
  price table is the pain point. Clean-room
  from public TTC formats only (never ports `Linux_Tamriel_Trade_Center.sh`,
  which stays unmodified and working). Downloads NA/EU price tables, extracts
  only `PriceTable*.lua` (strict allowlist), atomically replaces them under
  `<AddOns>/TamrielTradeCentre/`, refuses while ESO is running, and never
  touches addon source, `Client/` or SavedVariables. Rejected archive entries
  are logged with their pathname. Modes Off / While open / Persistent;
  interval (default 6 h / 21600 s, clamped 15 min–24 h), auto-off hours
  (default 6, 0 = never), region (NA/EU/both), Update now, service
  state/status and read-only log. Regions whose existing `PriceTableNA.lua` /
  `PriceTableEU.lua` is younger than the interval are skipped ("fresh;
  skipping the download"); failed downloads trigger an exponential backoff
  (starts at the interval, capped at 1 h, paused until then) that success
  resets — TTC returns HTTP 429 on rapid polls and publishes about daily.
  Local searches (price and trader listings) read SavedVariables on demand at
  search time, never on a timer: results reflect the game data as of the
  search, and files are re-read only when their mtime/size changed.
  Persistent mode runs `share/mmoam-ttc.service` → `mmoam --ttc-headless` via
  `systemctl --user` (no sudo); auto-off stops the service after the configured
  time, opening mmoam touches a heartbeat resetting the deadline, and a stopped
  service shows off without being silently restarted.

## 6. Data / paths

| Location | Contents |
| --- | --- |
| `~/.config/mmoam/settings.json` | `addonDir`, `backupDir`, `serverDir` (`live`/`liveeu`/`pts`), `setupComplete`, `keyBindings`, `ptsEnabled`, `ptsCopyDefault` (`copy`/`skip`/`""`), `ptsSwitchDefault` (`switch`/`stay`/`""`), `ttcMode` (`off`/`whileOpen`/`persistent`), `ttcIntervalSeconds` (default 21600 = 6 h, clamped 900–86400), `ttcAutoOffHours` (default 6, 0 = never), `ttcRegion` (`na`/`eu`/`both`); written atomically (QSaveFile). The PTS defaults are persisted on their own as soon as a dialog's permanent choice is made; TTC keys persist immediately on change. `MMOAM_CONFIG_DIR` overrides the directory. |
| `~/.cache/mmoam/` | Default `QStandardPaths::CacheLocation`: `index.json`, `categories.json`, `details/<UID>.json`, `downloads/<UID>.zip`; catalog considered stale after 24 h (`kMaxAgeMs` in `addonindex.h`), and a failed refresh keeps the cached catalog. No dedicated `images/` dir: image URLs come from the cached details JSON and are loaded by QML with an app-icon fallback. `MMOAM_CACHE_DIR` relocates this tree (it wins over `XDG_CACHE_HOME`, which only works on Linux and macOS). |
| `~/.local/state/mmoam/` | `mmoam.log` (application log, one line per event, rotating at 1 MB and keeping `mmoam.log.1` / `mmoam.log.2`), `ttc.log` (TTC updater log), `installer.log` (per-run install results) and `ttc-heartbeat` (touched when mmoam opens; persistent-mode auto-off stops the service after `ttcAutoOffHours` without activity). `MMOAM_STATE_DIR` overrides the directory; see §7 for the full resolution order. |
| `<backupDir>/savedvars/<epoch-ms>/` | Whole `SavedVariables/`, `AddOnSettings.txt`, `manifest.json` (UTC time, server, owning add-ons, unmapped files). |
| `<backupDir>/addons/<epoch-ms>/` | Backed-up folders plus `manifest.json` (UID, folders, kind, UTC time). |

- mmoui API base: `https://api.mmoui.com/v3/game/ESO`, with
  `filelist.json`, `categorylist.json`, `filedetails/<UID>.json`.
  `MMOAM_API_BASE` overrides it.
- Real Steam ESO layout on the desktop:
  `~/.local/share/Steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/Documents/Elder Scrolls Online/live/`
  with `AddOns/`, `SavedVariables/` (inside `live/`, beside `AddOns`) and
  `AddOnSettings.txt`. `liveeu` = Live EU. A sibling `pts/` folder is offered
  as **PTS** only while **Enable PTS** is on.
- Detection (`src/esolocator.{h,cpp}` — pure, unit-tested, no file access):
  - **Unix**: Steam `libraryfolders.vdf` (libraries may be on other disks),
    then a Wine `My Documents` / `Documents` fallback.
  - **Windows**: the native install lives in the **Documents known folder**
    (`QStandardPaths::DocumentsLocation`), so the layout is
    `<Documents>\Elder Scrolls Online\{live,liveeu,pts}\AddOns`. The known
    folder must be used, never a guessed path: Documents can be redirected to
    OneDrive. The Steam/Proton roots are **not** scanned on Windows.
  - The server folders are `live`, `liveeu` and — only while **Enable PTS**
    is on — `pts`, in that order, inside every base. `SavedVariables` sits
    beside `AddOns` in the same server folder on every platform
    (`esolocator::savedVariablesDirFor()`).

## 7. Conventions / gotchas for agents

- **Logging** (`src/logging.{h,cpp}`): `logging::install()` is called first in
  `main.cpp` (and in the `--ttc-headless` branch) and installs a Qt message
  handler. Use the declared categories with `qCInfo` / `qCWarning` /
  `qCCritical` / `qCDebug`: `mmoam.app`, `mmoam.addons`, `mmoam.installer`,
  `mmoam.backup`, `mmoam.http`, `mmoam.ttc`, `mmoam.ui`. The line format is
  `2026-12-20 14:31:02.123 [WARN] mmoam.ttc: message`. Info/warning/critical
  are always written; debug lines need `MMOAM_DEBUG=1`. The handler is
  thread-safe (one `QMutex`), never logs from inside itself, and mirrors to
  stderr only when stderr is a terminal.
  The **state directory** (logs, `ttc.log`, `installer.log`, `ttc-heartbeat`)
  resolves in this order: `$MMOAM_STATE_DIR` → the executable's own directory
  when a file named `portable` sits next to the executable (portable mode) →
  the platform default (`~/.local/state/mmoam` on Linux/macOS,
  `%LOCALAPPDATA%/mmoam` on Windows). `logging::stateDir()` is the single
  source of truth — do not re-derive it.
  The **cache directory** (the catalog index, the categories, the details and
  the downloaded zips) resolves as `$MMOAM_CACHE_DIR` →
  `QStandardPaths::CacheLocation`. `logging::cacheDir()` is the single
  source of truth for it too — `AddonIndex` and `Installer` both call it, so
  never read `QStandardPaths::CacheLocation` directly again. The env
  override exists because Qt resolves `CacheLocation` from the LocalAppData
  known folder on Windows and never reads `XDG_CACHE_HOME` there.
- Follow `~/.agents/skills/omarchy-make-app/SKILL.md`: C++ for logic and QML
  for layout; Qt properties with `NOTIFY`; async work holding a
  `QEventLoopLocker` so the window cannot quit mid-job; `QSaveFile` for atomic
  writes; `qsTr` / `tr` with `en.json` + `da.json` kept in sync (tests check
  both catalogs); use `theme.radius` / `Material.roundedScale` for rounding.
- Single-key shortcuts are muted while a text field/dialog has focus; number
  shortcuts `1`–`7` work silently but are not advertised on the sidebar. TTC
  SpinBoxes count as text input for that `typing` guard, so digit/numpad keys
  edit the interval instead of switching sidebar sections.
- TTC is a clean-room implementation from public TTC formats only: never port
  or copy code from the third-party `Linux_Tamriel_Trade_Center.sh` script
  (leave it unmodified). The persistent TTC service runs headless via
  `mmoam --ttc-headless`, with no window or display; on Unix it is controlled
  with `systemctl --user` (no sudo) and on Windows with a Scheduled Task
  (`schtasks.exe`). Both sets of command lines live in `src/ttcservice.{h,cpp}`
  — never hard-code them in `ttcmanager.cpp`. The Scheduled Task's `/TR`
  value keeps its own quotes (`"<exe>" --ttc-headless`): QProcess and
  schtasks both follow the C runtime's argument rules, which turn that into
  one argument with the quotes intact. Do not add a second layer of quotes.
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
- **Windows-layout cases run on every platform** (they need no Windows):
  `windowsCandidatesUseTheDocumentsFolder`,
  `windowsCandidatesListTheServerFolders`,
  `unixCandidatesKeepTheSteamAndWineOrder`,
  `backendDetectsWindowsDocumentsLayout`,
  `backendFindsNothingWithoutAWindowsLayout`, `typicalPathFollowsThePlatform`
  and `windowsPtsFolderIsFoundBesideLive`. They build a fake
  OneDrive-redirected Documents layout in a temp folder and force the Windows
  rules through `Backend`'s `documentsDir` / `forceWindows` arguments.
- **Windows-behavior cases run on every platform** (they need no Windows):
  `ttcUnixServiceCommandsStayTheSame`, `ttcWindowsScheduledTaskCommands`,
  `ttcWindowsScheduledTaskState`, `ttcWindowsScheduledTaskIsUsedOnWindows`,
  `ttcWindowsScheduledTaskStateIsReadFromTheListing`,
  `ttcWindowsTaskCommandHasALengthLimit`, `ttcHeadlessNeedsNoServiceManager`,
  `installerWindowsPathRules` and
  `backendReportsWhetherTheRunningCheckExists`. They force the Windows rules
  through `TtcManager::setForceWindows(true)`, through the pure
  `installpaths::isSafeArchivePath(windows, raw)` and through the platform
  `#ifdef` in `Backend::esoRunningCheckAvailable()`.
- **Unix-only cases** (they need a POSIX shell script, a symlink, Unix file
  modes or a Linux-only install layout) skip themselves on Windows with
  `QSKIP`, through the `isUnix()` helper and the `unixOnlyReason()` text.
  They are: `settingsSaveIsAtomic`, `detectsSteamLibrariesAndWine`,
  `themeAsksHyprlandAgainOnlyWhenItReloads`,
  `themeReachesHyprlandOnceItListens`,
  `installerWorksThroughSymlinkedAddonDir`,
  `installerExtractsRestrictiveZipPermissions`,
  `dataScriptRunnerCancelKillsSleepingScript`. The last half of
  `removeFlowBacksUpDeletesAndAbortsOnBackupFailure` (the "backup cannot be
  made" part) is Unix-only for the same reason. No Linux assertion was
  weakened for this.

## 9. Deferred / next steps

- **World of Warcraft** as a second game profile (introduce a `GameProfile`
  abstraction alongside ESO) — prerequisite for other game work.
- **Enable/disable add-ons** by editing `AddOnSettings.txt` from Installed
  (today the app only installs/removes folders).
- **Hover tooltip for descriptions** (the details pane already exists).
- **TTC `Retry-After` header**: not honored yet because `HttpClient` does not
  expose response headers; failed downloads use the exponential backoff above.
- **TTC uploads**: out of scope for now — TTC's web upload is gated by Google
  reCAPTCHA (never bypass it); `Client.exe` remains the sanctioned uploader.
  Deferred options: keep the official TTC client under Wine, open TTC's
  WebClient page in the browser for a manual upload, or embed a web view (Qt
  WebEngine). Also re-check the price-table download endpoint after
  2026-12-20 (it returned HTTP 429 on 2026-12-19).
- **Non-pacman packaging**: **`.deb` and `.rpm` are done** — CMake CPack
  builds both from the shared `install()` rules (§3); `bin/package` runs it.
  The dependency names are best-effort per distro. **The `.deb` is now
  test-installed on Debian 13 (trixie)**: the package installs unmodified
  with `apt install -y ./mmoam_0.1.0_amd64.deb`, the binary reports
  `mmoam 0.1.0`, and the desktop file, icon and the TTC systemd user unit
  land in place. Two packaging bugs were fixed for that: the `Depends`
  named `libqt6wayland6`, which does not exist on Debian/Ubuntu (it is
  `libqt6waylandclient6`), and it repeated the libraries `dpkg-shlibdeps`
  already resolves (§3). **The `.rpm` is now test-installed on Fedora 45**:
  `cpack -G RPM` produces `mmoam-0.1.0-1.x86_64.rpm`, `sudo dnf reinstall -y
  ./mmoam-0.1.0-1.x86_64.rpm` installs it, and the TTC user unit lands in
  `/usr/lib/systemd/user/mmoam-ttc.service`, where `systemctl --user cat
  mmoam-ttc.service` finds it and `systemctl --user enable --now` starts it.
  The Fedora install is what exposed the `lib64` install-path bug above.
  **The Flatpak is built and verified on the Debian 13 and Fedora 45 VMs** —
  `packaging/flatpak/com.uritechlab.mmoam.json`, app ID
  `com.uritechlab.mmoam` on `org.kde.Platform//6.11` (a real branch on the
  configured `flathub` remote); it builds, installs and smoke-tests as
  `com.uritechlab.mmoam` 0.1.0 on both (Debian 13.8 with flatpak 1.16.6 /
  flatpak-builder 1.4.4, Fedora 45 KDE with flatpak 1.18.6 /
  flatpak-builder 1.4.12) — but it is **not published** (not submitted to
  Flathub, no remote to install from). Still open, in the same priority order:
  publish the Flatpak,
  optionally AppImage as a universal fallback, and Nix. On immutable systems,
  persistent TTC mode runs a systemd user unit from `~/.config/systemd/user`
  with `ExecStart=flatpak run --command=mmoam com.uritechlab.mmoam
  --ttc-headless`; the unit cannot live in the Flatpak, because systemd
  never reads unit files from inside a sandbox. The Flatpak needs filesystem
  access to the ESO AddOns path — the manifest uses `--filesystem=home`
  because Steam libraries (`libraryfolders.vdf`) and the user-chosen backup
  folder can be anywhere on disk; `packaging/flatpak/README.md` documents the
  narrower alternative.
- **Windows support**: the Qt 6/C++ core is portable. **Phase 1 (compile and
  start) is done in the tree**: `CMakeLists.txt` requires and links `Qt6::DBus`
  only on Unix and `Qt6::Widgets` only elsewhere; `src/portalfilepicker.*` is
  built only on Unix and `src/nativefilepicker.*` (Qt's own
  `QFileDialog::getExistingDirectory`) only off Unix — `main.cpp` picks the
  one that exists through `makeFilePicker()`; the Omarchy theme probe and the
  `hyprctl` rounding query are `Q_OS_LINUX`-only and elsewhere the fallback
  palette stands; `datascript::scriptNames()/isRunnable()/programFor()/
  argumentsFor()` pick `/bin/sh` on Unix and `powershell.exe` (`.ps1`) or
  `cmd.exe` (`.bat`/`.cmd`) on Windows; the POSIX-only test cases skip
  themselves on Windows with `QSKIP` (the helper is `isUnix()`).
  **Documented Windows no-op**: the "is ESO running" check has no Windows
  equivalent yet (`BackupManager::defaultEsoRunning()` and
  `datascript.cpp`'s copy report "not running", which never blocks the
  user).
  **Phase 2 (ESO path detection) is done in the tree**: `src/esolocator.{h,cpp}`
  holds the per-platform candidate computation as a pure function
  (`candidateBases(windows, homeDir, documentsDir)`,
  `candidates(windows, homeDir, documentsDir, ptsEnabled)`,
  `savedVariablesDirFor(addonDir)`), so it can be unit-tested on any
  platform. On Windows the app looks in the **Documents known folder**
  (`QStandardPaths::DocumentsLocation`) for
  `Elder Scrolls Online\{live,liveeu,pts}\AddOns` — the known folder, because
  Documents can be redirected to OneDrive — and never scans the Steam/Proton
  roots. The Unix rules are unchanged. `Backend::typicalEsoPath()` (new QML
  property `backend.typicalEsoPath`) shows the platform's typical path in the
  Help view instead of a hard-coded Steam path. The tests build a fake
  OneDrive-style layout in a temp folder and force the Windows rules through
  `Backend`'s `documentsDir` / `forceWindows` constructor arguments.
  **Phase 3 (Windows behavior) is done in the tree**:
  - **Persistent TTC mode uses a Scheduled Task** on Windows.
    `src/ttcservice.{h,cpp}` holds the per-platform command lines as pure
    functions, so the Windows ones are unit-tested on Linux
    (`windowsEnableCommand()`, `windowsRunCommand()`,
    `windowsQueryCommand()`, `windowsDeleteCommand()`,
    `parseWindowsState()`); `unixEnableCommand()` and friends return the
    systemctl lines the app has always used, byte for byte.
    `TtcManager` picks between them (`usesScheduledTask()`), and
    `TtcManager::setForceWindows(true)` forces the Windows path on any
    platform so the tests can drive it.
  - **The headless entry point needs no service manager**: `TtcManager`'s
    constructor takes a `headless` flag (set by `main.cpp` for
    `--ttc-headless`), and then it never queries systemd or the task
    scheduler. Without it, the Windows task listing could lose the race with
    the scheduler and report "Ready" while the task was already starting,
    which turned persistent mode off and made the task exit at once.
    `checkAutoOff()` saves the mode **before** it stops the service, because
    deleting a Scheduled Task ends the process that runs it.
  - **Windows install path rules**: `src/installpaths.{h,cpp}` holds the
    archive-path rules as a pure function (`isSafeArchivePath(windows, raw)`,
    `isSafeWindowsName()`). The Unix rules are unchanged; the Windows rules
    add the names and characters Windows refuses (the device names
    CON/PRN/AUX/NUL and COM1-COM9/LPT1-LPT9, `< > " | ? *`, trailing spaces
    and periods). Both the installer and the TTC price-table extraction use
    them.
  - **Unix permission bits are still set on Windows, on purpose**:
    libarchive's Windows writer (`archive_write_disk_windows.c`) reads the
    mode and maps a missing write bit to `FILE_ATTRIBUTE_READONLY`, so a
    0400 entry would land as a read-only file that the next install could
    not replace. The mode is widened to `0600`/`0700` on every platform.
    `Installer`'s `removeTree()` clears the read-only attribute before a
    removal on Windows (`QFile::setPermissions` → `_wchmod`), because
    Windows refuses to delete a read-only file.
  - **The "is ESO running" check is still a no-op on Windows** (no `/proc`),
    so it never blocks the user. The UI no longer implies a check it does
    not do: `Backend::esoRunningCheckAvailable()` (new QML property) tells
    `BackupsView.qml` which of the two it is, and the hint says the app
    cannot check on this platform.
  **Phase 4 (portable zip packaging) is built and verified on Windows**:
  `packaging/windows/package-windows.ps1` stages the app, runs `windeployqt`
  and zips the result into `mmoam-<version>-windows-x86_64.zip`;
  `packaging/windows/mmoam.cmd` is the launcher that keeps the app's data
  next to the executable. It was built on a Windows VM with MSYS2 UCRT64
  (Qt 6.12.1, gcc 16.2, CMake, Ninja) into
  `mmoam-0.1.0-windows-x86_64.zip` (50.7 MB, 1410 files, 135 MB unzipped).
  Testing the zip on a clean `PATH` without MSYS2 found and fixed two
  packaging bugs: the missing MinGW runtime DLLs (`libgcc_s_seh-1`,
  `libstdc++-6`, `libwinpthread-1`) and a QML import path mismatch
  (`windeployqt` writes `<app>\qml`, but Qt looks in `<app>\share\qt6\qml`
  with the MSYS2 prefix). Verified: all imports resolve, `mmoam.exe
  --version` prints `mmoam 0.1.0`, the GUI starts, and the launcher creates
  `data\config`, `data\state` and `data\cache`. **By user decision there is
  no MSI and no installer** — the zip is handed to a Windows tester as-is.
  This phase also added the `MMOAM_CACHE_DIR` env override
  (`logging::cacheDir()`), because Qt resolves
  `QStandardPaths::CacheLocation` from the LocalAppData known folder on
  Windows and never reads `XDG_CACHE_HOME` there; without it the "portable"
  app would still write its catalog into the user's profile.
  **Not verified yet**: that `QStandardPaths::DocumentsLocation` really
  follows the OneDrive redirection on a real Windows install, and that the
  game actually writes there; that `schtasks.exe` accepts the exact command
  lines (the quoting was checked against the C runtime's argument rules, not
  against a real `schtasks.exe`); that the Scheduled Task really starts at
  logon and shows "Running" while it works. **Still to do**: Windows CI.
- **KDE/GNOME portability**: no KDE base dependency; outside Omarchy the app
  uses a dark fallback palette with the `#FFD60A` accent and does not read KDE
  or GNOME color schemes.
