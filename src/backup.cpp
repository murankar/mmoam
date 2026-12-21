#include "backup.h"

#include "installpaths.h"
#include "manifest.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

namespace backup {
namespace {

// Recursive copy that never follows a symlink out of the tree: QDir's file
// info lists links as files when they point at files, so skip them explicitly.
bool copyTree(const QString &from, const QString &to, int *fileCount, qint64 *byteCount) {
    QDir source(from);
    if (!source.isReadable() || !QDir().mkpath(to))
        return false;
    const QFileInfoList entries = source.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        const QString target = to + QLatin1Char('/') + entry.fileName();
        if (entry.isDir()) {
            if (!copyTree(entry.absoluteFilePath(), target, fileCount, byteCount))
                return false;
        } else if (entry.isFile() && !entry.isSymLink()) {
            if (!QFile::copy(entry.absoluteFilePath(), target))
                return false;
            if (fileCount) ++*fileCount;
            if (byteCount) *byteCount += entry.size();
        }
    }
    return true;
}

QString uniqueStage(const QString &parent, const QString &prefix) {
    const QString base = parent + QLatin1Char('/') + prefix + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString path = base;
    for (int suffix = 1; QFileInfo::exists(path); ++suffix)
        path = base + QLatin1Char('-') + QString::number(suffix);
    return path;
}

} // namespace

QString root(const QString &backupDir) {
    return backupDir + QStringLiteral("/addons");
}

QString stampDir(const QString &backupDir, qint64 nowMs) {
    const qint64 stamp = nowMs >= 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QString base = root(backupDir) + QLatin1Char('/') + QString::number(stamp);
    QString path = base;
    // Two backups in the same millisecond must not share a directory.
    for (int suffix = 1; QFileInfo::exists(path); ++suffix)
        path = base + QLatin1Char('-') + QString::number(suffix);
    return path;
}

bool writeManifest(const QString &stampDir, const QString &uid, const QStringList &folders,
                   const QString &kind, QString *error) {
    if (!QDir().mkpath(stampDir)) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }
    QJsonObject object;
    object.insert(QStringLiteral("type"), kind);
    object.insert(QStringLiteral("uid"), uid);
    object.insert(QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    QJsonArray files;
    for (const QString &folder : folders)
        files << folder;
    object.insert(QStringLiteral("folders"), files);

    QSaveFile file(stampDir + QStringLiteral("/manifest.json"));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(QJsonDocument(object).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        if (error) *error = QStringLiteral("manifest-write");
        return false;
    }
    return true;
}

bool snapshotFolders(const QString &backupDir, const QString &addonDir, const QStringList &folders,
                     const QString &uid, const QString &kind, QString *error) {
    if (backupDir.isEmpty() || addonDir.isEmpty() || folders.isEmpty()) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }
    const QString stamp = stampDir(backupDir);
    if (!QDir().mkpath(stamp)) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }
    QStringList copied;
    for (const QString &folder : folders) {
        const QString from = addonDir + QLatin1Char('/') + folder;
        if (!QFileInfo::exists(from))
            continue;
        if (!copyTree(from, stamp + QLatin1Char('/') + folder, nullptr, nullptr)) {
            QDir(stamp).removeRecursively();
            if (error) *error = QStringLiteral("copy");
            return false;
        }
        copied << folder;
    }
    if (copied.isEmpty()) {
        QDir(stamp).removeRecursively();
        if (error) *error = QStringLiteral("nothing-to-back-up");
        return false;
    }
    if (!writeManifest(stamp, uid, copied, kind, error)) {
        QDir(stamp).removeRecursively();
        return false;
    }
    return true;
}

