#include "installedmodel.h"

#include "addonindex.h"
#include "backup.h"
#include "dependencyresolver.h"
#include "installer.h"
#include "manifest.h"

#include <QDir>

#include <algorithm>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>

namespace {

void mergeList(QStringList &into, const QStringList &values) {
    for (const QString &value : values)
        if (!into.contains(value, Qt::CaseInsensitive))
            into << value;
}

int dirCount(const QVariantMap &addon) {
    return addon.value("dirs").toList().size();
}

// Several catalog entries can share a UIDir (for example bundled libraries).
// Pick the owner deterministically: the manifest title, then the folder name,
// then the fewest directories, then the first entry.
QVariantMap chooseForFolder(const QList<QVariantMap> &candidates, const QString &folder, const QString &title) {
    if (candidates.isEmpty())
        return QVariantMap();
    if (!title.isEmpty()) {
        for (const QVariantMap &addon : candidates)
            if (addon.value("name").toString().compare(title, Qt::CaseInsensitive) == 0)
                return addon;
    }
    for (const QVariantMap &addon : candidates)
        if (addon.value("name").toString().compare(folder, Qt::CaseInsensitive) == 0)
            return addon;
    QVariantMap best = candidates.first();
    for (const QVariantMap &addon : candidates)
        if (dirCount(addon) < dirCount(best))
            best = addon;
    return best;
}

QVariantMap chooseForTitle(const QList<QVariantMap> &candidates, const QSet<QString> &installedLower) {
    if (candidates.isEmpty())
        return QVariantMap();
    QVariantMap best;
    bool bestHasInstalled = false;
    int bestDirs = 0;
    for (const QVariantMap &addon : candidates) {
        bool hasInstalled = false;
        for (const QVariant &dir : addon.value("dirs").toList())
            if (installedLower.contains(dir.toString().toLower())) {
                hasInstalled = true;
                break;
            }
        const int dirs = dirCount(addon);
        if (best.isEmpty() || (hasInstalled && !bestHasInstalled)
            || (hasInstalled == bestHasInstalled && dirs < bestDirs)) {
            best = addon;
            bestHasInstalled = hasInstalled;
            bestDirs = dirs;
        }
    }
    return best;
}

struct Group {
    QString uid;
    QStringList folders;
    QString title;
    QString author;
    QString version;
    QString description;
    QStringList dependsOn;
    QStringList savedVariables;
    QStringList savedVariablesPerCharacter;
    bool anyValid = false;
    bool hasManifest = false;
    bool isLibrary = false;
};

// A DependsOn entry names either a folder or a manifest Title; both are
// compared case-insensitively, with ESO's ">=1.0" constraints stripped.
bool dependsOn(const QVariantMap &dependent, const QVariantMap &target) {
    QStringList names;
    for (const QVariant &folder : target.value(QStringLiteral("folders")).toList())
        names << folder.toString().toCaseFolded();
    const QString title = target.value(QStringLiteral("title")).toString().toCaseFolded();
    if (!title.isEmpty())
        names << title;
    for (const QVariant &entry : dependent.value(QStringLiteral("dependencies")).toList()) {
        const QString name = manifest::dependencyName(entry.toString()).toCaseFolded();
        if (name.isEmpty())
            continue;
        if (names.contains(name))
            return true;
    }
    return false;
}

struct DataScriptInfo {
    QString path;
    bool runnable = false;
};

// Some add-ons (HarvestMapData and friends) ship DownloadNewData scripts in
// their root. Prefer .sh on Linux, otherwise .ps1 then .bat; only a Linux .sh
// can be run by this app.
DataScriptInfo findDataScript(const QString &addonDir, const QStringList &folders) {
    DataScriptInfo result;
    if (addonDir.isEmpty())
        return result;
#ifdef Q_OS_LINUX
    const QStringList names{QStringLiteral("DownloadNewData.sh"), QStringLiteral("DownloadNewData.ps1"),
                            QStringLiteral("DownloadNewData.bat")};
#else
    const QStringList names{QStringLiteral("DownloadNewData.ps1"), QStringLiteral("DownloadNewData.bat"),
                            QStringLiteral("DownloadNewData.sh")};
#endif
    for (const QString &wanted : names) {
        for (const QString &folder : folders) {
            const QString dirPath = addonDir + QLatin1Char('/') + folder;
            const QStringList entries = QDir(dirPath).entryList(QDir::Files);
            for (const QString &entry : entries) {
                if (entry.compare(wanted, Qt::CaseInsensitive) != 0)
                    continue;
                result.path = QFileInfo(dirPath + QLatin1Char('/') + entry).absoluteFilePath();
#ifdef Q_OS_LINUX
                result.runnable = wanted.endsWith(QStringLiteral(".sh"), Qt::CaseInsensitive);
#else
                result.runnable = false;
#endif
                return result;
            }
        }
    }
    return result;
}

QVariantMap rowForIdentity(const QVariantList &rows, const QString &name, const QString &exceptKey) {
    const QString wanted = manifest::dependencyName(name).toCaseFolded();
    for (const QVariant &entry : rows) {
        const QVariantMap row = entry.toMap();
        if (row.value(QStringLiteral("key")).toString() == exceptKey)
            continue;
        if (row.value(QStringLiteral("title")).toString().toCaseFolded() == wanted)
            return row;
        for (const QVariant &folder : row.value(QStringLiteral("folders")).toList())
            if (folder.toString().toCaseFolded() == wanted)
                return row;
    }
    return QVariantMap();
}

} // namespace

