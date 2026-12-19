#pragma once

#include <QString>
#include <QStringList>

// Shared layout for every add-on backup, so M5 can add SavedVariables next to
// the add-on folders under the same dated directory:
//   <backupDir>/addons/<timestamp>/<folder>/...
//   <backupDir>/addons/<timestamp>/manifest.json
namespace backup {

QString root(const QString &backupDir);
QString stampDir(const QString &backupDir);

// Writes manifest.json describing one dated backup. Errors are plain tokens;
// callers turn them into translated messages.
bool writeManifest(const QString &stampDir, const QString &uid, const QStringList &folders,
                   const QString &kind, QString *error);

// Moves whole folders out of addonDir into a new dated backup and records
// them. On any failure every folder moved so far is restored and no backup is
// left behind, so the caller can safely abort.
bool moveFolders(const QString &backupDir, const QString &addonDir, const QStringList &folders,
                 const QString &uid, const QString &kind, QString *error);

} // namespace backup
