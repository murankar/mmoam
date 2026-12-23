# Changelog

## 0.1.1 — Flathub packaging fixes

- The Flatpak manifest is pinned to a public git source, so a build no longer
  depends on a local checkout.
- Flatpak permissions trimmed to what the app actually needs.
- The desktop launcher's `Exec` line is fixed (`Exec=mmoam`).
- The AppStream homepage and the screenshot URLs are updated.

## 0.1.0 — first release

0.1.0 includes the milestone set marked **Done (M2–M8)** in the
[Roadmap](ROADMAP.md):

- The window shell, the settings view and the first-launch setup gate.
- Catalog browse and install, with add-on details panes.
- The Installed view, with update detection against mmoui's `UIVersion`.
- The dependency resolver, with a confirm/decline dialog before install.
- SavedVariables and add-on backups, and restore with a safety snapshot.
- The Help view, and customizable keybindings.
- Dependency-aware removal, and optional PTS server support.
- The native TTC price-table updater — work in progress; its section is greyed
  out as **Coming soon** in the current UI (see [Lookup](docs/views.md#lookup)).
- Packaging for Arch (`.pkg.tar.zst`), Debian/Ubuntu (`.deb`) and
  Fedora/openSUSE (`.rpm`), plus a Flatpak manifest that builds from this
  checkout, plus the documentation.