InstalledModel::InstalledModel(AddonIndex *index, Installer *installer, QObject *parent)
    : QObject(parent), m_index(index), m_installer(installer) {
    // An install or update changes what is on disk, so rescan when it ends.
    if (m_installer)
        connect(m_installer, &Installer::finished, this, [this](bool success) {
            if (success) {
                if (m_index)
                    loadAppliedUpdates();
                if (!m_pendingUpdates.isEmpty()) {
                    for (auto it = m_pendingUpdates.cbegin(); it != m_pendingUpdates.cend(); ++it)
                        m_appliedUpdates.insert(it.key(), it.value());
                    persistAppliedUpdates();
                }
            }
            m_pendingUpdates.clear();
            refresh();
        });
}

void InstalledModel::loadAppliedUpdates() {
    if (m_appliedLoaded)
        return;
    m_appliedLoaded = true;
    if (!m_index)
        return;
    const QString cacheDir = m_index->cacheDir();
    if (cacheDir.isEmpty())
        return;
    QFile file(cacheDir + QStringLiteral("/applied-updates.json"));
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return;
    const QJsonObject object = doc.object();
    for (auto it = object.begin(); it != object.end(); ++it)
        if (it.value().isString())
            m_appliedUpdates.insert(it.key(), it.value().toString());
}

void InstalledModel::persistAppliedUpdates() {
    if (m_index) {
        // Drop entries for catalog versions that are no longer current.
        for (auto it = m_appliedUpdates.begin(); it != m_appliedUpdates.end();) {
            const QString current = m_index->addonFor(it.key()).value("version").toString();
            if (current != it.value())
                it = m_appliedUpdates.erase(it);
            else
                ++it;
        }
    }
    if (!m_index || m_index->cacheDir().isEmpty())
        return;
    const QString cacheDir = m_index->cacheDir();
    QDir().mkpath(cacheDir);
    QJsonObject object;
    for (auto it = m_appliedUpdates.cbegin(); it != m_appliedUpdates.cend(); ++it)
        object.insert(it.key(), it.value());
    QSaveFile file(cacheDir + QStringLiteral("/applied-updates.json"));
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    file.commit();
}

void InstalledModel::setAddonDir(const QString &dir) {
    const QString clean = QDir::cleanPath(dir);
    if (m_addonDir == clean)
        return;
    m_addonDir = clean;
    refresh();
}

void InstalledModel::setBackupDir(const QString &dir) {
    const QString clean = QDir::cleanPath(dir);
    if (m_backupDir == clean)
        return;
    m_backupDir = clean;
}

void InstalledModel::setStatusMessage(const QString &message) {
    if (m_statusMessage != message) {
        m_statusMessage = message;
        emit statusMessageChanged();
    }
}

void InstalledModel::setDependencyNotice(const QString &notice) {
    if (m_dependencyNotice != notice) {
        m_dependencyNotice = notice;
        emit dependencyNoticeChanged();
    }
}

void InstalledModel::clearDependencyNotice() {
    setDependencyNotice(QString());
}

