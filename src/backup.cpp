#include "backup.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace backup {

QString root(const QString &backupDir) {
    return backupDir + QStringLiteral("/addons");
}

QString stampDir(const QString &backupDir) {
    const QString base = root(backupDir) + QLatin1Char('/') + QString::number(QDateTime::currentMSecsSinceEpoch());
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

bool moveFolders(const QString &backupDir, const QString &addonDir, const QStringList &folders,
                 const QString &uid, const QString &kind, QString *error) {
    if (backupDir.isEmpty() || addonDir.isEmpty() || folders.isEmpty()) {
        if (error) *error = QStringLiteral("nothing-to-back-up");
        return false;
    }
    const QString stamp = stampDir(backupDir);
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

} // namespace backup
