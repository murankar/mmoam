#pragma once

#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <functional>

// Keeps the Tamriel Trade Centre price tables fresh by downloading the public
// archive and replacing the PriceTable*.lua files in the TTC add-on folder.
// Runs either from the app while it is open or from the background systemd
// user service (persistent mode, with a heartbeat-based auto-off watchdog).
class TtcManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(int intervalSeconds READ intervalSeconds WRITE setIntervalSeconds NOTIFY intervalSecondsChanged)
    Q_PROPERTY(int autoOffHours READ autoOffHours WRITE setAutoOffHours NOTIFY autoOffHoursChanged)
    Q_PROPERTY(QString region READ region WRITE setRegion NOTIFY regionChanged)
    Q_PROPERTY(QString serviceState READ serviceState NOTIFY serviceStateChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString logText READ logText NOTIFY logTextChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString addonDir READ addonDir WRITE setAddonDir NOTIFY addonDirChanged)

public:
    // Tests pass explicit temp config and state dirs; empty uses the env
    // overrides or the standard per-user locations.
    //
    // headless marks the process as the background service itself (the
    // --ttc-headless entry point, which the systemd unit and the Windows
    // Scheduled Task run). It then keeps persistent mode even when the
    // service manager cannot be reached, because the service is this very
    // process and the state query can lose a race with the scheduler.
    explicit TtcManager(const QString &configDir = {}, const QString &stateDir = {}, QObject *parent = nullptr,
                        bool headless = false);

    // Forces the Windows service (a Scheduled Task) on any platform, so the
    // Windows path can be tested on Linux. False means "the real platform".
    void setForceWindows(bool force) { m_forceWindows = force; }
    bool forceWindows() const { return m_forceWindows; }
    // True when this build uses the Windows Scheduled Task.
    bool usesScheduledTask() const;

    QString mode() const { return m_mode; }
    int intervalSeconds() const { return m_intervalSeconds; }
    int autoOffHours() const { return m_autoOffHours; }
    QString region() const { return m_region; }
    QString serviceState() const { return m_serviceState; }
    QString statusMessage() const { return m_statusMessage; }
    QString logText() const { return m_logText; }
    bool busy() const { return m_busy; }
    QString addonDir() const { return m_addonDir; }

    void setMode(const QString &mode);
    void setIntervalSeconds(int seconds);
    void setAutoOffHours(int hours);
    void setRegion(const QString &region);
    void setAddonDir(const QString &dir);

    // Injectable side effects for tests, like BackupManager's ESO guard.
    void setEsoRunningChecker(std::function<bool()> checker);
    void setCommandRunner(std::function<int(const QStringList &)> runner);
    // Like the runner above, but also returns what the command printed. The
    // Windows Scheduled Task status is read from its output.
    void setCapturingCommandRunner(std::function<int(const QStringList &, QString *)> runner);

    Q_INVOKABLE bool runOnce();
    Q_INVOKABLE void enableService();
    Q_INVOKABLE void disableService();
    Q_INVOKABLE void refreshServiceState();
    Q_INVOKABLE void touchHeartbeat();
    Q_INVOKABLE void checkAutoOff(qint64 nowMs = -1);

    // Used by the headless service entry point: reloads settings and starts
    // the update and watchdog timers only when persistent mode is selected.
    bool prepareHeadless();

signals:
    void modeChanged();
    void intervalSecondsChanged();
    void autoOffHoursChanged();
    void regionChanged();
    void serviceStateChanged();
    void statusMessageChanged();
    void logTextChanged();
    void busyChanged();
    void addonDirChanged();

private:
    QString settingsPath() const;
    QString heartbeatPath() const;
    void loadSettings();
    void persistSettings();
    void loadLogTail();
    void log(const QString &level, const QString &message);
    void applyMode(const QString &mode);
    void startIntervalTimer();
    void startWatchdog();
    void stopTimers();
    void setServiceState(const QString &state);
    void setStatusMessage(const QString &message);
    void setBusy(bool busy);
    void recordDownloadFailure();
    void resetBackoff();
    bool extractPriceTables(const QByteArray &zip, QMap<QString, QByteArray> *files, QString *error);
    QByteArray fetch(const QUrl &url, QString *error);
    int runCommand(const QStringList &args);
    int runCommandCapturing(const QStringList &args, QString *output);
    bool esoRunning() const;
    // The service commands for this platform. They are the same on every
    // call, so they are built once and kept.
    QStringList enableCommand() const;
    QStringList disableCommand() const;
    QStringList statusCommand() const;
    // The Windows Scheduled Task has to be started explicitly; the systemd
    // unit starts itself with --now.
    bool startServiceNow();

    QString m_configDir;
    QString m_stateDir;
    QString m_addonDir;
    QString m_mode = QStringLiteral("off");
    int m_intervalSeconds = 21600;
    int m_autoOffHours = 6;
    int m_backoffSeconds = 0;
    qint64 m_nextAttemptMs = 0;
    QString m_region = QStringLiteral("na");
    QString m_serviceState = QStringLiteral("off");
    QString m_statusMessage;
    QString m_logText;
    bool m_busy = false;

    QTimer m_intervalTimer;
    QTimer m_watchdogTimer;
    bool m_headless = false;
    bool m_forceWindows = false;
    std::function<bool()> m_esoRunning;
    std::function<int(const QStringList &)> m_commandRunner;
    std::function<int(const QStringList &, QString *)> m_capturingCommandRunner;
};
