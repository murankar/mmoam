#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class QProcess;

// Runs an add-on's own data-update script (DownloadNewData.sh) with /bin/sh,
// streaming its merged output into a small console. Before anything runs the
// add-on folders are copied into a "pre-script" backup, and the script is
// refused while ESO is running so it cannot touch files the game has open.
class DataScriptRunner : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString output READ output NOTIFY outputChanged)
    Q_PROPERTY(QString scriptName READ scriptName NOTIFY scriptNameChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    explicit DataScriptRunner(QObject *parent = nullptr);
    ~DataScriptRunner() override;

    bool running() const { return m_running; }
    QString output() const { return m_output; }
    QString scriptName() const { return m_scriptName; }
    QString error() const { return m_error; }

    void setEsoRunningChecker(std::function<bool()> checker);

    Q_INVOKABLE void run(const QString &scriptPath, const QString &addonDir,
                         const QString &backupDir, const QStringList &folders);
    Q_INVOKABLE void cancel();

signals:
    void runningChanged();
    void outputChanged();
    void scriptNameChanged();
    void errorChanged();
    void finished(bool success);

private:
    void setRunning(bool running);
    void setOutput(const QString &output);
    void setScriptName(const QString &name);
    void setError(const QString &error);
    bool esoRunning() const;
    void appendOutput(const QString &text);

    QProcess *m_process = nullptr;
    QString m_output;
    QString m_scriptName;
    QString m_error;
    bool m_running = false;
    bool m_cancelled = false;
    std::function<bool()> m_esoRunning;
};
