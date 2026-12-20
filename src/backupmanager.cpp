#include "backupmanager.h"

#include "addonindex.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QtConcurrent>

#include <algorithm>

namespace {

// A dated directory starts with epoch milliseconds (M3/M4 used the same
// convention); old manifests without one fall back to their ISO timestamp.
qint64 stampMs(const QString &dirName, const QJsonObject &record) {
    static const QRegularExpression digits(QStringLiteral("^(\\d+)"));
    const QRegularExpressionMatch match = digits.match(dirName);
    if (match.hasMatch())
        return match.captured(1).toLongLong();
    return QDateTime::fromString(record.value(QStringLiteral("timestamp")).toString(), Qt::ISODate).toMSecsSinceEpoch();
}

QString kindOf(const QString &type) {
    if (type == QStringLiteral("savedvars") || type == QStringLiteral("update")
        || type == QStringLiteral("remove") || type == QStringLiteral("restore"))
        return type;
    return QStringLiteral("unknown");
}

#ifdef Q_OS_UNIX
bool isRunningEso(const QString &name) {
    return name.compare(QStringLiteral("eso64.exe"), Qt::CaseInsensitive) == 0
           || name.compare(QStringLiteral("eso64"), Qt::CaseInsensitive) == 0
           || name.compare(QStringLiteral("eso"), Qt::CaseInsensitive) == 0;
}
#endif

} // namespace

BackupManager::BackupManager(AddonIndex *index, QObject *parent)
    : QObject(parent),
      m_index(index),
      m_backupWatcher(new QFutureWatcher<backup::SavedVarsInfo>(this)),
      m_restoreWatcher(new QFutureWatcher<RestoreResult>(this)) {
    connect(m_backupWatcher, &QFutureWatcher<backup::SavedVarsInfo>::finished, this, [this] {
        const backup::SavedVarsInfo info = m_backupWatcher->result();
        m_lock.reset();
        setBusy(false);
        if (info.ok)
            setStatusMessage(tr("SavedVariables backed up: %1 files.").arg(info.fileCount));
        else
            setError(tr("Could not back up SavedVariables."));
        refresh();
        emit operationFinished(info.ok);
    });
    connect(m_restoreWatcher, &QFutureWatcher<RestoreResult>::finished, this, [this] {
        const RestoreResult result = m_restoreWatcher->result();
        m_lock.reset();
        setBusy(false);
        setRestorePlan({}); // closes the confirmation dialog either way
        if (result.ok) {
            setStatusMessage(result.reinstallUids.isEmpty()
                                 ? tr("Backup restored.")
                                 : tr("Backup restored. Reinstalling missing add-ons."));
            const QStringList uids = result.reinstallUids;
            // Installer is a GUI object: queue the request back to this
            // thread even though the file work finished on a worker.
            if (!uids.isEmpty())
                QMetaObject::invokeMethod(this, [this, uids] {
                    if (m_reinstall)
                        m_reinstall(uids);
                }, Qt::QueuedConnection);
        } else {
            setError(result.error);
        }
        refresh();
        emit operationFinished(result.ok);
    });
}

BackupManager::~BackupManager() {
    m_backupWatcher->disconnect(this);
    m_restoreWatcher->disconnect(this);
    m_backupWatcher->waitForFinished();
    m_restoreWatcher->waitForFinished();
    m_lock.reset();
}

void BackupManager::setAddonDir(const QString &dir) {
    const QString clean = QDir::cleanPath(dir);
    if (m_addonDir != clean)
        m_addonDir = clean;
}

void BackupManager::setBackupDir(const QString &dir) {
    const QString clean = QDir::cleanPath(dir);
    if (m_backupDir != clean)
        m_backupDir = clean;
}

void BackupManager::setEsoRunningChecker(std::function<bool()> checker) {
    m_esoRunning = std::move(checker);
}

void BackupManager::setReinstallRequest(std::function<void(const QStringList &)> request) {
    m_reinstall = std::move(request);
}

