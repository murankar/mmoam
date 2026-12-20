#include "datascript.h"

#include "backup.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

#ifdef Q_OS_UNIX
#include <csignal>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace {

#ifdef Q_OS_UNIX
bool isRunningEsoName(const QString &name) {
    return name.compare(QStringLiteral("eso64.exe"), Qt::CaseInsensitive) == 0
           || name.compare(QStringLiteral("eso64"), Qt::CaseInsensitive) == 0
           || name.compare(QStringLiteral("eso"), Qt::CaseInsensitive) == 0;
}

// Same /proc scan as BackupManager::defaultEsoRunning, kept here so the
// runner has no dependency on the backups view's manager.
bool defaultEsoRunning() {
    QDirIterator processes(QStringLiteral("/proc"), {QStringLiteral("[0-9]*")},
                           QDir::Dirs | QDir::NoDotAndDotDot);
    while (processes.hasNext()) {
        const QString base = processes.next();
        QFile comm(base + QStringLiteral("/comm"));
        if (comm.open(QIODevice::ReadOnly) && isRunningEsoName(QString::fromUtf8(comm.readAll()).trimmed()))
            return true;
        QFile cmdline(base + QStringLiteral("/cmdline"));
        if (cmdline.open(QIODevice::ReadOnly)) {
            const QString line = QString::fromUtf8(cmdline.readAll()).replace(QChar(0), QChar(' '));
            if (line.contains(QStringLiteral("eso64"), Qt::CaseInsensitive))
                return true;
        }
    }
    return false;
}
#else
// Windows has no /proc. The equivalent check (is the game running?) is not
// implemented yet, so the guard reports "not running" and never blocks the
// user. Nothing else depends on this: the runner only uses it to refuse a
// data script while the game holds files open.
bool defaultEsoRunning() {
    return false;
}
#endif

constexpr int kMaxOutputLines = 2000;

} // namespace

namespace datascript {

QStringList scriptNames() {
#ifdef Q_OS_UNIX
    return {QStringLiteral("DownloadNewData.sh"), QStringLiteral("DownloadNewData.ps1"),
            QStringLiteral("DownloadNewData.bat")};
#else
    return {QStringLiteral("DownloadNewData.ps1"), QStringLiteral("DownloadNewData.bat"),
            QStringLiteral("DownloadNewData.cmd"), QStringLiteral("DownloadNewData.sh")};
#endif
}

bool isRunnable(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
#ifdef Q_OS_UNIX
    // /bin/sh runs a .sh script whatever its permissions say.
    return suffix == QStringLiteral("sh");
#else
    // PowerShell and cmd.exe run these; a .sh needs a shell this app has no
    // portable way to provide on Windows.
    return suffix == QStringLiteral("ps1") || suffix == QStringLiteral("bat") || suffix == QStringLiteral("cmd");
#endif
}

QString programFor(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
#ifdef Q_OS_UNIX
    Q_UNUSED(path);
    Q_UNUSED(suffix);
    return QStringLiteral("/bin/sh");
#else
    if (suffix == QStringLiteral("ps1"))
        return QStringLiteral("powershell.exe");
    return QStringLiteral("cmd.exe");
#endif
}

QStringList argumentsFor(const QString &path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
#ifdef Q_OS_UNIX
    Q_UNUSED(suffix);
    return {path};
#else
    if (suffix == QStringLiteral("ps1"))
        return {QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                QStringLiteral("-File"), path};
    // cmd.exe needs the call built as one string, and quotes the path so a
    // space in the folder name does not split it.
    return {QStringLiteral("/c"), QStringLiteral("\"%1\"").arg(path)};
#endif
}

} // namespace datascript

DataScriptRunner::DataScriptRunner(QObject *parent) : QObject(parent) {}

DataScriptRunner::~DataScriptRunner() {
    if (!m_process)
        return;
    QProcess *process = m_process;
    m_process = nullptr;
    process->disconnect(this);
#ifdef Q_OS_UNIX
    const qint64 pid = process->processId();
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), SIGKILL);
    else
        process->kill();
#else
    process->kill();
#endif
    process->waitForFinished(1000);
    delete process;
}

void DataScriptRunner::setEsoRunningChecker(std::function<bool()> checker) {
    m_esoRunning = std::move(checker);
}

bool DataScriptRunner::esoRunning() const {
    return m_esoRunning ? m_esoRunning() : defaultEsoRunning();
}

