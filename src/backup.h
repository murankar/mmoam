#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// Shared layout for every backup under the same root, so a SavedVariables
// snapshot sits next to the add-on folders of an update or removal:
//   <backupDir>/addons/<timestamp>/<folder>/...
//   <backupDir>/savedvars/<timestamp>/SavedVariables/...
//   <backupDir>/savedvars/<timestamp>/AddOnSettings.txt
// Every dated directory carries a manifest.json.
namespace backup {

QString root(const QString &backupDir);
QString stampDir(const QString &backupDir, qint64 nowMs = -1);

// Writes manifest.json describing one dated add-on backup. Errors are plain
// tokens; callers turn them into translated messages.
bool writeManifest(const QString &stampDir, const QString &uid, const QStringList &folders,
                   const QString &kind, QString *error);

// Copies whole folders out of addonDir into a new dated backup and records
// them (used before running an add-on's own data script, which may replace
// files in place). On failure the partial backup is removed.
bool snapshotFolders(const QString &backupDir, const QString &addonDir, const QStringList &folders,
                     const QString &uid, const QString &kind, QString *error);

// Moves whole folders out of addonDir into a new dated backup and records
// them. On any failure every folder moved so far is restored and no backup is
// left behind, so the caller can safely abort.
bool moveFolders(const QString &backupDir, const QString &addonDir, const QStringList &folders,
                 const QString &uid, const QString &kind, QString *error);
// Same, into a stamp the caller already chose (used when a later rollback has
// to find the safety backup again).
bool moveFoldersTo(const QString &stamp, const QString &addonDir, const QStringList &folders,
                   const QString &uid, const QString &kind, QString *error);

// SavedVariables live in the parent of AddOns, not inside it.
QString serverDirFromAddonDir(const QString &addonDir);

// Copies a whole server profile (AddOns/, SavedVariables/, AddOnSettings.txt)
// from one server dir into a sibling (e.g. live -> pts). Never modifies the
// source. Refuses to overwrite a non-empty destination. Error tokens:
// "source", "exists", "copy", "rename".
bool copyServerProfile(const QString &fromServerDir, const QString &toServerDir,
                       QString *error = nullptr);
QString savedVarsDir(const QString &serverDir);
QString addOnSettingsPath(const QString &serverDir);
QString savedVarsRoot(const QString &backupDir);
// Collision suffix keeps two snapshots in the same millisecond separate.
QString savedVarsStampDir(const QString &backupDir, qint64 nowMs = -1);

struct SavedVarsInfo {
    bool ok = false;
    QString dir;                 // final dated directory
    QString stamp;               // its name
    QString error;               // plain token on failure
    QStringList addonFolders;    // add-ons whose SavedVariables files were found
    QStringList addonNames;
    QStringList unmappedFiles;   // .lua files no installed add-on declared
    int fileCount = 0;
    qint64 byteCount = 0;
};

// Copies the WHOLE SavedVariables folder (recursively) plus AddOnSettings.txt
// into a staging directory next to the final one, writes manifest.json, then
// renames staging into place. `label` is recorded for the UI ("manual" or
// "pre-restore"). Pass nowMs in tests for deterministic directory names.
SavedVarsInfo backupSavedVars(const QString &backupDir, const QString &serverDir,
                              const QString &addonDir, const QString &label,
                              qint64 nowMs = -1);

// Replaces the live SavedVariables folder (and AddOnSettings.txt when the
// backup has one) by copying to a sibling staging folder and swapping names.
// A failure after the swap restores the old files and removes staging.
bool restoreSavedVars(const QString &stampDir, const QString &serverDir,
                      QString *error = nullptr, qint64 nowMs = -1);

// Copies the folders of an add-on backup back into AddOns, after moving the
// current versions into a fresh add-on backup so they are never lost.
bool restoreAddonBackup(const QString &stampDir, const QString &backupDir,
                        const QString &addonDir, QString *error = nullptr);

// Lenient manifest read: a missing or malformed file yields an empty object
// and the UI shows the backup as an unknown type.
QJsonObject readManifest(const QString &stampDir);

// Removes exactly one <backupDir>/<kind>/<stamp> directory. Anything that
// resolves outside backupDir (e.g. a "../" path) is refused.
bool deleteBackup(const QString &backupDir, const QString &path, QString *error = nullptr);

} // namespace backup
