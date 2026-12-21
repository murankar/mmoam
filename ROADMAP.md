# Roadmap

See the [README](README.md) for the main documentation.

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
  [Installation](docs/installation.md#installation)); the dependency lists are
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
