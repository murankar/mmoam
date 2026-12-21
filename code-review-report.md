# Code Review and Basic Security Review Report

- **Date:** 2026-12-21
- **Reviewed commit:** `ac3171d` (`docs: add TOC, About section, changelog and technical notes`)
- **Branch:** `master`
- **Scope:** Correctness review and basic security review of the current codebase, with focus on archive extraction, path validation, backup/restore, command execution, networking, URL opening, and privilege scope.
- **Method:** Static review of high-risk modules, automated build/tests, QML lint, and targeted hardening fixes with new tests.

## Verdict

**Pass.** No high-severity issues were found. Two path-validation hardening issues (one medium, one low) were found and fixed, with regression tests added. The full test suite passes after the fixes. Remaining items are low-risk notes and defense-in-depth suggestions.

Status of the fixes: applied in the working tree on top of `ac3171d` (uncommitted at the time of this report).

## Automated checks

| Check | Result | Notes |
| --- | --- | --- |
| `bin/test` (CMake build + offscreen `ctest` + `mmoam_tests`) | **PASS** | `1/1` test executable passed, 100%; 197 Qt test functions; final run after fixes 80.56 s (baseline run before fixes: 38.04 s) |
| Compiler warnings | **PASS** | No compiler warnings observed during build |
| `qmllint --unqualified disable src/*.qml` | **PASS with 3 pre-existing warnings** | `Qt.application.layoutDirection` reported missing on `QQmlApplication` in `src/BackupsView.qml:13:56`, `src/InstalledView.qml:12:56`, and `src/Main.qml:27:56`; non-blocking, unrelated to this review |

## Findings and fixes

| ID | Severity | Status | Location | Issue | Resolution |
| --- | --- | --- | --- | --- | --- |
| F1 | Medium | **Fixed** | `src/addonindex.cpp:336-342`, `src/installer.cpp:401-402` | The remote catalog `UID` was used directly in cache file paths (`detailsPath(uid)` and `downloads/<uid>.zip`). A malicious or malformed catalog entry containing path separators or `..` could write outside the cache directory. | Added `installpaths::isSafeFileComponent()` (`src/installpaths.h:37-40`, `src/installpaths.cpp:94-101`). `AddonIndex::requestDetails()` now rejects unsafe UIDs before any cache read or network request. This guard also protects the installer's download/cache path because extraction only starts after a successful details request. |
| F2 | Low | **Fixed** | `src/backup.cpp:503-518` | `restoreAddonBackup()` copied folder names from `manifest.json` without validating them as single path components. A tampered backup manifest could name `../...` and write outside the add-on folder. | Folder names are now validated with `installpaths::isSafeFileComponent()`; any unsafe name refuses the whole restore before a safety snapshot, move, or copy happens. |

### New regression tests

- `detailsRejectsUnsafeUid()` — `tests/mmoam_tests.cpp:1510`
- `backupRestoreRejectsUnsafeManifestFolders()` — `tests/mmoam_tests.cpp:2754`
- `installerWindowsPathRules()` — extended with `isSafeFileComponent()` assertions at `tests/mmoam_tests.cpp:4928`

## Security checklist

