#include "installedmodel.h"

#include "addonindex.h"
#include "backup.h"
#include "dependencyresolver.h"
#include "installer.h"
#include "manifest.h"

#include <QDir>

#include <algorithm>
#include <QFileInfo>
#include <QHash>

namespace {

void mergeList(QStringList &into, const QStringList &values) {
    for (const QString &value : values)
        if (!into.contains(value, Qt::CaseInsensitive))
            into << value;
}

struct Group {
    QString uid;
    QStringList folders;
    QString title;
    QString author;
    QString version;
    QStringList dependsOn;
    QStringList savedVariables;
    QStringList savedVariablesPerCharacter;
    bool anyValid = false;
    bool isLibrary = false;
};

} // namespace

InstalledModel::InstalledModel(AddonIndex *index, Installer *installer, QObject *parent)
    : QObject(parent), m_index(index), m_installer(installer) {
    // An install or update changes what is on disk, so rescan when it ends.
    if (m_installer)
        connect(m_installer, &Installer::finished, this, [this] { refresh(); });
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
    for (const Manifest &entry : manifests)
        installedInfos << dependencies::fromManifest(entry);

    QHash<QString, QVariantMap> byFolder;
    QHash<QString, QVariantMap> byName;
    if (m_index) {
        for (const QVariant &entry : m_index->addons()) {
            const QVariantMap addon = entry.toMap();
            const QString uid = addon.value("uid").toString();
            if (uid.isEmpty())
                continue;
            for (const QVariant &folder : addon.value("dirs").toList())
                byFolder.insert(folder.toString().toLower(), addon);
            const QString name = addon.value("name").toString();
            if (!name.isEmpty())
                byName.insert(name.toLower(), addon);
        }
    }

    QList<Group> groups;
    QHash<QString, int> groupFor;
    QStringList allFolders;
    for (const Manifest &item : manifests) {
        allFolders << item.folder;
        const QString folderKey = item.folder.toLower();
        QVariantMap catalog = byFolder.value(folderKey);
        if (catalog.isEmpty() && item.valid && !item.title.isEmpty())
            catalog = byName.value(item.title.toLower());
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
            missingNames << dep.name;
            if (!dep.uid.isEmpty())
                missingUids << dep.uid;
            missingDetails << dep.toMap();
        }
        missing += missingDeps.size();

        QVariantMap row;
        row.insert(QStringLiteral("key"), group.uid.isEmpty() ? group.folders.first() : group.uid);
        row.insert(QStringLiteral("uid"), group.uid);
        row.insert(QStringLiteral("folder"), group.folders.first());
        row.insert(QStringLiteral("folders"), group.folders);
        row.insert(QStringLiteral("title"), group.title.isEmpty() ? group.folders.first() : group.title);
        row.insert(QStringLiteral("author"), group.author);
        row.insert(QStringLiteral("installedVersion"), group.version);
        row.insert(QStringLiteral("isLibrary"), group.isLibrary);
        row.insert(QStringLiteral("dependencies"), group.dependsOn);
        row.insert(QStringLiteral("savedVariables"), group.savedVariables);
        row.insert(QStringLiteral("savedVariablesPerCharacter"), group.savedVariablesPerCharacter);
        row.insert(QStringLiteral("missingDependencies"), missingNames);
        row.insert(QStringLiteral("missingDependencyUids"), missingUids);
        row.insert(QStringLiteral("missingDependencyDetails"), missingDetails);
        row.insert(QStringLiteral("unknown"), group.uid.isEmpty());
        row.insert(QStringLiteral("invalid"), !group.anyValid);

        const QVariantMap catalog = m_index ? m_index->addonFor(group.uid) : QVariantMap();
        const QString available = group.uid.isEmpty() ? QString() : catalog.value("version").toString();
        const bool update = !group.uid.isEmpty() && !group.version.isEmpty()
                            && !manifest::sameVersion(group.version, available);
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
    m_installer->update(QVariantList{row.value("uid").toString()});
}

void InstalledModel::updateAll() {
    QStringList uids;
    for (const QVariant &entry : m_rows) {
        const QVariantMap row = entry.toMap();
        if (row.value("updateAvailable").toBool() && !row.value("uid").toString().isEmpty())
            uids << row.value("uid").toString();
    }
    if (uids.isEmpty()) {
        setStatusMessage(tr("No updates are available."));
        return;
    }
    setStatusMessage(QString());
    QVariantList values;
    for (const QString &uid : uids)
        values << uid;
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
        const QString uid = dep.value("uid").toString();
        if (uid.isEmpty())
            unknown << dep.value("name").toString();
        else if (!uids.contains(uid))
            uids << uid;
    }
    if (uids.isEmpty()) {
        if (unknown.isEmpty())
            setStatusMessage(tr("No missing dependencies were found."));
        else
            setStatusMessage(tr("No catalog entry is available for: %1.").arg(unknown.join(QStringLiteral(", "))));
        return;
    }
    setStatusMessage(QString());
    QVariantList values;
    for (const QString &uid : uids)
        values << uid;
    // Updating keeps a copy of an older dependency under the backup folder.
    if (!m_backupDir.isEmpty())
        m_installer->update(values);
    else
        m_installer->install(values);
}
