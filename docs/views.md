# The views

See the [README](../README.md) for the main documentation.

## Browse

![Browse view with the mmoui add-on catalog](screenshots/browse.png)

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

## Installed

![Installed add-ons](screenshots/installed.png)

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

## Backups

![Backups view with dated snapshots](screenshots/backups.png)

Lists every dated snapshot under the chosen backup folder, newest first, with a
type badge, a locale-formatted date and Restore/Delete actions. `B` takes a new
SavedVariables snapshot, `R` refreshes the list. Restore explains what will be
replaced and which missing add-ons can be reinstalled before doing anything.

## Help

![Help view with the keyboard shortcut table](screenshots/help.png)

The Help view has three read-only sections. **Keyboard shortcuts** is a table
of every action and its current binding, grouped by scope (Global, Browse,
Installed, Backups); it reads the same registry as Settings, so a rebind shows
up immediately. **How removal works** states the rules below. **Paths** shows
the detected AddOns folder, any other detected server, the typical path for
your platform, the SavedVariables folder and the chosen backup folder — each
selectable, with a Copy button.

## Settings, About, shortcuts

![Settings view with detected locations and key bindings](screenshots/settings.png)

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

![About view](screenshots/about.png)

## Lookup

**Status: work in progress (not ready).** In the production UI the Lookup
section is greyed out as **Coming soon** with its controls disabled, while the
TTC backend remains in the project. The only native part is the price-table
download; it still needs verification because the TTC endpoint rate-limited us
(HTTP 429) and must be re-checked after 2026-12-20 (~24 h from 2026-12-19
19:18 UTC). The native updater is not verified end to end. The addon itself
works in-game — the SavedVariables are written and the price table is read by
the addon; the stale price table is the pain point.

![Lookup view (planned price lookup tool)](screenshots/lookup.png)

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
