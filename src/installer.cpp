#include "installer.h"

#include "addonindex.h"
#include "backup.h"

#include <archive.h>
#include <archive_entry.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QtConcurrent>

namespace {

// libarchive is already part of the Omarchy base system (it builds pacman),
// so no extra archive tool is needed. Checking entries ourselves rejects zip
// slip and links before anything is written, even though the disk writer also
// has its own security flags.
bool safeEntry(const QString &raw) {
    if (raw.isEmpty() || raw.contains(QChar(0)) || raw.startsWith(QLatin1Char('/')) || raw.contains(QLatin1Char('\\'))
        || raw.contains(QLatin1Char(':')))
        return false;
    const QString clean = QDir::cleanPath(raw);
    if (clean == QStringLiteral("..") || clean.startsWith(QStringLiteral("../")) || clean.startsWith(QLatin1Char('/')))
        return false;
    for (const QString &part : raw.split(QLatin1Char('/'), Qt::SkipEmptyParts))
        if (part == QStringLiteral(".."))
            return false;
    return true;
}

struct Reader {
    archive *handle = archive_read_new();
    ~Reader() { archive_read_free(handle); }
};

struct Writer {
    archive *handle = archive_write_disk_new();
    ~Writer() { archive_write_free(handle); }
};

// Returns an empty string on success, or a short token the GUI thread turns
// into a translated message.
QString unpackZip(const QString &zip, const QString &staging) {
    Reader reader;
    Writer writer;
    if (!reader.handle || !writer.handle)
        return QStringLiteral("corrupt");
    archive_read_support_filter_all(reader.handle);
    archive_read_support_format_all(reader.handle);
    if (archive_read_open_filename(reader.handle, zip.toUtf8().constData(), 16384) != ARCHIVE_OK)
        return QStringLiteral("corrupt");

    // Paths are absolute because the disk writer extracts into our staging
    // directory; safeEntry() has already rejected absolute paths from the
    // archive itself, so SECURE_NOABSOLUTEPATHS must not be set here.
    archive_write_disk_set_options(writer.handle,
                                   ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS
                                       | ARCHIVE_EXTRACT_NO_OVERWRITE);
    archive_write_disk_set_standard_lookup(writer.handle);

    archive_entry *entry = nullptr;
    int status = ARCHIVE_OK;
    while ((status = archive_read_next_header(reader.handle, &entry)) == ARCHIVE_OK) {
        const QString name = QString::fromUtf8(archive_entry_pathname(entry));
        if (!safeEntry(name))
            return QStringLiteral("unsafe");
        // Only plain files and directories; symlinks, hardlinks, devices and
        // FIFOs can escape the staging tree or point outside it.
        const auto type = archive_entry_filetype(entry);
        if ((type != AE_IFREG && type != AE_IFDIR) || archive_entry_hardlink(entry) != nullptr)
            return QStringLiteral("unsupported");

        const QByteArray target = (staging + QLatin1Char('/') + name).toUtf8();
        archive_entry_set_pathname(entry, target.constData());
        if (archive_write_header(writer.handle, entry) != ARCHIVE_OK)
            return QStringLiteral("corrupt");
        if (type == AE_IFREG) {
            const void *buffer = nullptr;
            size_t size = 0;
            la_int64_t offset = 0;
            while ((status = archive_read_data_block(reader.handle, &buffer, &size, &offset)) == ARCHIVE_OK) {
                if (archive_write_data_block(writer.handle, buffer, size, offset) != ARCHIVE_OK)
                    return QStringLiteral("corrupt");
            }
            if (status != ARCHIVE_EOF)
                return QStringLiteral("corrupt");
        }
        archive_write_finish_entry(writer.handle);
    }
    return status == ARCHIVE_EOF ? QString() : QStringLiteral("corrupt");
}

bool matchesFolder(const QString &name, const QStringList &dirs) {
    if (dirs.isEmpty())
        return true;
    for (const QString &dir : dirs)
        if (name.compare(dir, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

void removeTree(const QString &path) {
    QDir(path).removeRecursively();
}

} // namespace

Installer::Installer(AddonIndex *index, const QString &cacheDir, QObject *parent)
    : QObject(parent),
      m_index(index),
      m_cacheDir(QDir::cleanPath(cacheDir.isEmpty()
                                     ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                                     : cacheDir)),
      m_watcher(new QFutureWatcher<void>(this)) {
    connect(m_watcher, &QFutureWatcherBase::finished, this, &Installer::extractionFinished);
}

Installer::~Installer() {
    // Do not let a worker's callback find a half-destroyed installer.
    m_watcher->disconnect(this);
    m_watcher->waitForFinished();
}

void Installer::setAddonDir(const QString &dir) {
    const QString clean = QDir::cleanPath(dir);
    if (m_addonDir == clean)
        return;
    m_addonDir = clean;
    emit addonDirChanged();
    rescan();
}

void Installer::setBackupDir(const QString &dir) {
    const QString clean = QDir::cleanPath(dir);
    if (m_backupDir == clean)
        return;
    m_backupDir = clean;
    emit backupDirChanged();
}

void Installer::rescan() {
    if (!m_index)
        return;
    QStringList folders;
    if (!m_addonDir.isEmpty()) {
        for (const QFileInfo &info : QDir(m_addonDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (!info.fileName().startsWith(QStringLiteral(".mmoam-")))
                folders << info.fileName();
    }
    m_index->setInstalledFolders(folders);
}

void Installer::setError(const QString &message) {
    if (m_error != message) {
        m_error = message;
        emit errorChanged();
    }
}

void Installer::updateItems() {
    emit itemsChanged();
    emit progressChanged();
}

void Installer::setItemState(int index, const QString &state, const QString &itemError) {
    if (index < 0 || index >= m_items.size())
        return;
    QVariantMap item = m_items.at(index).toMap();
    item.insert("state", state);
    item.insert("error", itemError);
    item.insert("progress", state == QStringLiteral("done") ? 1
                           : state == QStringLiteral("extracting") ? 0.8
                           : state == QStringLiteral("verifying") ? 0.5
                           : state == QStringLiteral("downloading") ? 0.2 : 0);
    m_items[index] = item;
    updateItems();
}

void Installer::begin(const QVariantList &uids, bool updateMode) {
    if (m_running) {
        setError(tr("An install is already running."));
        return;
    }
    if (uids.isEmpty() || m_addonDir.isEmpty() || !m_index) {
        setError(tr("Choose add-ons and set your add-on folder first."));
        return;
    }
    if (updateMode && m_backupDir.isEmpty()) {
        setError(tr("Set your backup folder in Settings before updating add-ons."));
        return;
    }
    setError(QString());
    m_updateMode = updateMode;
    m_items.clear();
    for (const QVariant &value : uids) {
        const QString uid = value.toString();
        QVariantMap item;
        item.insert("uid", uid);
        item.insert("name", m_index->addonFor(uid).value("name").toString());
        item.insert("state", QStringLiteral("queued"));
        item.insert("error", QString());
        item.insert("progress", 0);
        m_items << item;
    }
    m_total = m_items.size();
    m_completed = 0;
    m_currentName.clear();
    updateItems();
    m_running = true;
    emit runningChanged();
    // The window can close now: the app must stay alive until this finishes.
    m_jobLock = std::make_unique<QEventLoopLocker>();
    next();
}

void Installer::install(const QVariantList &uids) {
    begin(uids, false);
}

void Installer::update(const QVariantList &uids) {
    begin(uids, true);
}

void Installer::next() {
    if (!m_running)
        return;
    int index = -1;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items.at(i).toMap().value("state").toString() == QStringLiteral("queued")) {
            index = i;
            break;
        }
    if (index < 0) {
        complete();
        return;
    }
    const QString uid = m_items.at(index).toMap().value("uid").toString();
    m_currentName = m_items.at(index).toMap().value("name").toString();
    emit progressChanged();
    setItemState(index, QStringLiteral("downloading"));
    QPointer<Installer> self(this);
    m_index->requestDetails(uid, [self, index, uid](const QVariantMap &details, const QString &error) {
        if (!self)
            return;
        if (!error.isEmpty()) {
            self->failItem(index, error);
            return;
        }
        self->download(index, uid, details);
    });
}

void Installer::download(int index, const QString &uid, const QVariantMap &details) {
    const QUrl url(details.value("downloadUrl").toString());
    if (url.isEmpty() || !url.isValid() || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https"))) {
        failItem(index, tr("This add-on has no usable download link."));
        return;
    }
    QPointer<Installer> self(this);
    m_index->fetchBytes(url, [self, index, uid, details](const QByteArray &data, const QString &error) {
        if (!self)
            return;
        if (!error.isEmpty()) {
            self->failItem(index, error);
            return;
        }
        self->setItemState(index, QStringLiteral("verifying"));
        const QString expected = details.value("md5").toString();
        if (expected.isEmpty()) {
            self->failItem(index, tr("This add-on has no checksum to verify."));
            return;
        }
        const QString actual = QString::fromLatin1(
            QCryptographicHash::hash(data, QCryptographicHash::Md5).toHex());
        if (actual.compare(expected, Qt::CaseInsensitive) != 0) {
            self->failItem(index, tr("Checksum mismatch for %1; the download was discarded.").arg(uid));
            return;
        }
        self->startExtraction(index, uid, data, details);
    });
}

void Installer::startExtraction(int index, const QString &uid, const QByteArray &zip, const QVariantMap &details) {
    QDir().mkpath(m_cacheDir + "/downloads");
    const QString zipPath = m_cacheDir + "/downloads/" + uid + ".zip";
    QSaveFile file(zipPath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(zip) != zip.size() || !file.commit()) {
        failItem(index, tr("Could not save the downloaded archive."));
        return;
    }

    // Staging lives inside AddOns, so the final move is a rename on the same
    // filesystem and never leaves a half-extracted addon behind.
    m_staging = std::make_unique<QTemporaryDir>(m_addonDir + "/.mmoam-stage-XXXXXX");
    if (!m_staging->isValid()) {
        m_staging.reset();
        failItem(index, tr("Could not create a staging folder in the add-on folder."));
        return;
    }

    setItemState(index, QStringLiteral("extracting"));
    m_activeIndex = index;
    m_activeUid = uid;
    m_activeDirs = details.value("dirs").toStringList();
    m_activeJob = std::make_shared<Job>();
    const QString stage = m_staging->path();
    auto job = m_activeJob;
    m_watcher->setFuture(QtConcurrent::run([zipPath, stage, job] { job->error = unpackZip(zipPath, stage); }));
}

void Installer::extractionFinished() {
    if (!m_running || m_activeIndex < 0 || !m_activeJob)
        return;
    const int index = m_activeIndex;
    const QString uid = m_activeUid;
    const QStringList dirs = m_activeDirs;
    const QString reason = m_activeJob->error;
    m_activeIndex = -1;
    m_activeJob.reset();

    if (!reason.isEmpty()) {
        m_staging.reset();
        if (reason == QStringLiteral("unsafe"))
            failItem(index, tr("The archive contains unsafe paths and was rejected."));
        else if (reason == QStringLiteral("unsupported"))
            failItem(index, tr("The archive contains links or special files and was rejected."));
        else
            failItem(index, tr("The downloaded archive is corrupt."));
        return;
    }

    QString error;
    const bool moved = moveIntoPlace(uid, dirs, &error);
    m_staging.reset();
    if (!moved) {
        failItem(index, error);
        return;
    }
    rescan();
    setItemState(index, QStringLiteral("done"));
    ++m_completed;
    updateItems();
    next();
}

bool Installer::moveIntoPlace(const QString &uid, const QStringList &dirs, QString *error) {
    const QDir staging(m_staging->path());
    QList<QPair<QString, QString>> moves;
    for (const QFileInfo &info : staging.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot)) {
        if (matchesFolder(info.fileName(), dirs))
            moves << qMakePair(info.absoluteFilePath(), m_addonDir + QLatin1Char('/') + info.fileName());
    }
    if (moves.isEmpty()) {
        *error = tr("The archive did not contain the expected add-on folder.");
        return false;
    }

    // An update keeps every replaced folder under the shared backup layout;
    // a plain install only needs a temporary copy until the move succeeds.
    const QString stamp = m_updateMode ? backup::stampDir(m_backupDir) : QString();
    if (m_updateMode && !QDir().mkpath(stamp)) {
        *error = tr("Could not create the backup folder.");
        return false;
    }

    // Each old folder is kept until its replacement is in place; a failure
    // restores every old folder and removes every new one.
    QList<QPair<QString, QString>> backups; // target, backup
    QStringList placed;
    auto rollback = [&] {
        for (const QString &path : placed)
            removeTree(path);
        for (auto it = backups.crbegin(); it != backups.crend(); ++it) {
            removeTree(it->first);
            QFile::rename(it->second, it->first);
        }
        if (!stamp.isEmpty())
            QDir(stamp).removeRecursively();
    };

    for (const auto &move : moves) {
        const QString name = QFileInfo(move.first).fileName();
        if (QFileInfo::exists(move.second)) {
            const QString old = m_updateMode
                                    ? stamp + QLatin1Char('/') + name
                                    : m_addonDir + QStringLiteral("/.mmoam-old-") + uid + QLatin1Char('-') + name
                                          + QLatin1Char('-') + QString::number(QDateTime::currentMSecsSinceEpoch());
            if (!QFile::rename(move.second, old)) {
                rollback();
                *error = tr("Could not replace the existing add-on folder.");
                return false;
            }
            backups << qMakePair(move.second, old);
        }
        if (!QFile::rename(move.first, move.second)) {
            if (!backups.isEmpty() && backups.last().first == move.second)
                QFile::rename(backups.last().second, move.second);
            rollback();
            *error = tr("Could not move the add-on into place.");
            return false;
        }
        placed << move.second;
    }
    if (m_updateMode) {
        QStringList backed;
        for (const auto &entry : backups)
            backed << QFileInfo(entry.second).fileName();
        QString manifestError;
        if (!backed.isEmpty() && !backup::writeManifest(stamp, uid, backed, QStringLiteral("update"), &manifestError)) {
            rollback();
            *error = tr("Could not write the backup manifest.");
            return false;
        }
    } else {
        for (const auto &entry : backups)
            removeTree(entry.second);
    }
    return true;
}

void Installer::failItem(int index, const QString &message) {
    setItemState(index, QStringLiteral("failed"), message);
    ++m_completed;
    updateItems();
    next();
}

void Installer::complete() {
    m_running = false;
    m_jobLock.reset();
    emit runningChanged();
    emit finished(m_completed == m_total);
}

void Installer::clear() {
    if (m_running)
        return;
    m_items.clear();
    m_completed = 0;
    m_total = 0;
    m_currentName.clear();
    setError(QString());
    updateItems();
}
