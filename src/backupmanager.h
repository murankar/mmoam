#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <functional>
#include <memory>

#include "backup.h"

class AddonIndex;

// The state behind the Backups view. File work runs in QtConcurrent jobs that
// hold an event-loop lock, so a large SavedVariables folder never blocks the
// GUI and closing the window cannot kill a half-finished restore.
//
// The ESO-running check and the reinstall request are injectable: the app
// scans /proc and hands missing add-ons to Installer, tests use fakes.
class BackupManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList backups READ backups NOTIFY backupsChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QVariantMap restorePlan READ restorePlan NOTIFY restorePlanChanged)

public:
    struct RestoreResult {
        bool ok = false;
        QString error;              // already translated
        QStringList reinstallUids;  // missing add-ons found in the catalog
    };

    explicit BackupManager(AddonIndex *index, QObject *parent = nullptr);
    ~BackupManager() override;

    QVariantList backups() const { return m_backups; }
    QString statusMessage() const { return m_statusMessage; }
    QString error() const { return m_error; }
    bool busy() const { return m_busy; }
    QVariantMap restorePlan() const { return m_restorePlan; }

    void setAddonDir(const QString &dir);
    void setBackupDir(const QString &dir);
    QString addonDir() const { return m_addonDir; }
    QString backupDir() const { return m_backupDir; }

    void setEsoRunningChecker(std::function<bool()> checker);
    void setReinstallRequest(std::function<void(const QStringList &)> request);

    static bool defaultEsoRunning();

    // Computed on an explicit "Restore" action and exposed as a property so
    // the confirmation dialog rebinds when a different backup is chosen.
    QVariantMap planFor(const QString &path) const;

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void backUpNow();
    Q_INVOKABLE void prepareRestore(const QString &path);
    Q_INVOKABLE void cancelRestore();
    Q_INVOKABLE void confirmRestore();
    Q_INVOKABLE bool deleteBackup(const QString &path);
    Q_INVOKABLE void clearError();

    // The same work the async actions do, kept public for tests that want a
    // deterministic result without waiting for a worker.
    backup::SavedVarsInfo runBackup();
    RestoreResult runRestore(const QVariantMap &plan);

signals:
    void backupsChanged();
    void statusMessageChanged();
    void errorChanged();
    void busyChanged();
    void restorePlanChanged();
    void operationFinished(bool ok);

private:
    void setStatusMessage(const QString &message);
    void setError(const QString &message);
    void setBusy(bool busy);
    void setRestorePlan(const QVariantMap &plan);
    QString nameForFolder(const QString &folder) const;
    QString uidForFolder(const QString &folder) const;
    bool esoRunning() const;
    QVariantList scanBackups() const;

    AddonIndex *m_index = nullptr;
    QString m_addonDir;
    QString m_backupDir;
    QString m_statusMessage;
    QString m_error;
    QVariantList m_backups;
    QVariantMap m_restorePlan;
    bool m_busy = false;

    std::function<bool()> m_esoRunning;
    std::function<void(const QStringList &)> m_reinstall;
    QFutureWatcher<backup::SavedVarsInfo> *m_backupWatcher = nullptr;
    QFutureWatcher<RestoreResult> *m_restoreWatcher = nullptr;
    std::unique_ptr<QEventLoopLocker> m_lock;
};
