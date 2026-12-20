#include "installer.h"

#include "addonindex.h"
#include "backup.h"
#include "installpaths.h"
#include "logging.h"
#include "manifest.h"

#include <archive.h>
#include <archive_entry.h>

// mode_t, for the archive entry's permission bits. It is a Unix type, but
// Windows toolchains provide it too, and libarchive's Windows writer reads
// the mode to decide the read-only attribute.
#include <sys/types.h>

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

#include <algorithm>

namespace {

// libarchive is already part of the Omarchy base system (it builds pacman),
// so no extra archive tool is needed. Checking entries ourselves rejects zip
// slip and links before anything is written, even though the disk writer also
// has its own security flags.
//
// The rules live in installpaths, so the Windows ones (reserved device
// names, forbidden characters) can be checked on any platform.
bool safeEntry(const QString &raw) {
    return installpaths::isSafeArchivePath(installpaths::isWindows(), raw);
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

        // ESOUI zips often carry restrictive Unix modes (e.g. 0500 dirs,
        // 0400 files). The disk writer applies each entry's permissions as it
        // goes, so make sure the owner can still write into every extracted
        // directory and update every file, while keeping the other bits.
        //
        // This also matters on Windows, where there are no Unix permission
        // bits: libarchive's Windows writer reads the mode and maps a
        // missing write bit to the read-only file attribute, so a 0400 entry
        // would land as a read-only file that the next install could not
        // replace and the staging cleanup could not delete. Widening the
        // mode keeps the file writable everywhere.
        mode_t perm = archive_entry_perm(entry);
        if (type == AE_IFDIR)
            perm |= 0700;
        else if (type == AE_IFREG)
            perm |= 0600;
        archive_entry_set_perm(entry, perm);

        const QByteArray target = (staging + QLatin1Char('/') + name).toUtf8();
        archive_entry_set_pathname(entry, target.constData());
        const int headerStatus = archive_write_header(writer.handle, entry);
        if (headerStatus != ARCHIVE_OK && headerStatus != ARCHIVE_WARN)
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
        const int finishStatus = archive_write_finish_entry(writer.handle);
        if (finishStatus != ARCHIVE_OK && finishStatus != ARCHIVE_WARN)
            return QStringLiteral("corrupt");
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
    QDir dir(path);
#ifdef Q_OS_WIN
    // Windows refuses to delete a read-only file, and an add-on installed by
    // another tool can easily carry one. The attribute is cleared first, so
    // the removal does not silently leave half the folder behind.
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &entry : entries) {
        if (entry.isDir()) {
            removeTree(entry.absoluteFilePath());
        } else {
            QFile file(entry.absoluteFilePath());
            if (file.exists())
                file.setPermissions(file.permissions() | QFileDevice::WriteOwner);
        }
    }
#endif
    dir.removeRecursively();
}

QString depKey(const QVariantMap &dep) {
    return dep.value(QStringLiteral("name")).toString().trimmed().toCaseFolded();
}

} // namespace

Installer::Installer(AddonIndex *index, const QString &cacheDir, QObject *parent)
    : QObject(parent),
      m_index(index),
      m_resolver(index, this),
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
    cleanupStaging();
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

void Installer::setWarning(const QString &message) {
    if (m_warning != message) {
        m_warning = message;
        emit warningChanged();
    }
}

void Installer::setConfirmationPending(bool pending) {
    if (m_confirmationPending == pending)
        return;
    m_confirmationPending = pending;
    emit confirmationPendingChanged();
}

void Installer::setPendingDependencies(const QVariantList &dependencies) {
    if (m_pendingDependencies == dependencies)
        return;
    m_pendingDependencies = dependencies;
    emit pendingDependenciesChanged();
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
                           : state == QStringLiteral("staged") ? 0.9
                           : state == QStringLiteral("extracting") ? 0.8
                           : state == QStringLiteral("verifying") ? 0.5
                           : state == QStringLiteral("downloading") ? 0.2 : 0);
    m_items[index] = item;
    updateItems();
}