bool moveFoldersTo(const QString &stamp, const QString &addonDir, const QStringList &folders,
                   const QString &uid, const QString &kind, QString *error) {
    if (addonDir.isEmpty() || folders.isEmpty()) {
        if (error) *error = QStringLiteral("nothing-to-back-up");
        return false;
    }
    if (!QDir().mkpath(stamp)) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }

    QStringList moved;
    for (const QString &folder : folders) {
        const QString from = addonDir + QLatin1Char('/') + folder;
        if (!QFileInfo::exists(from))
            continue;
        const QString to = stamp + QLatin1Char('/') + folder;
        if (!QFile::rename(from, to)) {
            for (auto it = moved.crbegin(); it != moved.crend(); ++it)
                QFile::rename(stamp + QLatin1Char('/') + *it, addonDir + QLatin1Char('/') + *it);
            QDir(stamp).removeRecursively();
            if (error) *error = QStringLiteral("move");
            return false;
        }
        moved << folder;
    }
    if (moved.isEmpty()) {
        QDir(stamp).removeRecursively();
        if (error) *error = QStringLiteral("nothing-to-back-up");
        return false;
    }
    if (!writeManifest(stamp, uid, moved, kind, error)) {
        for (auto it = moved.crbegin(); it != moved.crend(); ++it)
            QFile::rename(stamp + QLatin1Char('/') + *it, addonDir + QLatin1Char('/') + *it);
        QDir(stamp).removeRecursively();
        return false;
    }
    return true;
}

bool moveFolders(const QString &backupDir, const QString &addonDir, const QStringList &folders,
                 const QString &uid, const QString &kind, QString *error) {
    if (backupDir.isEmpty()) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }
    return moveFoldersTo(stampDir(backupDir), addonDir, folders, uid, kind, error);
}

QString serverDirFromAddonDir(const QString &addonDir) {
    if (addonDir.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(QDir::cleanPath(addonDir)).absolutePath());
}

QString savedVarsDir(const QString &serverDir) {
    return serverDir + QStringLiteral("/SavedVariables");
}

QString addOnSettingsPath(const QString &serverDir) {
    return serverDir + QStringLiteral("/AddOnSettings.txt");
}

bool copyServerProfile(const QString &fromServerDir, const QString &toServerDir, QString *error) {
    const QString from = QDir::cleanPath(fromServerDir);
    const QString to = QDir::cleanPath(toServerDir);
    if (from.isEmpty() || to.isEmpty() || from == to) {
        if (error) *error = QStringLiteral("source");
        return false;
    }
    const QStringList names{QStringLiteral("AddOns"), QStringLiteral("SavedVariables"),
                            QStringLiteral("AddOnSettings.txt")};
    const QString sourceAddons = from + QLatin1Char('/') + names.at(0);
    const QString sourceVars = from + QLatin1Char('/') + names.at(1);
    const QString sourceSettings = from + QLatin1Char('/') + names.at(2);
    const bool haveAddons = QFileInfo(sourceAddons).isDir();
    const bool haveVars = QFileInfo(sourceVars).isDir();
    const bool haveSettings = QFileInfo(sourceSettings).isFile();
    if (!haveAddons && !haveVars) {
        if (error) *error = QStringLiteral("source");
        return false;
    }

    // Nothing may be lost: any non-empty destination component refuses the
    // whole copy before a single byte is written.
    for (const QString &name : names) {
        const QString path = to + QLatin1Char('/') + name;
        const QFileInfo info(path);
        if (info.isDir()) {
            if (!QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty()) {
                if (error) *error = QStringLiteral("exists");
                return false;
            }
        } else if (info.exists()) {
            if (error) *error = QStringLiteral("exists");
            return false;
        }
    }

    if (!QDir().mkpath(to)) {
        if (error) *error = QStringLiteral("copy");
        return false;
    }
    const QString stage = uniqueStage(to, QStringLiteral(".mmoam-copy-"));
    if (!QDir().mkpath(stage)) {
        if (error) *error = QStringLiteral("copy");
        return false;
    }

    QStringList copied;
    auto fail = [&](const QString &token) {
        QDir(stage).removeRecursively();
        if (error) *error = token;
        return false;
    };
    if (haveAddons) {
        if (!copyTree(sourceAddons, stage + QLatin1Char('/') + names.at(0), nullptr, nullptr))
            return fail(QStringLiteral("copy"));
        copied << names.at(0);
    }
    if (haveVars) {
        if (!copyTree(sourceVars, stage + QLatin1Char('/') + names.at(1), nullptr, nullptr))
            return fail(QStringLiteral("copy"));
        copied << names.at(1);
    }
    if (haveSettings) {
        if (!QFile::copy(sourceSettings, stage + QLatin1Char('/') + names.at(2)))
            return fail(QStringLiteral("copy"));
        copied << names.at(2);
    }

    // An empty destination directory would block the rename; it carries
    // nothing, so dropping it cannot lose data.
    QStringList placed;
    auto rollback = [&] {
        for (auto it = placed.crbegin(); it != placed.crend(); ++it) {
            const QString path = to + QLatin1Char('/') + *it;
            if (QFileInfo(path).isDir())
                QDir(path).removeRecursively();
            else
                QFile::remove(path);
        }
        QDir(stage).removeRecursively();
    };
    for (const QString &name : copied) {
        const QString target = to + QLatin1Char('/') + name;
        if (QFileInfo(target).isDir())
            QDir(target).removeRecursively();
        if (!QFile::rename(stage + QLatin1Char('/') + name, target)) {
            rollback();
            if (error) *error = QStringLiteral("rename");
            return false;
        }
        placed << name;
    }
    QDir(stage).removeRecursively();
    return true;
}