bool BackupManager::defaultEsoRunning() {
#ifdef Q_OS_UNIX
    QDirIterator processes(QStringLiteral("/proc"), {QStringLiteral("[0-9]*")},
                           QDir::Dirs | QDir::NoDotAndDotDot);
    while (processes.hasNext()) {
        const QString base = processes.next();
        QFile comm(base + QStringLiteral("/comm"));
        if (comm.open(QIODevice::ReadOnly) && isRunningEso(QString::fromUtf8(comm.readAll()).trimmed()))
            return true;
        QFile cmdline(base + QStringLiteral("/cmdline"));
        if (cmdline.open(QIODevice::ReadOnly)) {
            const QString line = QString::fromUtf8(cmdline.readAll()).replace(QChar(0), QChar(' '));
            if (line.contains(QStringLiteral("eso64"), Qt::CaseInsensitive))
                return true;
        }
    }
    return false;
#else
    // Windows has no /proc, so the running-game check has no equivalent here
    // yet. It reports "not running", which never blocks the user; the check
    // is injectable, so this only affects the default.
    return false;
#endif
}

bool BackupManager::esoRunning() const {
    return m_esoRunning ? m_esoRunning() : defaultEsoRunning();
}

void BackupManager::setStatusMessage(const QString &message) {
    if (m_statusMessage != message) {
        m_statusMessage = message;
        emit statusMessageChanged();
    }
}

void BackupManager::setError(const QString &message) {
    if (m_error != message) {
        m_error = message;
        emit errorChanged();
    }
}

void BackupManager::setBusy(bool busy) {
    if (m_busy != busy) {
        m_busy = busy;
        emit busyChanged();
    }
}

void BackupManager::setRestorePlan(const QVariantMap &plan) {
    if (m_restorePlan != plan) {
        m_restorePlan = plan;
        emit restorePlanChanged();
    }
}

QString BackupManager::uidForFolder(const QString &folder) const {
    if (!m_index || folder.isEmpty())
        return {};
    const QString needle = folder.toCaseFolded();
    for (const QVariant &entry : m_index->addons()) {
        const QVariantMap addon = entry.toMap();
        for (const QVariant &value : addon.value(QStringLiteral("dirs")).toList())
            if (value.toString().toCaseFolded() == needle)
                return addon.value(QStringLiteral("uid")).toString();
    }
    return {};
}

QString BackupManager::nameForFolder(const QString &folder) const {
    const QString uid = uidForFolder(folder);
    if (!uid.isEmpty()) {
        const QString name = m_index->addonFor(uid).value(QStringLiteral("name")).toString();
        if (!name.isEmpty())
            return name;
    }
    return folder;
}