void Installer::begin(const QVariantList &uids, bool updateMode) {
    if (m_running || m_confirmationPending) {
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
    setWarning(QString());
    setPendingDependencies({});
    cleanupStaging();
    m_toAdd.clear();
    m_unresolved.clear();
    m_dependencyRounds = 0;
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
        item.insert("dependency", false);
        item.insert("update", updateMode);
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

bool Installer::isInstalledUid(const QString &uid) const {
    if (!m_index || m_addonDir.isEmpty())
        return false;
    const QVariantMap addon = m_index->addonFor(uid);
    for (const QVariant &entry : addon.value(QStringLiteral("dirs")).toList()) {
        const QString folder = entry.toString();
        if (!folder.isEmpty() && QFileInfo(m_addonDir + QLatin1Char('/') + folder).isDir())
            return true;
    }
    return false;
}

void Installer::install(const QVariantList &uids) {
    // An already-installed UID is never downloaded again. Filtering here
    // protects the backend even if a stale UI somehow offers the row.
    QVariantList allowed;
    QStringList refused;
    for (const QVariant &value : uids) {
        const QString uid = value.toString();
        if (isInstalledUid(uid))
            refused << (m_index ? m_index->addonFor(uid).value(QStringLiteral("name")).toString() : uid);
        else
            allowed << value;
    }
    if (!refused.isEmpty()) {
        const QString warning = tr("Already installed, so nothing was downloaded: %1.").arg(refused.join(QStringLiteral(", ")));
        if (allowed.isEmpty()) {
            setError(tr("These add-ons are already installed: %1.").arg(refused.join(QStringLiteral(", "))));
            setWarning(warning);
            return;
        }
        begin(allowed, false);
        setWarning(warning); // begin() clears warnings; restore the refusal note.
        return;
    }
    begin(uids, false);
}

void Installer::update(const QVariantList &uids) {
    begin(uids, true);
}

void Installer::next() {
    if (!m_running || m_confirmationPending)
        return;
    int index = -1;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items.at(i).toMap().value("state").toString() == QStringLiteral("queued")) {
            index = i;
            break;
        }
    if (index < 0) {
        collectDependencies();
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
    // filesystem and never leaves a half-extracted addon behind. It is kept
    // until the dependency check and the user's answer are done.
    // libarchive's SECURE_SYMLINKS refuses to extract through a symlinked
    // path component (e.g. Steam's ~/.steam/steam -> ~/.local/share/Steam),
    // so create staging under the canonical directory while still renaming
    // to the configured path below.
    const QString canonicalAddonDir = QFileInfo(m_addonDir).canonicalFilePath();
    const QString stagingBase = canonicalAddonDir.isEmpty() ? m_addonDir : canonicalAddonDir;
    auto staging = std::make_shared<QTemporaryDir>(stagingBase + "/.mmoam-stage-XXXXXX");
    if (!staging->isValid()) {
        staging.reset();
        failItem(index, tr("Could not create a staging folder in the add-on folder."));
        return;
    }

    setItemState(index, QStringLiteral("extracting"));
    m_activeIndex = index;
    m_activeUid = uid;
    m_activeDirs = details.value("dirs").toStringList();
    m_activeName = m_items.at(index).toMap().value("name").toString();
    m_activeUpdate = m_items.at(index).toMap().value("update").toBool();
    m_activeStage = staging;
    m_activeJob = std::make_shared<Job>();
    const QString stage = staging->path();
    auto job = m_activeJob;
    m_watcher->setFuture(QtConcurrent::run([zipPath, stage, job] { job->error = unpackZip(zipPath, stage); }));
}

void Installer::extractionFinished() {
    if (!m_running || m_activeIndex < 0 || !m_activeJob)
        return;
    const int index = m_activeIndex;
    const QString uid = m_activeUid;
    const QString name = m_activeName;
    const QStringList dirs = m_activeDirs;
    const bool update = m_activeUpdate;
    auto staging = m_activeStage;
    const QString reason = m_activeJob->error;
    m_activeIndex = -1;
    m_activeJob.reset();
    m_activeStage.reset();

    if (!reason.isEmpty()) {
        staging.reset();
        if (reason == QStringLiteral("unsafe"))
            failItem(index, tr("The archive contains unsafe paths and was rejected."));
        else if (reason == QStringLiteral("unsupported"))
            failItem(index, tr("The archive contains links or special files and was rejected."));
        else
            failItem(index, tr("The downloaded archive is corrupt."));
        return;
    }

    Staged staged;
    staged.uid = uid;
    staged.name = name;
    staged.dirs = dirs;
    staged.update = update;
    staged.dir = staging;
    m_staged.insert(uid, staged);
    setItemState(index, QStringLiteral("staged"));
    next();
}

void Installer::collectDependencies() {
    QList<dependencies::AddonInfo> stagedInfos, availableInfos;
    QList<dependencies::AddonInfo> bundledInfos;
    for (const Staged &staged : m_staged) {
        const QList<Manifest> manifests = manifest::scan(staged.dir->path());
        for (const Manifest &entry : manifests)
            stagedInfos << dependencies::fromManifest(entry, staged.uid);
        for (const Manifest &entry : manifest::scanBundledLibraries(staged.dir->path()))
            bundledInfos << dependencies::fromManifest(entry);
    }
    for (const Manifest &entry : manifest::scan(m_addonDir))
        availableInfos << dependencies::fromManifest(entry);
    for (const Manifest &entry : manifest::scanBundledLibraries(m_addonDir))
        bundledInfos << dependencies::fromManifest(entry);
    availableInfos << stagedInfos;
    availableInfos << bundledInfos;

    const QList<dependencies::Dependency> found = m_resolver.resolveTyped(stagedInfos, availableInfos);
    bool queuedMore = false;
    for (const dependencies::Dependency &dep : found) {
        const QVariantMap map = dep.toMap();
        const QString nameKey = depKey(map);
        if (nameKey.isEmpty())
            continue;
        // An installed dependency is resolved regardless of version scheme:
        // cross-scheme constraints (e.g. "2.0 r43" vs ">=41") can read as
        // "outdated", but the library is present and must not be re-queued.
        if (dep.state == QStringLiteral("missing")) {
            m_toAdd.insert(nameKey, map);
            const QString uid = dep.uid;
            if (uid.isEmpty() || m_staged.contains(uid))
                continue;
            bool alreadyQueued = false;
            for (const QVariant &entry : m_items)
                if (entry.toMap().value("uid").toString() == uid) {
                    alreadyQueued = true;
                    break;
                }
            if (alreadyQueued)
                continue;
            // A bounded number of rounds keeps a bad catalog from staging
            // dependencies forever; the resolver's visited set breaks cycles.
            if (m_dependencyRounds >= 24)
                continue;
            ++m_dependencyRounds;
            QVariantMap item;
            item.insert("uid", uid);
            item.insert("name", dep.name);
            item.insert("state", QStringLiteral("queued"));
            item.insert("error", QString());
            item.insert("progress", 0);
            item.insert("dependency", true);
            item.insert("update", false);
            m_items << item;
            queuedMore = true;
        } else if (dep.state == QStringLiteral("unresolved")) {
            m_unresolved.insert(nameKey, map);
        }

        // A dependency discovered earlier may now be staged and therefore
        // satisfied. Keep it in "will be added", but add every add-on that
        // needs it — including dependencies of dependencies — to the label.
        if (m_toAdd.contains(nameKey)) {
            QVariantMap stored = m_toAdd.value(nameKey);
            QStringList required = stored.value(QStringLiteral("requiredByList")).toStringList();
            for (const QString &by : dep.requiredBy)
                if (!required.contains(by))
                    required << by;
            stored.insert(QStringLiteral("requiredByList"), required);
            stored.insert(QStringLiteral("requiredBy"), required.join(QStringLiteral(", ")));
            m_toAdd.insert(nameKey, stored);
        }
    }
    if (queuedMore) {
        m_total = m_items.size();
        m_currentName = QString();
        emit progressChanged();
        updateItems();
        next();
        return;
    }
    finishStaging();
}

void Installer::finishStaging() {
    QVariantList all;
    for (auto it = m_toAdd.cbegin(); it != m_toAdd.cend(); ++it)
        all << it.value();
    // Installed dependencies are only worth showing when there is something
    // to decide; satisfied and installed-but-older ("outdated") rows are the
    // "already installed" rows in the dialog.
    for (const QVariant &entry : m_resolver.dependencies()) {
        const QVariantMap map = entry.toMap();
        const QString state = map.value("state").toString();
        if ((state == QStringLiteral("satisfied") || state == QStringLiteral("outdated"))
            && !m_toAdd.contains(depKey(map)))
            all << map;
    }
    for (auto it = m_unresolved.cbegin(); it != m_unresolved.cend(); ++it)
        all << it.value();
    std::stable_sort(all.begin(), all.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap left = a.toMap(), right = b.toMap();
        return left.value("name").toString().compare(right.value("name").toString(), Qt::CaseInsensitive) < 0;
    });
    setPendingDependencies(all);

    if (!m_toAdd.isEmpty()) {
        setConfirmationPending(true);
        return; // Wait for one of the three explicit answers.
    }
    if (!m_unresolved.isEmpty() && m_warning.isEmpty()) {
        QStringList names;
        for (auto it = m_unresolved.cbegin(); it != m_unresolved.cend(); ++it)
            names << it.value().value(QStringLiteral("name")).toString();
        setWarning(tr("No catalog entry is available for: %1.").arg(names.join(QStringLiteral(", "))));
    }
    applyStaged(true);
}

bool Installer::moveIntoPlace(const Staged &staged, QString *error) {
    const QDir staging(staged.dir->path());
    const QStringList &dirs = staged.dirs;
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
    const bool update = staged.update;
    const QString stamp = update ? backup::stampDir(m_backupDir) : QString();
    if (update && !QDir().mkpath(stamp)) {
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
            QString old = update
                              ? stamp + QLatin1Char('/') + name
                              : m_addonDir + QStringLiteral("/.mmoam-old-") + staged.uid + QLatin1Char('-') + name
                                    + QLatin1Char('-') + QString::number(QDateTime::currentMSecsSinceEpoch());
            // The temporary name carries the catalog's UID, which nothing
            // has checked. On Windows a name with a forbidden character or a
            // reserved device name cannot be created, so it is replaced by a
            // plain timestamp there.
            if (installpaths::isWindows() && !installpaths::isSafeWindowsName(QFileInfo(old).fileName())) {
                old = m_addonDir + QStringLiteral("/.mmoam-old-")
                      + QString::number(QDateTime::currentMSecsSinceEpoch());
            }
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
    if (update) {
        QStringList backed;
        for (const auto &entry : backups)
            backed << QFileInfo(entry.second).fileName();
        QString manifestError;
        if (!backed.isEmpty() && !backup::writeManifest(stamp, staged.uid, backed, QStringLiteral("update"), &manifestError)) {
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

void Installer::applyStaged(bool withDependencies) {
    setConfirmationPending(false);
    QStringList leftOut;
    bool success = true;

    // Dependencies go in first, so a requested add-on never briefly sits in
    // AddOns without the libraries it needs.
    QList<int> order;
    for (int i = 0; i < m_items.size(); ++i)
        if (m_items.at(i).toMap().value("dependency").toBool())
            order << i;
    for (int i = 0; i < m_items.size(); ++i)
        if (!m_items.at(i).toMap().value("dependency").toBool())
            order << i;

    for (int index : order) {
        const QVariantMap item = m_items.at(index).toMap();
        if (item.value("state").toString() == QStringLiteral("failed"))
            continue; // Keep the reason the download or extraction failed.
        const QString uid = item.value("uid").toString();
        if (!withDependencies && item.value("dependency").toBool()) {
            leftOut << item.value("name").toString();
            setItemState(index, QStringLiteral("skipped"));
            continue;
        }
        const Staged staged = m_staged.value(uid);
        if (!staged.dir) {
            setItemState(index, QStringLiteral("failed"), tr("The staged add-on was lost."));
            success = false;
            continue;
        }
        QString error;
        if (!moveIntoPlace(staged, &error)) {
            setItemState(index, QStringLiteral("failed"), error);
            success = false;
        } else {
            setItemState(index, QStringLiteral("done"));
        }
    }
    for (const QVariant &entry : m_items)
        if (entry.toMap().value("state").toString() == QStringLiteral("failed"))
            success = false;
    cleanupStaging();
    rescan();
    m_completed = m_items.size();
    updateItems();
    if (!withDependencies && !leftOut.isEmpty())
        setWarning(tr("Installed without dependencies: %1. The add-on may not work without them.")
                       .arg(leftOut.join(QStringLiteral(", "))));
    complete(success);
}

void Installer::cleanupStaging() {
    m_staged.clear();
    m_activeStage.reset();
}

void Installer::failItem(int index, const QString &message) {
    setItemState(index, QStringLiteral("failed"), message);
    ++m_completed;
    updateItems();
    next();
}

void Installer::confirmWithDependencies() {
    if (!m_confirmationPending || !m_running)
        return;
    applyStaged(true);
}

void Installer::confirmWithoutDependencies() {
    if (!m_confirmationPending || !m_running)
        return;
    applyStaged(false);
}

void Installer::cancelConfirmation() {
    if (!m_confirmationPending)
        return;
    setConfirmationPending(false);
    setPendingDependencies({});
    setWarning(tr("Install cancelled. No add-ons were changed."));
    for (int i = 0; i < m_items.size(); ++i)
        setItemState(i, QStringLiteral("cancelled"));
    cleanupStaging();
    m_toAdd.clear();
    m_unresolved.clear();
    m_completed = m_items.size();
    updateItems();
    complete(false);
}

void Installer::showDependencyPreview() {
    // Look-harness only: real rows come from staged manifests.
    QVariantList rows;
    auto row = [&](const QString &name, const QString &state, const QString &by, const QString &author) {
        QVariantMap map;
        map.insert("name", name);
        map.insert("state", state);
        map.insert("requiredBy", by);
        map.insert("author", author);
        map.insert("version", QStringLiteral("2.0"));
        rows << map;
    };
    row(QStringLiteral("LibStub"), QStringLiteral("satisfied"), QStringLiteral("LibAddonMenu"), QStringLiteral("shamgar"));
    row(QStringLiteral("LibAddonMenu-2.0"), QStringLiteral("missing"), QStringLiteral("Dressing Room"),
        QStringLiteral("sirinsidiator"));
    row(QStringLiteral("Lib Utilities"), QStringLiteral("missing"), QStringLiteral("LibAddonMenu-2.0"),
        QStringLiteral("dolby"));
    row(QStringLiteral("UnknownLibrary"), QStringLiteral("unresolved"), QStringLiteral("SkyUI"), QString());
    setPendingDependencies(rows);
    setConfirmationPending(true);
}

void Installer::complete(bool success) {
    QVariantList results;
    for (const QVariant &entry : m_items) {
        const QVariantMap item = entry.toMap();
        QVariantMap result;
        result.insert("name", item.value("name").toString());
        result.insert("state", item.value("state").toString());
        result.insert("error", item.value("error").toString());
        result.insert("update", item.value("update").toBool());
        results << result;
    }
    m_lastRunResults = results;
    emit lastRunResultsChanged();

    // Diagnostics live beside the TTC log. A log failure must never fail the
    // run itself, so every step ignores errors.
    const QString stateDir = logging::stateDir();
    if (QDir().mkpath(stateDir)) {
        QFile log(stateDir + QStringLiteral("/installer.log"));
        if (log.open(QIODevice::WriteOnly | QIODevice::Append)) {
            QStringList lines;
            lines << QStringLiteral("[%1] [RESULT] %2")
                         .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                              success ? QStringLiteral("success") : QStringLiteral("failure"));
            for (const QVariant &entry : m_items) {
                const QVariantMap item = entry.toMap();
                QString error = item.value("error").toString();
                error.replace(QLatin1Char('\n'), QLatin1Char(' '));
                if (error.isEmpty())
                    error = QStringLiteral("-");
                lines << QStringLiteral("[ITEM] %1 %2 state=%3 update=%4 error=%5")
                             .arg(item.value("uid").toString())
                             .arg(item.value("name").toString())
                             .arg(item.value("state").toString())
                             .arg(item.value("update").toBool() ? QStringLiteral("1") : QStringLiteral("0"))
                             .arg(error);
            }
            log.write((lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
            log.close();
        }
    }

    // The same run in the main log, so one pasted file shows what happened.
    if (success)
        qCInfo(logging::installer) << "run finished: success," << m_items.size() << "item(s)";
    else
        qCWarning(logging::installer) << "run finished: failure," << m_items.size() << "item(s)";
    for (const QVariant &entry : m_items) {
        const QVariantMap item = entry.toMap();
        QString error = item.value("error").toString();
        error.replace(QLatin1Char('\n'), QLatin1Char(' '));
        const QString uid = item.value("uid").toString();
        const QString name = item.value("name").toString();
        const QString state = item.value("state").toString();
        if (error.isEmpty())
            qCInfo(logging::installer) << uid << name << "state=" << state;
        else
            qCWarning(logging::installer) << uid << name << "state=" << state << "error=" << error;
    }

    m_running = false;
    m_jobLock.reset();
    emit runningChanged();
    emit finished(success);
}

void Installer::clear() {
    if (m_running)
        return;
    m_items.clear();
    m_completed = 0;
    m_total = 0;
    m_currentName.clear();
    setError(QString());
    setWarning(QString());
    setPendingDependencies({});
    setConfirmationPending(false);
    updateItems();
}