QString savedVarsRoot(const QString &backupDir) {
    return backupDir + QStringLiteral("/savedvars");
}

QString savedVarsStampDir(const QString &backupDir, qint64 nowMs) {
    const qint64 stamp = nowMs >= 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QString base = savedVarsRoot(backupDir) + QLatin1Char('/') + QString::number(stamp);
    QString path = base;
    for (int suffix = 1; QFileInfo::exists(path); ++suffix)
        path = base + QLatin1Char('-') + QString::number(suffix);
    return path;
}

SavedVarsInfo backupSavedVars(const QString &backupDir, const QString &serverDir,
                              const QString &addonDir, const QString &label, qint64 nowMs) {
    SavedVarsInfo info;
    const QString liveVars = savedVarsDir(serverDir);
    if (backupDir.isEmpty() || serverDir.isEmpty() || !QFileInfo(liveVars).isDir()) {
        info.error = QStringLiteral("savedvars-missing");
        return info;
    }
    info.stamp = QFileInfo(savedVarsStampDir(backupDir, nowMs)).fileName();
    info.dir = savedVarsRoot(backupDir) + QLatin1Char('/') + info.stamp;
    const QString stage = uniqueStage(savedVarsRoot(backupDir), QStringLiteral(".mmoam-stage-"));
    if (!QDir().mkpath(stage)) {
        info.error = QStringLiteral("backup-dir");
        return info;
    }

    if (!copyTree(liveVars, stage + QStringLiteral("/SavedVariables"), &info.fileCount, &info.byteCount)) {
        QDir(stage).removeRecursively();
        info.error = QStringLiteral("copy");
        return info;
    }
    const QString settings = addOnSettingsPath(serverDir);
    if (QFileInfo::exists(settings)
        && !QFile::copy(settings, stage + QStringLiteral("/AddOnSettings.txt"))) {
        QDir(stage).removeRecursively();
        info.error = QStringLiteral("copy");
        return info;
    }

    // Map each variable declared by an installed add-on to "<VarName>.lua".
    // Both manifest keys count: ESO keeps per-character variables in the same
    // SavedVariables folder, so both can contribute files to this snapshot.
    struct AddonVariables {
        QString folder;
        QString title;
        QStringList variables;
    };
    QList<AddonVariables> addons;
    QSet<QString> known;
    const QList<Manifest> manifests = manifest::scan(addonDir);
    for (const Manifest &entry : manifests) {
        AddonVariables addon;
        addon.folder = entry.folder;
        addon.title = entry.title.isEmpty() ? entry.folder : entry.title;
        addon.variables = entry.savedVariables + entry.savedVariablesPerCharacter;
        for (const QString &variable : addon.variables)
            known.insert(variable.trimmed().toCaseFolded());
        // ESO names the SavedVariables file after the add-on folder, so a
        // folder whose file exists is mapped too.
        known.insert(addon.folder.toCaseFolded());
        addons << addon;
    }
    const QString stagedVars = stage + QStringLiteral("/SavedVariables");
    QHash<QString, QString> luaFiles;
    const QFileInfoList topLua = QDir(stagedVars).entryInfoList({QStringLiteral("*.lua")}, QDir::Files);
    for (const QFileInfo &file : topLua)
        luaFiles.insert(file.completeBaseName().toCaseFolded(), file.fileName());
    QJsonArray addonArray;
    for (const AddonVariables &addon : addons) {
        QStringList files;
        auto addFile = [&](const QString &name) {
            if (!name.isEmpty() && !files.contains(name, Qt::CaseInsensitive))
                files << name;
        };
        for (const QString &variable : addon.variables) {
            const QString name = variable.trimmed();
            if (!name.isEmpty())
                addFile(luaFiles.value(name.toCaseFolded()));
        }
        addFile(luaFiles.value(addon.folder.toCaseFolded()));
        if (files.isEmpty())
            continue;
        QJsonObject object;
        object.insert(QStringLiteral("folder"), addon.folder);
        object.insert(QStringLiteral("title"), addon.title);
        QJsonArray variables;
        for (const QString &variable : addon.variables)
            variables << variable.trimmed();
        object.insert(QStringLiteral("variables"), variables);
        object.insert(QStringLiteral("files"), QJsonArray::fromStringList(files));
        addonArray << object;
        info.addonFolders << addon.folder;
        info.addonNames << addon.title;
    }

    QDirIterator iterator(stagedVars, {QStringLiteral("*.lua")}, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        iterator.next();
        const QString base = iterator.fileInfo().completeBaseName();
        if (!known.contains(base.toCaseFolded()))
            info.unmappedFiles << QDir(stagedVars).relativeFilePath(iterator.filePath());
    }
    info.unmappedFiles.sort();

    QJsonObject manifestObject;
    manifestObject.insert(QStringLiteral("type"), QStringLiteral("savedvars"));
    manifestObject.insert(QStringLiteral("label"), label);
    manifestObject.insert(QStringLiteral("serverDir"), QDir::cleanPath(serverDir));
    manifestObject.insert(QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    manifestObject.insert(QStringLiteral("fileCount"), info.fileCount);
    manifestObject.insert(QStringLiteral("byteCount"), info.byteCount);
    manifestObject.insert(QStringLiteral("addons"), addonArray);
    manifestObject.insert(QStringLiteral("unmappedFiles"), QJsonArray::fromStringList(info.unmappedFiles));

    QSaveFile file(stage + QStringLiteral("/manifest.json"));
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(QJsonDocument(manifestObject).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        QDir(stage).removeRecursively();
        info.error = QStringLiteral("manifest-write");
        return info;
    }
    if (!QFile::rename(stage, info.dir)) {
        QDir(stage).removeRecursively();
        info.error = QStringLiteral("rename");
        return info;
    }
    info.ok = true;
    return info;
}

bool restoreSavedVars(const QString &stampDir, const QString &serverDir, QString *error, qint64 nowMs) {
    const QString source = stampDir + QStringLiteral("/SavedVariables");
    if (serverDir.isEmpty() || !QFileInfo(source).isDir() || !QFileInfo(serverDir).isDir()) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }
    const qint64 stamp = nowMs >= 0 ? nowMs : QDateTime::currentMSecsSinceEpoch();
    const QString tag = QString::number(stamp);
    const QString stage = uniqueStage(serverDir, QStringLiteral(".mmoam-restore-"));
    const QString liveVars = savedVarsDir(serverDir);
    const QString oldVars = serverDir + QStringLiteral("/.mmoam-old-SavedVariables-") + tag;
    const QString liveSettings = addOnSettingsPath(serverDir);
    const QString oldSettings = serverDir + QStringLiteral("/.mmoam-old-AddOnSettings.txt-") + tag;
    const QString stagedSettings = stampDir + QStringLiteral("/AddOnSettings.txt");
    const bool hasSettings = QFileInfo::exists(stagedSettings);

    if (!QDir().mkpath(stage)) {
        if (error) *error = QStringLiteral("backup-dir");
        return false;
    }
    int count = 0;
    qint64 bytes = 0;
    if (!copyTree(source, stage + QStringLiteral("/SavedVariables"), &count, &bytes)) {
        QDir(stage).removeRecursively();
        if (error) *error = QStringLiteral("copy");
        return false;
    }
    if (hasSettings && !QFile::copy(stagedSettings, stage + QStringLiteral("/AddOnSettings.txt"))) {
        QDir(stage).removeRecursively();
        if (error) *error = QStringLiteral("copy");
        return false;
    }

    bool movedOldVars = false;
    bool movedOldSettings = false;
    auto rollback = [&] {
        if (movedOldSettings) {
            QFile::remove(liveSettings);
            QFile::rename(oldSettings, liveSettings);
        }
        if (movedOldVars) {
            QDir(liveVars).removeRecursively();
            QFile::rename(oldVars, liveVars);
        }
        QDir(stage).removeRecursively();
    };

    if (QFileInfo::exists(liveVars)) {
        if (!QFile::rename(liveVars, oldVars)) {
            rollback();
            if (error) *error = QStringLiteral("replace");
            return false;
        }
        movedOldVars = true;
    }
    if (!QFile::rename(stage + QStringLiteral("/SavedVariables"), liveVars)) {
        rollback();
        if (error) *error = QStringLiteral("replace");
        return false;
    }
    if (hasSettings) {
        bool existing = QFileInfo::exists(liveSettings);
        if (existing && !QFile::rename(liveSettings, oldSettings)) {
            rollback();
            if (error) *error = QStringLiteral("replace");
            return false;
        }
        movedOldSettings = existing;
        if (!QFile::rename(stage + QStringLiteral("/AddOnSettings.txt"), liveSettings)) {
            rollback();
            if (error) *error = QStringLiteral("replace");
            return false;
        }
    }
    if (movedOldVars)
        QDir(oldVars).removeRecursively();
    if (movedOldSettings)
        QFile::remove(oldSettings);
    return true;
}