void InstalledModel::refresh() {
    // QDir("") is the working directory; an unset folder must show nothing.
    if (m_addonDir.isEmpty()) {
        m_rows.clear();
        m_updates = 0;
        m_missingDependencies = 0;
        emit addonsChanged();
        return;
    }
    const QList<Manifest> manifests = manifest::scan(m_addonDir);
    QList<dependencies::AddonInfo> installedInfos;
    QSet<QString> installedNames;
    QSet<QString> installedFoldersLower;
    for (const Manifest &entry : manifests) {
        const dependencies::AddonInfo info = dependencies::fromManifest(entry);
        installedInfos << info;
        const QString folderKey = entry.folder.trimmed().toCaseFolded();
        if (!folderKey.isEmpty()) {
            installedNames.insert(folderKey);
            installedFoldersLower.insert(entry.folder.toLower());
        }
        const QString titleKey = info.name.trimmed().toCaseFolded();
        if (!titleKey.isEmpty())
            installedNames.insert(titleKey);
    }
    // Bundled libraries satisfy dependencies but never become rows of their
    // own; their folder and title names still suppress the missing badge.
    for (const Manifest &entry : manifest::scanBundledLibraries(m_addonDir)) {
        const dependencies::AddonInfo info = dependencies::fromManifest(entry);
        installedInfos << info;
        const QString folderKey = entry.folder.trimmed().toCaseFolded();
        if (!folderKey.isEmpty())
            installedNames.insert(folderKey);
        const QString titleKey = info.name.trimmed().toCaseFolded();
        if (!titleKey.isEmpty())
            installedNames.insert(titleKey);
    }

    if (m_index)
        loadAppliedUpdates();

    QHash<QString, QList<QVariantMap>> byFolder;
    QHash<QString, QList<QVariantMap>> byName;
    if (m_index) {
        for (const QVariant &entry : m_index->addons()) {
            const QVariantMap addon = entry.toMap();
            const QString uid = addon.value("uid").toString();
            if (uid.isEmpty())
                continue;
            for (const QVariant &folder : addon.value("dirs").toList())
                byFolder[folder.toString().toLower()] << addon;
            const QString name = addon.value("name").toString();
            if (!name.isEmpty())
                byName[name.toLower()] << addon;
        }
    }

    QList<Group> groups;
    QHash<QString, int> groupFor;
    QStringList allFolders;
    for (const Manifest &item : manifests) {
        allFolders << item.folder;
        const QString folderKey = item.folder.toLower();
        QVariantMap catalog = chooseForFolder(byFolder.value(folderKey), item.folder,
                                              item.valid ? item.title : QString());
        if (catalog.isEmpty() && item.valid && !item.title.isEmpty())
            catalog = chooseForTitle(byName.value(item.title.toLower()), installedFoldersLower);
        const QString uid = catalog.value("uid").toString();
        const QString key = uid.isEmpty() ? QStringLiteral("folder:") + folderKey : QStringLiteral("uid:") + uid;

        int at = groupFor.value(key, -1);
        if (at < 0) {
            at = groups.size();
            groupFor.insert(key, at);
            Group group;
            group.uid = uid;
            group.title = catalog.value("name").toString();
            group.author = catalog.value("author").toString();
            groups << group;
        }
        Group &group = groups[at];
        if (!group.folders.contains(item.folder, Qt::CaseInsensitive))
            group.folders << item.folder;
        if (!item.manifestPath.isEmpty())
            group.hasManifest = true;
        if (item.valid) {
            group.anyValid = true;
            group.isLibrary = group.isLibrary || item.isLibrary;
            mergeList(group.dependsOn, item.dependsOn);
            mergeList(group.savedVariables, item.savedVariables);
            mergeList(group.savedVariablesPerCharacter, item.savedVariablesPerCharacter);
            if (group.version.isEmpty())
                group.version = item.version;
            if (!item.title.isEmpty() && (group.title.isEmpty() || !byFolder.contains(folderKey)))
                group.title = item.title;
            if (!item.author.isEmpty() && group.author.isEmpty())
                group.author = item.author;
            if (group.description.isEmpty() && !item.description.isEmpty())
                group.description = item.description;
        }
    }

    QVariantList rows;
    int updates = 0;
    int missing = 0;
    for (const Group &group : groups) {
        // A badge survives a restart because it is derived from the manifest
        // on disk, not from a transient note about a declined install.
        dependencies::AddonInfo self;
        self.folder = group.folders.isEmpty() ? QString() : group.folders.first();
        self.name = group.title.isEmpty() ? self.folder : group.title;
        self.author = group.author;
        self.version = group.version;
        self.uid = group.uid;
        self.dependsOn = group.dependsOn;
        const QList<dependencies::Dependency> missingDeps = dependencies::missingFor(self, installedInfos, m_index);
        QStringList missingNames, missingUids;
        QVariantList missingDetails;
        for (const dependencies::Dependency &dep : missingDeps) {
            // Installed-but-older still counts as installed for the badge.
            if (installedNames.contains(dep.name.trimmed().toCaseFolded()))
                continue;
            missingNames << dep.name;
            if (!dep.uid.isEmpty())
                missingUids << dep.uid;
            missingDetails << dep.toMap();
        }
        missing += missingNames.size();

        QVariantMap row;
        row.insert(QStringLiteral("key"), group.uid.isEmpty() ? group.folders.first() : group.uid);
        row.insert(QStringLiteral("uid"), group.uid);
        row.insert(QStringLiteral("folder"), group.folders.first());
        row.insert(QStringLiteral("folders"), group.folders);
        row.insert(QStringLiteral("title"), group.title.isEmpty() ? group.folders.first() : group.title);
        row.insert(QStringLiteral("author"), group.author);
        row.insert(QStringLiteral("installedVersion"), group.version);
        row.insert(QStringLiteral("description"), group.description);
        row.insert(QStringLiteral("isLibrary"), group.isLibrary);
        row.insert(QStringLiteral("dependencies"), group.dependsOn);
        row.insert(QStringLiteral("savedVariables"), group.savedVariables);
        row.insert(QStringLiteral("savedVariablesPerCharacter"), group.savedVariablesPerCharacter);
        row.insert(QStringLiteral("missingDependencies"), missingNames);
        row.insert(QStringLiteral("missingDependencyUids"), missingUids);
        row.insert(QStringLiteral("missingDependencyDetails"), missingDetails);
        row.insert(QStringLiteral("unknown"), group.uid.isEmpty());
        row.insert(QStringLiteral("invalid"), !group.anyValid);
        row.insert(QStringLiteral("hasManifest"), group.hasManifest);
        const DataScriptInfo dataScript = findDataScript(m_addonDir, group.folders);
        row.insert(QStringLiteral("dataScript"), dataScript.path);
        row.insert(QStringLiteral("dataScriptRunnable"), dataScript.runnable);

        const QVariantMap catalog = m_index ? m_index->addonFor(group.uid) : QVariantMap();
        const QString available = group.uid.isEmpty() ? QString() : catalog.value("version").toString();
        const bool update = !group.uid.isEmpty() && !group.version.isEmpty()
                            && !manifest::sameVersion(group.version, available)
                            && m_appliedUpdates.value(group.uid) != available;
        row.insert(QStringLiteral("availableVersion"), available);
        row.insert(QStringLiteral("updateAvailable"), update);
        if (update)
            ++updates;
        rows << row;
    }

    // A stable order keeps keyboard navigation and screenshots repeatable.
    std::stable_sort(rows.begin(), rows.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("title").toString().compare(b.toMap().value("title").toString(), Qt::CaseInsensitive) < 0;
    });

    m_rows = rows;
    m_updates = updates;
    m_missingDependencies = missing;
    emit addonsChanged();

    // Keep the catalog's Installed filter honest after a remove as well.
    if (m_index)
        m_index->setInstalledFolders(allFolders);
}

