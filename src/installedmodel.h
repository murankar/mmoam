#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>

class AddonIndex;
class Installer;

// What is actually on disk in AddOns, joined with the mmoui catalog. One row
// per add-on: a catalog UID can own several folders (UIDir), and a folder that
// matches nothing in the catalog is still shown as unknown.
class InstalledModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList addons READ addons NOTIFY addonsChanged)
    Q_PROPERTY(int count READ count NOTIFY addonsChanged)
    Q_PROPERTY(int updatesAvailable READ updatesAvailable NOTIFY addonsChanged)
    Q_PROPERTY(int missingDependenciesCount READ missingDependenciesCount NOTIFY addonsChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString dependencyNotice READ dependencyNotice NOTIFY dependencyNoticeChanged)

public:
    explicit InstalledModel(AddonIndex *index, Installer *installer, QObject *parent = nullptr);

    QVariantList addons() const { return m_rows; }
    int count() const { return m_rows.size(); }
    int updatesAvailable() const { return m_updates; }
    int missingDependenciesCount() const { return m_missingDependencies; }
    QString statusMessage() const { return m_statusMessage; }
    QString dependencyNotice() const { return m_dependencyNotice; }

    void setAddonDir(const QString &dir);
    void setBackupDir(const QString &dir);
    QString addonDir() const { return m_addonDir; }
    QString backupDir() const { return m_backupDir; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE QVariantList search(const QString &query, bool updatesOnly) const;
    // Both are user actions only. remove() backs up before it deletes and
    // reports failure without touching the folders.
    Q_INVOKABLE bool remove(const QString &key);
    Q_INVOKABLE bool removeMany(const QStringList &keys);
    Q_INVOKABLE void keepLibraries(const QStringList &titles);
    // Read-only reverse-dependency check used before any removal dialog:
    // dependents hard-blocks, orphans are libraries that nothing else needs.
    Q_INVOKABLE QVariantMap removalCheck(const QString &key) const;
    Q_INVOKABLE void update(const QString &key);
    Q_INVOKABLE void updateAll();
    // Installs the catalog entries behind an add-on's missing dependencies.
    Q_INVOKABLE void installDependencies(const QString &key);
    Q_INVOKABLE void clearDependencyNotice();

signals:
    void addonsChanged();
    void statusMessageChanged();
    void dependencyNoticeChanged();

private:
    int rowFor(const QString &key) const;
    void setStatusMessage(const QString &message);
    void setDependencyNotice(const QString &notice);
    void loadAppliedUpdates();
    void persistAppliedUpdates();

    AddonIndex *m_index = nullptr;
    Installer *m_installer = nullptr;
    QString m_addonDir;
    QString m_backupDir;
    QString m_statusMessage;
    QString m_dependencyNotice;
    QVariantList m_rows;
    int m_updates = 0;
    int m_missingDependencies = 0;
    QHash<QString, QString> m_appliedUpdates;
    QHash<QString, QString> m_pendingUpdates;
    bool m_appliedLoaded = false;
};
