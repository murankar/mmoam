# Configuration

See the [README](../README.md) for the main documentation.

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