int InstalledModel::rowFor(const QString &key) const {
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).toMap().value("key").toString() == key)
            return i;
    return -1;
}

QVariantList InstalledModel::search(const QString &query, bool updatesOnly) const {
    const QString needle = query.trimmed().toCaseFolded();
    QVariantList out;
    for (const QVariant &entry : m_rows) {
        const QVariantMap row = entry.toMap();
        if (updatesOnly && !row.value("updateAvailable").toBool())
            continue;
        if (!needle.isEmpty()) {
            bool hit = false;
            for (const QString &field : {QStringLiteral("title"), QStringLiteral("author"), QStringLiteral("folder")})
                if (row.value(field).toString().toCaseFolded().contains(needle))
                    hit = true;
            for (const QVariant &folder : row.value("folders").toList())
                if (folder.toString().toCaseFolded().contains(needle))
                    hit = true;
            if (!hit)
                continue;
        }
        out << row;
    }
    return out;
}

QVariantMap InstalledModel::removalCheck(const QString &key) const {
    QVariantMap result;
    result.insert(QStringLiteral("blocked"), false);
    result.insert(QStringLiteral("dependents"), QStringList());
    result.insert(QStringLiteral("orphans"), QVariantList());
    const int at = rowFor(key);
    if (at < 0)
        return result;
    const QVariantMap target = m_rows.at(at).toMap();
    result.insert(QStringLiteral("title"), target.value(QStringLiteral("title")));

    // Any other installed add-on that needs this one blocks removal outright.
    QStringList dependents;
    for (const QVariant &entry : m_rows) {
        const QVariantMap row = entry.toMap();
        if (row.value(QStringLiteral("key")).toString() == key)
            continue;
        if (dependsOn(row, target)) {
            const QString name = row.value(QStringLiteral("title")).toString().isEmpty()
                                 ? row.value(QStringLiteral("folder")).toString()
                                 : row.value(QStringLiteral("title")).toString();
            if (!dependents.contains(name))
                dependents << name;
        }
    }
    dependents.sort(Qt::CaseInsensitive);
    result.insert(QStringLiteral("dependents"), dependents);
    result.insert(QStringLiteral("blocked"), !dependents.isEmpty());

    // Walk the target's installed dependency closure, keeping only libraries.
    QStringList queue = target.value(QStringLiteral("dependencies")).toStringList();
    QSet<QString> candidateKeys;
    QList<QVariantMap> candidates;
    while (!queue.isEmpty()) {
        const QString name = queue.takeFirst();
        const QVariantMap row = rowForIdentity(m_rows, name, key);
        if (row.isEmpty())
            continue;
        const QString rowKey = row.value(QStringLiteral("key")).toString();
        if (row.value(QStringLiteral("isLibrary")).toBool() && !candidateKeys.contains(rowKey)) {
            candidateKeys.insert(rowKey);
            candidates << row;
            queue << row.value(QStringLiteral("dependencies")).toStringList();
        }
    }

    // Iterating to a closure: once a library is orphaned, its own library
    // dependencies may become orphans too. A library stays when any add-on
    // outside the removal set still needs it.
    QSet<QString> removing;
    removing.insert(key);
    QVariantList orphans;
    bool changed = true;
    while (changed) {
        changed = false;
        for (const QVariantMap &candidate : candidates) {
            const QString candidateKey = candidate.value(QStringLiteral("key")).toString();
            if (removing.contains(candidateKey))
                continue;
            bool needed = false;
            for (const QVariant &entry : m_rows) {
                const QVariantMap row = entry.toMap();
                if (removing.contains(row.value(QStringLiteral("key")).toString()))
                    continue;
                if (dependsOn(row, candidate)) {
                    needed = true;
                    break;
                }
            }
            if (!needed) {
                removing.insert(candidateKey);
                QVariantMap orphan;
                orphan.insert(QStringLiteral("key"), candidateKey);
                orphan.insert(QStringLiteral("title"), candidate.value(QStringLiteral("title")));
                orphan.insert(QStringLiteral("folders"), candidate.value(QStringLiteral("folders")));
                orphans << orphan;
                changed = true;
            }
        }
    }
    result.insert(QStringLiteral("orphans"), orphans);
    return result;
}