| Area | Status | Evidence / notes |
| --- | --- | --- |
| Archive path validation | **Pass** | `installer.cpp` rejects unsafe archive paths, links, hardlinks, and special files before writing; Windows reserved/forbidden names are checked in `installpaths.cpp`. Covered by `installerRejectsBadChecksumAndUnsafePaths`, `installerRejectsSymlinks`, and `installerWindowsPathRules`. |
| TTC archive extraction | **Pass** | `TtcManager::extractPriceTables()` validates paths, rejects non-regular entries, enforces the `PriceTable(NA\|EU)?.lua` allowlist, and writes via `QSaveFile`. Covered by `ttcRunOnceRejectsEntriesOutsideAllowlist`. |
| Cache / UID file naming | **Pass after F1** | Unsafe UIDs are rejected before cache or download file paths are built. New test: `detailsRejectsUnsafeUid`. |
| Backup, restore, and delete confinement | **Pass after F2** | Backups use staging and rollback on failure; copying skips symlinks; `deleteBackup()` confines deletion to two levels under the backup folder. Restore manifest folders are now validated. Covered by `backupsListSortsParsesAndDeletesSafely`, `savedVarsRestoreRollsBackOnFailure`, `addonBackupRestoreRestoresFilesAndSavesCurrent`, and `backupRestoreRejectsUnsafeManifestFolders`. |
| Data-loss protection | **Pass** | Destructive operations (update, remove, restore, add-on data scripts) back up first; failures roll back where tested. `restoreRefusesWhenEsoRunning` verifies the running-game guard. |
| Command execution | **Pass with design note** | External commands use `QProcess` with argument lists, not shell-concatenated command lines (`ttcmanager.cpp`, `datascript.cpp`, `theme.cpp`). `datascript` intentionally runs add-on-provided data scripts on explicit user action; see residual notes. |
| Network handling | **Pass with notes** | Catalog and TTC downloads use HTTPS endpoints; TTC fetch has a 60 s timeout. No explicit response size cap; see residual notes. Add-on downloads allow `http` as well as `https` and verify MD5; see residual notes. |
| URL opening | **Pass** | `Backend::openUrl()` accepts only `https://esoui.com` / `https://www.esoui.com` (`src/backend.cpp:586-595`); other URLs are refused with a status message. Other opened links are static trusted URLs. |
| Privilege scope | **Pass** | No sudo/elevation in app code. Persistent TTC mode uses user-level `systemctl --user` on Unix and user Scheduled Task with `/RL LIMITED` on Windows (`src/ttcservice.cpp`). |
| Settings and file writes | **Pass** | Settings and cache writes use `QSaveFile` atomic commit with failure handling in the main save path (`settingsSaveIsAtomic` test). Some secondary persistence helpers ignore write failures; see low-risk note. |

## Residual notes and follow-ups (non-blocking)

1. **No response size or archive expansion limits** — `HttpClient::get()` buffers the entire response with `readAll()` (`src/httpclient.cpp:16`), and archive extraction loops do not cap entry count or total uncompressed size (`src/installer.cpp:112`, `src/ttcmanager.cpp:466`). A very large or malicious response could cause high memory/disk use. Recommended future hardening: response size caps and extraction quotas.
2. **Add-on download URL policy** — `Installer::download()` accepts both `http` and `https` download URLs and verifies only MD5 from catalog metadata (`src/installer.cpp:372-393`). Recommend requiring `https` and using a stronger checksum if the catalog supports it.
3. **Add-on data scripts are trusted third-party code** — `DataScriptRunner` runs `DownloadNewData.{sh,ps1,bat,cmd}` from an add-on folder on explicit user action (`src/datascript.cpp:213-265`). Mitigations in place: backup before run, ESO-closed check, explicit trigger, output cap, process-group cancellation. This is a documented design trade-off.
4. **Secondary settings persistence ignores write errors** — some `QSaveFile` paths (e.g. font/theme/PTS/TTC preference helpers) do not surface a failed `commit()`. Low reliability risk, not a security issue.
5. **Restore path entry** — `BackupManager::runRestore()` reads the backup path from the UI plan; rows originate from scanned backups, and `deleteBackup()` is canonical-path-confined. Adding the same canonical confinement check to restore would be useful defense-in-depth.
6. **Environment overrides** — `MMOAM_API_BASE`, `MMOAM_TTC_API_BASE`, `MMOAM_CONFIG_DIR`, `MMOAM_CACHE_DIR`, and `OMARCHY_LOOK_*` are local process-environment hooks used for tests/harness and look screenshots; they are not remote inputs.
7. **qmllint warnings** — three existing `layoutDirection` warnings noted above; non-blocking, unchanged by this review.

## Test coverage summary

The single offscreen Qt test executable covers the main risk areas: settings atomicity and validation, ESO path detection, theme/translator fallbacks, catalog parsing and refresh, archive safety (zip slip, symlinks, Windows names, bad checksums), install/update/remove flows, dependency resolution, SavedVariables and add-on backup/restore/rollback, backup deletion confinement, key bindings, PTS flows, TTC download/allowlist/backoff/service commands, and the new regression tests for UID and restore-manifest path validation.
