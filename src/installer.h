#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <memory>

class AddonIndex;
class QTemporaryDir;

// Installs selected add-ons one at a time. Every step is asynchronous, each
// item has its own state, and the whole job holds an event-loop lock so the
// app survives a window close until the install has finished. Updates reuse
// this pipeline; the only difference is that replaced folders are kept under
// <backupDir>/addons/<timestamp> instead of being discarded.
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

    void setAddonDir(const QString &dir);
    void setBackupDir(const QString &dir);

    Q_INVOKABLE void install(const QVariantList &uids);
    // User-initiated only: never called on startup or on a catalog refresh.
    Q_INVOKABLE void update(const QVariantList &uids);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void rescan();

signals:
    void itemsChanged();
    void runningChanged();
    void errorChanged();
    void addonDirChanged();
    void backupDirChanged();
    void progressChanged();
    void finished(bool success);

private:
    struct Job {
        bool ok = false;
        QString error;
    };

    void begin(const QVariantList &uids, bool updateMode);
    void updateItems();
    void setItemState(int index, const QString &state, const QString &itemError = {});
    void next();
    void download(int index, const QString &uid, const QVariantMap &details);
    void startExtraction(int index, const QString &uid, const QByteArray &zip, const QVariantMap &details);
    void extractionFinished();
    bool moveIntoPlace(const QString &uid, const QStringList &dirs, QString *error);
    void failItem(int index, const QString &message);
    void complete();
    void setError(const QString &message);

    AddonIndex *m_index = nullptr;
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
    std::shared_ptr<Job> m_activeJob;
    std::unique_ptr<QEventLoopLocker> m_jobLock;
    std::unique_ptr<QTemporaryDir> m_staging;
    QFutureWatcher<void> *m_watcher = nullptr;
    bool m_running = false;
    bool m_updateMode = false;
};