bool InstalledModel::remove(const QString &key) {
    const int at = rowFor(key);
    if (at < 0) {
        setStatusMessage(tr("That add-on is no longer installed."));
        return false;
    }
    const QVariantMap row = m_rows.at(at).toMap();
    const QString uid = row.value("uid").toString();
    QStringList folders;
    for (const QVariant &folder : row.value("folders").toList())
        folders << folder.toString();
    if (folders.isEmpty())
        folders << row.value("folder").toString();

    QString error;
    if (!backup::moveFolders(m_backupDir, m_addonDir, folders, uid, QStringLiteral("remove"), &error)) {
        if (error == QStringLiteral("backup-dir"))
            setStatusMessage(tr("Could not create the backup folder."));
        else if (error == QStringLiteral("manifest-write"))
            setStatusMessage(tr("Could not write the backup manifest."));
        else
            setStatusMessage(tr("Could not back up the add-on; nothing was removed."));
        return false;
    }

    const QString title = row.value("title").toString();
    refresh();
    setStatusMessage(tr("Removed %1. Its folders were backed up.").arg(title));
    return true;
}

bool InstalledModel::removeMany(const QStringList &keys) {
    QStringList removed, failed;
    for (const QString &key : keys) {
        const int at = rowFor(key);
        const QString title = at >= 0 ? m_rows.at(at).toMap().value(QStringLiteral("title")).toString() : key;
        if (remove(key))
            removed << title;
        else
            failed << title;
    }
    if (!failed.isEmpty())
        setStatusMessage(tr("Could not remove: %1.").arg(failed.join(QStringLiteral(", "))));
    else
        setStatusMessage(tr("Removed unneeded libraries: %1. Their folders were backed up.").arg(removed.join(QStringLiteral(", "))));
    return failed.isEmpty();
}