bool restoreAddonBackup(const QString &stampDir, const QString &backupDir,
                        const QString &addonDir, QString *error) {
    const QJsonObject record = readManifest(stampDir);
    QStringList folders;
    for (const QJsonValue &value : record.value(QStringLiteral("folders")).toArray()) {
        const QString folder = value.toString();
        if (folder.isEmpty())
            continue;
        if (!installpaths::isSafeFileComponent(folder)) {
            if (error) *error = QStringLiteral("nothing-to-restore");
            return false;
        }
        folders << folder;
    }
    if (backupDir.isEmpty() || addonDir.isEmpty() || folders.isEmpty()) {
        if (error) *error = QStringLiteral("nothing-to-restore");
        return false;
    }

    // Keep the current versions before the files from the backup arrive.
    // A folder that was removed has no current version, so there is nothing
    // to move aside; restoring it must still work.
    bool haveCurrent = false;
    for (const QString &folder : folders)
        if (QFileInfo::exists(addonDir + QLatin1Char('/') + folder))
            haveCurrent = true;
    const QString safety = backup::stampDir(backupDir);
    if (haveCurrent
        && !moveFoldersTo(safety, addonDir, folders, record.value(QStringLiteral("uid")).toString(),
                          QStringLiteral("restore"), error))
        return false;

    QStringList copied;
    for (const QString &folder : folders) {
        int count = 0;
        qint64 bytes = 0;
        if (!copyTree(stampDir + QLatin1Char('/') + folder, addonDir + QLatin1Char('/') + folder,
                      &count, &bytes)) {
            for (const QString &done : copied)
                QDir(addonDir + QLatin1Char('/') + done).removeRecursively();
            for (const QString &folder2 : folders) {
                const QString old = safety + QLatin1Char('/') + folder2;
                if (!QFileInfo::exists(old))
                    continue;
                QDir(addonDir + QLatin1Char('/') + folder2).removeRecursively();
                QFile::rename(old, addonDir + QLatin1Char('/') + folder2);
            }
            QDir(safety).removeRecursively();
            if (error) *error = QStringLiteral("copy");
            return false;
        }
        copied << folder;
    }
    return true;
}

QJsonObject readManifest(const QString &stampDir) {
    QFile file(stampDir + QStringLiteral("/manifest.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool deleteBackup(const QString &backupDir, const QString &path, QString *error) {
    const QString rootPath = QFileInfo(backupDir).canonicalFilePath();
    const QString target = QFileInfo(path).canonicalFilePath();
    if (rootPath.isEmpty() || target.isEmpty() || target == rootPath
        || !target.startsWith(rootPath + QLatin1Char('/'))) {
        if (error) *error = QStringLiteral("outside");
        return false;
    }
    // A backup is exactly two levels deep: <backupDir>/<kind>/<stamp>.
    const QStringList parts = QDir(rootPath).relativeFilePath(target).split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.size() != 2 || (parts.at(0) != QLatin1String("addons") && parts.at(0) != QLatin1String("savedvars"))
        || parts.at(1).startsWith(QLatin1Char('.'))) {
        if (error) *error = QStringLiteral("outside");
        return false;
    }
    if (!QDir(target).removeRecursively()) {
        if (error) *error = QStringLiteral("delete");
        return false;
    }
    return true;
}

} // namespace backup