QVariantMap BackupManager::planFor(const QString &path) const {
    QVariantMap plan;
    const QString clean = QFileInfo(path).absoluteFilePath();
    if (clean.isEmpty() || !QFileInfo(clean).isDir())
        return plan;
    const QJsonObject record = backup::readManifest(clean);
    const QString kind = kindOf(record.value(QStringLiteral("type")).toString());
    plan.insert(QStringLiteral("path"), clean);
    plan.insert(QStringLiteral("kind"), kind);
    plan.insert(QStringLiteral("label"), record.value(QStringLiteral("label")).toString());
    plan.insert(QStringLiteral("timestamp"), stampMs(QFileInfo(clean).fileName(), record));

    QStringList addonNames;
    QStringList uids;
    QStringList missing;
    QStringList cannot;
    QStringList folders;
    QVariantList addons;

    if (kind == QStringLiteral("savedvars")) {
        for (const QJsonValue &value : record.value(QStringLiteral("addons")).toArray()) {
            const QJsonObject object = value.toObject();
            const QString folder = object.value(QStringLiteral("folder")).toString();
            const QString title = object.value(QStringLiteral("title")).toString().isEmpty()
                                      ? nameForFolder(folder) : object.value(QStringLiteral("title")).toString();
            const bool present = !folder.isEmpty() && QFileInfo::exists(m_addonDir + QLatin1Char('/') + folder);
            const QString uid = present ? QString() : uidForFolder(folder);
            QVariantMap row;
            row.insert(QStringLiteral("name"), title);
            row.insert(QStringLiteral("folder"), folder);
            row.insert(QStringLiteral("present"), present);
            row.insert(QStringLiteral("uid"), uid);
            addons << row;
            addonNames << title;
            if (!present) {
                missing << title;
                if (uid.isEmpty())
                    cannot << title;
                else
                    uids << uid;
            }
        }
        plan.insert(QStringLiteral("fileCount"), record.value(QStringLiteral("fileCount")).toInt());
        plan.insert(QStringLiteral("byteCount"), record.value(QStringLiteral("byteCount")).toVariant().toLongLong());
    } else {
        for (const QJsonValue &value : record.value(QStringLiteral("folders")).toArray()) {
            const QString folder = value.toString();
            if (folder.isEmpty())
                continue;
            folders << folder;
            const QString name = nameForFolder(folder);
            addonNames << name;
            QVariantMap row;
            row.insert(QStringLiteral("name"), name);
            row.insert(QStringLiteral("folder"), folder);
            row.insert(QStringLiteral("present"), QFileInfo::exists(m_addonDir + QLatin1Char('/') + folder));
            addons << row;
        }
        plan.insert(QStringLiteral("fileCount"), folders.size());
    }

    plan.insert(QStringLiteral("addons"), addons);
    plan.insert(QStringLiteral("folders"), folders);
    plan.insert(QStringLiteral("addonNames"), addonNames.join(QStringLiteral(", ")));
    plan.insert(QStringLiteral("missingNames"), missing.join(QStringLiteral(", ")));
    plan.insert(QStringLiteral("cannotReinstallNames"), cannot.join(QStringLiteral(", ")));
    plan.insert(QStringLiteral("missingCount"), missing.size());
    plan.insert(QStringLiteral("uids"), uids);
    plan.insert(QStringLiteral("willBackUpFirst"), true);
    plan.insert(QStringLiteral("esoRunning"), esoRunning());
    return plan;
}

QVariantList BackupManager::scanBackups() const {
    QVariantList rows;
    if (m_backupDir.isEmpty())
        return rows;
    for (const QString &kindDir : {backup::root(m_backupDir), backup::savedVarsRoot(m_backupDir)}) {
        QDir parent(kindDir);
        if (!parent.isReadable())
            continue;
        for (const QFileInfo &info : parent.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (info.fileName().startsWith(QLatin1Char('.')))
                continue;
            const QJsonObject record = backup::readManifest(info.absoluteFilePath());
            QStringList names;
            if (record.value(QStringLiteral("type")).toString() == QStringLiteral("savedvars")) {
                for (const QJsonValue &value : record.value(QStringLiteral("addons")).toArray()) {
                    const QString title = value.toObject().value(QStringLiteral("title")).toString();
                    names << (title.isEmpty() ? nameForFolder(value.toObject().value(QStringLiteral("folder")).toString())
                                              : title);
                }
            } else {
                for (const QJsonValue &value : record.value(QStringLiteral("folders")).toArray())
                    names << nameForFolder(value.toString());
            }
            names.removeDuplicates();
            const int files = record.value(QStringLiteral("fileCount")).toInt();
            const qint64 bytes = static_cast<qint64>(record.value(QStringLiteral("byteCount")).toVariant().toLongLong());
            const QString detail = kindOf(record.value(QStringLiteral("type")).toString()) == QStringLiteral("savedvars")
                                       ? tr("%1 files · %2").arg(files).arg(QLocale().formattedDataSize(bytes))
                                       : tr("%1 add-on folders").arg(names.size());
            QVariantMap row;
            row.insert(QStringLiteral("path"), info.absoluteFilePath());
            row.insert(QStringLiteral("kind"), kindOf(record.value(QStringLiteral("type")).toString()));
            row.insert(QStringLiteral("label"), record.value(QStringLiteral("label")).toString());
            row.insert(QStringLiteral("timestamp"), stampMs(info.fileName(), record));
            row.insert(QStringLiteral("addons"), names);
            row.insert(QStringLiteral("addonNames"), names.join(QStringLiteral(", ")));
            row.insert(QStringLiteral("fileCount"), files);
            row.insert(QStringLiteral("byteCount"), bytes);
            row.insert(QStringLiteral("detail"), detail);
            rows << row;
        }
    }
    std::sort(rows.begin(), rows.end(), [](const QVariant &a, const QVariant &b) {
        const qint64 left = a.toMap().value(QStringLiteral("timestamp")).toLongLong();
        const qint64 right = b.toMap().value(QStringLiteral("timestamp")).toLongLong();
        if (left != right)
            return left > right;
        return a.toMap().value(QStringLiteral("path")).toString()
               < b.toMap().value(QStringLiteral("path")).toString();
    });
    return rows;
}