void DataScriptRunner::setRunning(bool running) {
    if (m_running != running) {
        m_running = running;
        emit runningChanged();
    }
}

void DataScriptRunner::setOutput(const QString &output) {
    if (m_output != output) {
        m_output = output;
        emit outputChanged();
    }
}

void DataScriptRunner::setScriptName(const QString &name) {
    if (m_scriptName != name) {
        m_scriptName = name;
        emit scriptNameChanged();
    }
}

void DataScriptRunner::setError(const QString &error) {
    if (m_error != error) {
        m_error = error;
        emit errorChanged();
    }
}

void DataScriptRunner::appendOutput(const QString &text) {
    if (text.isEmpty())
        return;
    QString combined = m_output + text;
    // Keep the console bounded; old lines fall off the top.
    int newlines = combined.count(QLatin1Char('\n'));
    if (newlines > kMaxOutputLines) {
        int cut = 0;
        const int remove = newlines - kMaxOutputLines;
        for (int i = 0; i < remove; ++i) {
            const int next = combined.indexOf(QLatin1Char('\n'), cut);
            if (next < 0)
                break;
            cut = next + 1;
        }
        combined.remove(0, cut);
    }
    if (m_output != combined) {
        m_output = combined;
        emit outputChanged();
    }
}

void DataScriptRunner::run(const QString &scriptPath, const QString &addonDir,
                           const QString &backupDir, const QStringList &folders) {
    if (m_running)
        return;
    setOutput(QString());
    setScriptName(QFileInfo(scriptPath).fileName());

    if (esoRunning()) {
        setError(tr("Close The Elder Scrolls Online before updating add-on data."));
        emit finished(false);
        return;
    }
    if (scriptPath.isEmpty() || !QFileInfo(scriptPath).isFile() || addonDir.isEmpty()) {
        setError(tr("The data script was not found."));
        emit finished(false);
        return;
    }

    QString backupError;
    if (backupDir.isEmpty()
        || !backup::snapshotFolders(backupDir, addonDir, folders, QString(), QStringLiteral("pre-script"),
                                    &backupError)) {
        setError(tr("Could not back up the add-on before running the script; nothing was run."));
        emit finished(false);
        return;
    }

    setError(QString());
    m_cancelled = false;
    auto *process = new QProcess(this);
    m_process = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    const QString scriptDir = QFileInfo(scriptPath).absolutePath();
    process->setWorkingDirectory(scriptDir);
#ifdef Q_OS_UNIX
    // Own process group so cancel can stop the shell and any child it spawned.
    process->setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        appendOutput(QString::fromLocal8Bit(process->readAllStandardOutput()));
    });
    connect(process, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
        QProcess *finishedProcess = m_process;
        m_process = nullptr;
        if (finishedProcess) {
            appendOutput(QString::fromLocal8Bit(finishedProcess->readAllStandardOutput()));
            finishedProcess->deleteLater();
        }
        if (m_cancelled)
            appendOutput(tr("Cancelled.") + QLatin1Char('\n'));
        const bool success = !m_cancelled && exitStatus == QProcess::NormalExit && exitCode == 0;
        m_cancelled = false;
        setRunning(false);
        emit finished(success);
    });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError processError) {
        if (processError != QProcess::FailedToStart || !m_process)
            return;
        QProcess *failed = m_process;
        m_process = nullptr;
        failed->disconnect(this);
        failed->deleteLater();
        m_cancelled = false;
        setError(tr("Could not start the script."));
        setRunning(false);
        emit finished(false);
    });

    setRunning(true);
    // /bin/sh ignores a missing executable bit on the script, so downloads
    // unzipped without permissions still run. On Windows the script's own
    // extension decides the interpreter.
    process->start(datascript::programFor(scriptPath), datascript::argumentsFor(scriptPath));
}

void DataScriptRunner::cancel() {
    if (!m_running || !m_process)
        return;
    m_cancelled = true;
    QProcess *process = m_process;
#ifdef Q_OS_UNIX
    const qint64 pid = process->processId();
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), SIGTERM);
    else
        process->terminate();
#else
    process->terminate();
#endif
    if (!m_process)
        return;
    if (!process->waitForFinished(800)) {
#ifdef Q_OS_UNIX
        if (pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGKILL);
        else
            process->kill();
#else
        process->kill();
#endif
        process->waitForFinished(1000);
    }
}
