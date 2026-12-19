#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// One ESO add-on folder, parsed from <AddOnsDir>/<Folder>/<Folder>.txt (or
// .xml/.addon). Parsing is deliberately lenient: a missing or malformed file
// yields an invalid entry with its folder still filled in, so the UI can show
// it instead of silently hiding it.
struct Manifest {
    QString folder;
    QString manifestPath;
    QString title;
    QString author;
    QString version;
    QString apiVersion;
    int addonVersion = 0;
    bool isLibrary = false;
    // Kept as written, so "LibStub >=1.0" survives for display in M4.
    QStringList dependsOn;
    QStringList optionalDependsOn;
    QStringList savedVariables;
    QStringList savedVariablesPerCharacter;
    QStringList loadBefore;
    QStringList loadAfter;
    QStringList loadDependency;
    QString description;
    QString donation;
    QString website;
    bool valid = false;
};

namespace manifest {

Manifest parse(const QString &path, const QString &folder);

// Every non-hidden directory in addonDir, including those without a manifest
// (valid == false). Staging and old-folder debris are skipped.
QList<Manifest> scan(const QString &addonDir);

// Libraries bundled inside a top-level add-on folder, e.g.
// <addon>/<lib>/<lib>.txt or <addon>/libs/<lib>/<lib>.txt. Only subfolders
// whose own manifest matches their folder name are returned; hidden folders
// and names already represented at top level are skipped. Used for dependency
// resolution only, never for Installed rows.
QList<Manifest> scanBundledLibraries(const QString &addonDir);

// mmoui's UIVersion is the source's canonical version. Compare exactly after
// trimming, then fall back to a numeric/semver-ish token comparison so
// "2.0" and "2.00" are the same release while "2.0 r43" is a different one.
bool sameVersion(const QString &installed, const QString &available);
QString normalizeVersion(const QString &version);

// "LibStub >=1.0" -> "LibStub"; names with spaces are left intact.
QString dependencyName(const QString &entry);

} // namespace manifest