void InstalledModel::keepLibraries(const QStringList &titles) {
    setStatusMessage(tr("Kept these libraries: %1. They remain installed.").arg(titles.join(QStringLiteral(", "))));
}

void InstalledModel::update(const QString &key) {
    const int at = rowFor(key);
    if (at < 0 || !m_installer)
        return;
    const QVariantMap row = m_rows.at(at).toMap();
    if (!row.value("updateAvailable").toBool() || row.value("uid").toString().isEmpty()) {
        setStatusMessage(tr("No update is available for this add-on."));
        return;
    }
    setStatusMessage(QString());
    const QString uid = row.value("uid").toString();
    m_pendingUpdates.clear();
    m_pendingUpdates.insert(uid, row.value("availableVersion").toString());
    m_installer->update(QVariantList{uid});
}

void InstalledModel::updateAll() {
    QStringList uids;
    QHash<QString, QString> versions;
    for (const QVariant &entry : m_rows) {
        const QVariantMap row = entry.toMap();
        const QString uid = row.value("uid").toString();
        if (row.value("updateAvailable").toBool() && !uid.isEmpty()) {
            uids << uid;
            versions.insert(uid, row.value("availableVersion").toString());
        }
    }
    if (uids.isEmpty()) {
        setStatusMessage(tr("No updates are available."));
        return;
    }
    setStatusMessage(QString());
    QVariantList values;
    m_pendingUpdates.clear();
    for (const QString &uid : uids) {
        values << uid;
        m_pendingUpdates.insert(uid, versions.value(uid));
    }
    m_installer->update(values);
}

void InstalledModel::installDependencies(const QString &key) {
    const int at = rowFor(key);
    if (at < 0 || !m_installer) {
        setStatusMessage(tr("That add-on is no longer installed."));
        return;
    }
    const QVariantMap row = m_rows.at(at).toMap();
    QStringList uids, unknown;
    for (const QVariant &entry : row.value("missingDependencyDetails").toList()) {
        const QVariantMap dep = entry.toMap();
        const QString name = dep.value("name").toString();
        const QString storedUid = dep.value("uid").toString();
        const QString uid = !storedUid.isEmpty() && m_index && !m_index->addonFor(storedUid).isEmpty()
                                ? storedUid
                                : dependencies::catalogUidFor(m_index, name);
        if (uid.isEmpty()) {
            unknown << name;
            continue;
        }
        const QVariantMap addon = m_index ? m_index->addonFor(uid) : QVariantMap();
        bool installedOnDisk = false;
        for (const QVariant &dir : addon.value("dirs").toList()) {
            const QString folder = dir.toString();
            if (!folder.isEmpty() && QFileInfo(m_addonDir + QLatin1Char('/') + folder).isDir()) {
                installedOnDisk = true;
                break;
            }
        }
        if (!installedOnDisk && !uids.contains(uid))
            uids << uid;
    }
    if (uids.isEmpty()) {
        if (unknown.isEmpty())
            setStatusMessage(tr("All dependencies are already installed."));
        else if (!m_index || m_index->addons().isEmpty())
            setStatusMessage(tr("The add-on catalog is still loading. Try again in a moment."));
        else {
            setStatusMessage(QString());
            setDependencyNotice(tr("%1 is not in the catalog; skipped. The add-on stays installed.")
                                    .arg(unknown.join(QStringLiteral(", "))));
        }
        return;
    }
    setStatusMessage(QString());
    setDependencyNotice(QString());
    QVariantList values;
    for (const QString &uid : uids)
        values << uid;
    // Only absent add-ons remain, so install them; never re-update installed ones.
    m_installer->install(values);
}
