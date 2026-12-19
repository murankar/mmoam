#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <memory>

#include "dependencyresolver.h"

class AddonIndex;
class QTemporaryDir;

// Installs selected add-ons one at a time. Every step is asynchronous, each
// item has its own state, and the whole job holds an event-loop lock so the
// app survives a window close until the install has finished.
//
// Dependencies can only be read from an add-on's manifest, so an archive is
// verified and unpacked into a staging folder first. Nothing is moved into
// AddOns until the dependency check (and, when needed, the user's answer) is
// done. Cancelling discards staging; declining moves only the requested
// add-ons and reports the dependencies that were left out.
class Installer : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString addonDir READ addonDir WRITE setAddonDir NOTIFY addonDirChanged)
    Q_PROPERTY(QString backupDir READ backupDir WRITE setBackupDir NOTIFY backupDirChanged)
    Q_PROPERTY(int completed READ completed NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY progressChanged)
    Q_PROPERTY(QString cacheDir READ cacheDir CONSTANT)
    Q_PROPERTY(bool confirmationPending READ confirmationPending NOTIFY confirmationPendingChanged)
    Q_PROPERTY(QVariantList pendingDependencies READ pendingDependencies NOTIFY pendingDependenciesChanged)
    Q_PROPERTY(QString warning READ warning NOTIFY warningChanged)
    Q_PROPERTY(QVariantList lastRunResults READ lastRunResults NOTIFY lastRunResultsChanged)

public:
    explicit Installer(AddonIndex *index, const QString &cacheDir = {}, QObject *parent = nullptr);
    ~Installer() override;

    QVariantList items() const { return m_items; }
    bool running() const { return m_running; }
    QString error() const { return m_error; }
    QString addonDir() const { return m_addonDir; }
    QString backupDir() const { return m_backupDir; }
    int completed() const { return m_completed; }
    int total() const { return m_total; }
    QString currentName() const { return m_currentName; }
    QString cacheDir() const { return m_cacheDir; }
    bool confirmationPending() const { return m_confirmationPending; }
    QVariantList pendingDependencies() const { return m_pendingDependencies; }
    QString warning() const { return m_warning; }
    QVariantList lastRunResults() const { return m_lastRunResults; }

    void setAddonDir(const QString &dir);
    void setBackupDir(const QString &dir);

    Q_INVOKABLE void install(const QVariantList &uids);
    // True when a catalog UID's UIDir folders are already in AddOns. Used by
    // Browse to disable its rows and by install() to refuse a double install.
    Q_INVOKABLE bool isInstalledUid(const QString &uid) const;
    // User-initiated only: never called on startup or on a catalog refresh.
    Q_INVOKABLE void update(const QVariantList &uids);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void confirmWithDependencies();
    Q_INVOKABLE void confirmWithoutDependencies();
    Q_INVOKABLE void cancelConfirmation();
    // Feeds the dependency dialog with sample rows for the look harness; it
    // never touches a user's add-ons.
    Q_INVOKABLE void showDependencyPreview();

signals:
    void itemsChanged();
    void runningChanged();
    void errorChanged();
    void addonDirChanged();
    void backupDirChanged();
    void progressChanged();
    void finished(bool success);
    void confirmationPendingChanged();
    void pendingDependenciesChanged();
    void warningChanged();
    void lastRunResultsChanged();

private:
    struct Job {
        bool ok = false;
        QString error;
    };

    struct Staged {
        QString uid;
        QString name;
        QStringList dirs;
        bool update = false;
        std::shared_ptr<QTemporaryDir> dir;
    };

    void begin(const QVariantList &uids, bool updateMode);
    void updateItems();
    void setItemState(int index, const QString &state, const QString &itemError = {});
    void next();
    void download(int index, const QString &uid, const QVariantMap &details);
    void startExtraction(int index, const QString &uid, const QByteArray &zip, const QVariantMap &details);
    void extractionFinished();
    bool moveIntoPlace(const Staged &staged, QString *error);
    void failItem(int index, const QString &message);
    void collectDependencies();
    void finishStaging();
    void applyStaged(bool withDependencies);
    void cleanupStaging();
    void setConfirmationPending(bool pending);
    void setPendingDependencies(const QVariantList &dependencies);
    void setWarning(const QString &message);
    void complete(bool success);
    void setError(const QString &message);

    AddonIndex *m_index = nullptr;
    DependencyResolver m_resolver;
    QString m_cacheDir;
    QString m_addonDir;
    QString m_backupDir;
    QString m_error;
    QVariantList m_items;
    QString m_currentName;
    int m_completed = 0;
    int m_total = 0;
    int m_activeIndex = -1;
    QString m_activeUid;
    QStringList m_activeDirs;
    QString m_activeName;
    bool m_activeUpdate = false;
    std::shared_ptr<QTemporaryDir> m_activeStage;
    std::shared_ptr<Job> m_activeJob;
    std::unique_ptr<QEventLoopLocker> m_jobLock;
    QHash<QString, Staged> m_staged;
    QHash<QString, QVariantMap> m_toAdd;
    QHash<QString, QVariantMap> m_unresolved;
    QVariantList m_pendingDependencies;
    QFutureWatcher<void> *m_watcher = nullptr;
    bool m_running = false;
    bool m_updateMode = false;
    bool m_confirmationPending = false;
    int m_dependencyRounds = 0;
    QString m_warning;
    QVariantList m_lastRunResults;
};