void BackupManager::refresh() {
    m_backups = scanBackups();
    emit backupsChanged();
}

backup::SavedVarsInfo BackupManager::runBackup() {
    return backup::backupSavedVars(m_backupDir, backup::serverDirFromAddonDir(m_addonDir),
                                   m_addonDir, QStringLiteral("manual"));
}

BackupManager::RestoreResult BackupManager::runRestore(const QVariantMap &plan) {
    RestoreResult result;
    const QString path = plan.value(QStringLiteral("path")).toString();
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        result.error = tr("That backup no longer exists.");
        return result;
    }
    if (esoRunning()) {
        result.error = tr("Close The Elder Scrolls Online first");
        return result;
    }
    const QString kind = plan.value(QStringLiteral("kind")).toString();
    if (kind == QStringLiteral("savedvars") || kind == QStringLiteral("unknown")) {
        const QString server = backup::serverDirFromAddonDir(m_addonDir);
        // No restore overwrites current settings before a safety snapshot.
        const backup::SavedVarsInfo safety = backup::backupSavedVars(
            m_backupDir, server, m_addonDir, QStringLiteral("pre-restore"));
        if (!safety.ok) {
            result.error = tr("Could not back up the current SavedVariables; nothing was restored.");
            return result;
        }
        if (!backup::restoreSavedVars(path, server)) {
            result.error = tr("Could not restore the backup. The previous files were kept.");
            return result;
        }
        result.ok = true;
        for (const QVariant &value : plan.value(QStringLiteral("uids")).toList())
            if (!value.toString().isEmpty())
                result.reinstallUids << value.toString();
        result.reinstallUids.removeDuplicates();
    } else {
        if (!backup::restoreAddonBackup(path, m_backupDir, m_addonDir)) {
            result.error = tr("Could not restore the add-on files. The previous versions were kept.");
            return result;
        }
        result.ok = true;
    }
    return result;
}

void BackupManager::backUpNow() {
    if (m_busy)
        return;
    if (m_addonDir.isEmpty() || m_backupDir.isEmpty()
        || !QFileInfo(backup::savedVarsDir(backup::serverDirFromAddonDir(m_addonDir))).isDir()) {
        setError(tr("Set your add-on and backup folders in Settings before backing up."));
        return;
    }
    setError({});
    setBusy(true);
    m_lock = std::make_unique<QEventLoopLocker>();
    m_backupWatcher->setFuture(QtConcurrent::run([this] { return runBackup(); }));
}

void BackupManager::prepareRestore(const QString &path) {
    setError({});
    setRestorePlan(planFor(path));
}

void BackupManager::cancelRestore() {
    setRestorePlan({});
}

void BackupManager::confirmRestore() {
    if (m_busy || m_restorePlan.isEmpty())
        return;
    if (esoRunning()) {
        setError(tr("Close The Elder Scrolls Online first"));
        emit operationFinished(false);
        return;
    }
    setError({});
    setBusy(true);
    m_lock = std::make_unique<QEventLoopLocker>();
    const QVariantMap plan = m_restorePlan;
    m_restoreWatcher->setFuture(QtConcurrent::run([this, plan] { return runRestore(plan); }));
}

bool BackupManager::deleteBackup(const QString &path) {
    QString error;
    if (!backup::deleteBackup(m_backupDir, path, &error)) {
        setError(tr("Could not delete that backup."));
        return false;
    }
    setError({});
    setStatusMessage(tr("Backup deleted."));
    refresh();
    return true;
}

void BackupManager::clearError() {
    setError({});
}
