#include "ttcmanager.h"

#include "backupmanager.h"
#include "httpclient.h"
#include "installpaths.h"
#include "logging.h"
#include "ttcservice.h"

#include <archive.h>
#include <archive_entry.h>

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>

namespace {

constexpr int kMaxLogLines = 500;
constexpr int kCommandFailedToStart = -1;

QString contentOf(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

int defaultCommandRunner(const QStringList &args) {
    if (args.isEmpty())
        return kCommandFailedToStart;
    QProcess process;
    process.setProgram(args.first());
    process.setArguments(args.mid(1));
    process.start();
    if (!process.waitForStarted(5000))
        return kCommandFailedToStart;
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(2000);
        return kCommandFailedToStart;
    }
    if (process.exitStatus() != QProcess::NormalExit)
        return kCommandFailedToStart;
    return process.exitCode();
}

struct ArchiveReader {
    archive *handle = archive_read_new();
    ~ArchiveReader() { archive_read_free(handle); }
};

bool safeArchivePath(const QString &name) {
    // The same rules the installer uses, so a price table cannot carry a
    // name that Windows would refuse (a reserved device name, a forbidden
    // character, a trailing dot).
    return installpaths::isSafeArchivePath(installpaths::isWindows(), name);
}

} // namespace

TtcManager::TtcManager(const QString &configDir, const QString &stateDir, QObject *parent, bool headless)
    : QObject(parent) {
    m_headless = headless;
    const QString configFromEnv = qEnvironmentVariable("MMOAM_CONFIG_DIR");
    const QString defaultConfig = configFromEnv.isEmpty() ? QDir::homePath() + "/.config/mmoam" : configFromEnv;
    m_configDir = QDir::cleanPath(configDir.isEmpty() ? defaultConfig : configDir);
    // The state directory is resolved by the shared helper, so the TTC log
    // lands where the rest of the app's state lives.
    m_stateDir = QDir::cleanPath(stateDir.isEmpty() ? logging::stateDir() : stateDir);

    m_intervalTimer.setSingleShot(false);
    connect(&m_intervalTimer, &QTimer::timeout, this, [this] { runOnce(); });
    m_watchdogTimer.setSingleShot(false);
    m_watchdogTimer.setInterval(60000);
    connect(&m_watchdogTimer, &QTimer::timeout, this, [this] { checkAutoOff(); });

    loadSettings();
    loadLogTail();

    if (m_mode == QLatin1String("persistent")) {
        if (m_headless) {
            // This process is the background service. It does not ask the
            // service manager whether it is running, because on Windows a
            // Scheduled Task listing can lose the race with the scheduler
            // and report "Ready" while the task is already starting.
            touchHeartbeat();
            startWatchdog();
        } else {
            refreshServiceState();
            if (m_serviceState != QLatin1String("running")) {
                // Do not silently restart a service the user or system
                // stopped. An unknown state (the service manager could not
                // be reached) is not proof that the service stopped, so the
                // mode is kept and only the shown state is left unknown. On
                // Unix the state is the exit code of "systemctl --user
                // is-active", which is exact.
                if (!usesScheduledTask() || m_serviceState == QLatin1String("off"))
                    applyMode(QStringLiteral("off"));
            } else {
                touchHeartbeat();
                startWatchdog();
            }
        }
    } else if (m_mode == QLatin1String("whileOpen")) {
        startIntervalTimer();
    }
}

QString TtcManager::settingsPath() const {
    return m_configDir + "/settings.json";
}

QString TtcManager::heartbeatPath() const {
    return m_stateDir + "/ttc-heartbeat";
}

void TtcManager::loadSettings() {
    QFile file(settingsPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject settings = QJsonDocument::fromJson(file.readAll()).object();

    const QString addonDir = settings.value(QStringLiteral("addonDir")).toString();
    if (m_addonDir != addonDir) {
        m_addonDir = addonDir;
        emit addonDirChanged();
    }

    const QString rawMode = settings.value(QStringLiteral("ttcMode")).toString();
    const QString mode = (rawMode == QLatin1String("whileOpen") || rawMode == QLatin1String("persistent"))
                             ? rawMode : QStringLiteral("off");
    if (m_mode != mode) {
        m_mode = mode;
        emit modeChanged();
    }

    const int interval = settings.contains(QStringLiteral("ttcIntervalSeconds"))
                             ? qBound(900, settings.value(QStringLiteral("ttcIntervalSeconds")).toInt(21600), 86400) : 21600;
    if (m_intervalSeconds != interval) {
        m_intervalSeconds = interval;
        emit intervalSecondsChanged();
    }

    const int autoOff = settings.contains(QStringLiteral("ttcAutoOffHours"))
                            ? qBound(0, settings.value(QStringLiteral("ttcAutoOffHours")).toInt(6), 168) : 6;
    if (m_autoOffHours != autoOff) {
        m_autoOffHours = autoOff;
        emit autoOffHoursChanged();
    }

    const QString rawRegion = settings.value(QStringLiteral("ttcRegion")).toString();
    const QString region = (rawRegion == QLatin1String("na") || rawRegion == QLatin1String("eu")
                            || rawRegion == QLatin1String("both")) ? rawRegion : QStringLiteral("na");
    if (m_region != region) {
        m_region = region;
        emit regionChanged();
    }
}

void TtcManager::persistSettings() {
    QDir().mkpath(m_configDir);
    // Merge like Backend::saveSettings: the app's other keys must survive.
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath()).toUtf8()).object();
    settings.insert(QStringLiteral("ttcMode"), m_mode);
    settings.insert(QStringLiteral("ttcIntervalSeconds"), m_intervalSeconds);
    settings.insert(QStringLiteral("ttcAutoOffHours"), m_autoOffHours);
    settings.insert(QStringLiteral("ttcRegion"), m_region);

    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    if (file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) < 0) {
        file.cancelWriting();
        return;
    }
    file.commit();
}

void TtcManager::loadLogTail() {
    QFile file(m_stateDir + "/ttc.log");
    if (!file.open(QIODevice::ReadOnly))
        return;
    QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.size() > kMaxLogLines)
        lines = lines.mid(lines.size() - kMaxLogLines);
    m_logText = lines.join(QLatin1Char('\n'));
}

void TtcManager::log(const QString &level, const QString &message) {
    const QString line = QStringLiteral("[%1] [%2] %3")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                  level, message);
    QDir().mkpath(m_stateDir);
    QFile file(m_stateDir + "/ttc.log");
    if (file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        file.write(line.toUtf8());
        file.write("\n");
        file.close();
    }
    // The same event in the main log, so one pasted file shows the whole run.
    if (level == QLatin1String("WARN"))
        qCWarning(logging::ttc) << message;
    else if (level == QLatin1String("ERROR"))
        qCCritical(logging::ttc) << message;
    else
        qCInfo(logging::ttc) << message;
    QStringList lines = m_logText.isEmpty() ? QStringList() : m_logText.split(QLatin1Char('\n'));
    lines.append(line);
    if (lines.size() > kMaxLogLines)
        lines = lines.mid(lines.size() - kMaxLogLines);
    m_logText = lines.join(QLatin1Char('\n'));
    emit logTextChanged();
}

void TtcManager::setAddonDir(const QString &dir) {
    const QString clean = dir.isEmpty() ? QString() : QDir::cleanPath(dir);
    if (m_addonDir == clean)
        return;
    m_addonDir = clean;
    emit addonDirChanged();
}

void TtcManager::setMode(const QString &value) {
    const QString mode = (value == QLatin1String("whileOpen") || value == QLatin1String("persistent"))
                             ? value : QStringLiteral("off");
    if (mode == m_mode)
        return;
    if (mode == QLatin1String("off")) {
        stopTimers();
        if (m_serviceState == QLatin1String("running"))
            disableService();
        else
            applyMode(QStringLiteral("off"));
        return;
    }
    if (mode == QLatin1String("whileOpen")) {
        stopTimers();
        applyMode(QStringLiteral("whileOpen"));
        startIntervalTimer();
        return;
    }
    stopTimers();
    enableService();
}

void TtcManager::applyMode(const QString &mode) {
    const bool changed = m_mode != mode;
    m_mode = mode;
    if (changed)
        emit modeChanged();
    persistSettings();
}

void TtcManager::setIntervalSeconds(int seconds) {
    const int clamped = qBound(900, seconds, 86400);
    if (clamped == m_intervalSeconds)
        return;
    m_intervalSeconds = clamped;
    if (m_intervalTimer.isActive())
        m_intervalTimer.setInterval(clamped * 1000);
    emit intervalSecondsChanged();
    persistSettings();
}

void TtcManager::setAutoOffHours(int hours) {
    const int clamped = qBound(0, hours, 168);
    if (clamped == m_autoOffHours)
        return;
    m_autoOffHours = clamped;
    emit autoOffHoursChanged();
    persistSettings();
}

void TtcManager::setRegion(const QString &value) {
    const QString region = (value == QLatin1String("na") || value == QLatin1String("eu")
                            || value == QLatin1String("both")) ? value : QStringLiteral("na");
    if (region == m_region)
        return;
    m_region = region;
    emit regionChanged();
    persistSettings();
}

void TtcManager::setServiceState(const QString &state) {
    if (m_serviceState == state)
        return;
    m_serviceState = state;
    emit serviceStateChanged();
}

void TtcManager::setStatusMessage(const QString &message) {
    if (m_statusMessage == message)
        return;
    m_statusMessage = message;
    emit statusMessageChanged();
}

void TtcManager::setBusy(bool busy) {
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void TtcManager::recordDownloadFailure() {
    if (m_backoffSeconds <= 0)
        m_backoffSeconds = qMin(m_intervalSeconds, 3600);
    else
        m_backoffSeconds = qMin(m_backoffSeconds * 2, 3600);
    m_nextAttemptMs = QDateTime::currentMSecsSinceEpoch() + static_cast<qint64>(m_backoffSeconds) * 1000;
    log(QStringLiteral("WARN"), tr("Backing off for %1 s after a failed download.").arg(m_backoffSeconds));
}

void TtcManager::resetBackoff() {
    m_backoffSeconds = 0;
    m_nextAttemptMs = 0;
}

void TtcManager::setEsoRunningChecker(std::function<bool()> checker) {
    m_esoRunning = std::move(checker);
}

void TtcManager::setCommandRunner(std::function<int(const QStringList &)> runner) {
    m_commandRunner = std::move(runner);
}

void TtcManager::setCapturingCommandRunner(std::function<int(const QStringList &, QString *)> runner) {
    m_capturingCommandRunner = std::move(runner);
}

bool TtcManager::esoRunning() const {
    return m_esoRunning ? m_esoRunning() : BackupManager::defaultEsoRunning();
}

int TtcManager::runCommand(const QStringList &args) {
    return m_commandRunner ? m_commandRunner(args) : defaultCommandRunner(args);
}

int TtcManager::runCommandCapturing(const QStringList &args, QString *output) {
    if (m_capturingCommandRunner)
        return m_capturingCommandRunner(args, output);
    if (m_commandRunner) {
        // A plain runner cannot report its output; the caller gets an empty
        // listing and treats the exit code as the whole answer.
        if (output)
            output->clear();
        return m_commandRunner(args);
    }
    if (args.isEmpty())
        return kCommandFailedToStart;
    QProcess process;
    process.setProgram(args.first());
    process.setArguments(args.mid(1));
    process.start();
    if (!process.waitForStarted(5000))
        return kCommandFailedToStart;
    if (!process.waitForFinished(15000)) {
        process.kill();
        process.waitForFinished(2000);
        return kCommandFailedToStart;
    }
    if (process.exitStatus() != QProcess::NormalExit)
        return kCommandFailedToStart;
    if (output) {
        // Both streams: schtasks writes some of its errors to stderr, and
        // the listing is only useful when the whole answer is read.
        *output = QString::fromLocal8Bit(process.readAllStandardOutput())
                  + QString::fromLocal8Bit(process.readAllStandardError());
    }
    return process.exitCode();
}

bool TtcManager::usesScheduledTask() const {
    return m_forceWindows || ttcservice::isWindows();
}

QStringList TtcManager::enableCommand() const {
    if (usesScheduledTask())
        return ttcservice::windowsEnableCommand();
    return ttcservice::unixEnableCommand();
}

QStringList TtcManager::disableCommand() const {
    if (usesScheduledTask())
        return ttcservice::windowsDeleteCommand();
    return ttcservice::unixDisableCommand();
}

QStringList TtcManager::statusCommand() const {
    if (usesScheduledTask())
        return ttcservice::windowsQueryCommand();
    return ttcservice::unixStatusCommand();
}

bool TtcManager::startServiceNow() {
    // The systemd unit starts itself with --now; a Scheduled Task does not,
    // so it is started explicitly after it has been created.
    if (!usesScheduledTask())
        return true;
    const int code = runCommand(ttcservice::windowsRunCommand());
    if (code != 0) {
        log(QStringLiteral("WARN"), tr("Could not start the TTC background service."));
        return false;
    }
    return true;
}

void TtcManager::startIntervalTimer() {
    m_intervalTimer.setInterval(m_intervalSeconds * 1000);
    m_intervalTimer.start();
}

void TtcManager::startWatchdog() {
    m_watchdogTimer.setInterval(60000);
    m_watchdogTimer.start();
}

void TtcManager::stopTimers() {
    m_intervalTimer.stop();
    m_watchdogTimer.stop();
}

bool TtcManager::extractPriceTables(const QByteArray &zip, QMap<QString, QByteArray> *files, QString *error) {
    ArchiveReader reader;
    if (!reader.handle) {
        *error = tr("The downloaded archive is corrupt.");
        return false;
    }
    archive_read_support_filter_all(reader.handle);
    archive_read_support_format_all(reader.handle);
    if (archive_read_open_memory(reader.handle, zip.constData(), static_cast<size_t>(zip.size())) != ARCHIVE_OK) {
        *error = tr("The downloaded archive is corrupt.");
        return false;
    }

    static const QRegularExpression allowed(QStringLiteral("^PriceTable(NA|EU)?\\.lua$"));
    QMap<QString, QByteArray> extracted;
    archive_entry *entry = nullptr;
    int status = ARCHIVE_OK;
    while ((status = archive_read_next_header(reader.handle, &entry)) == ARCHIVE_OK) {
        const QString name = QString::fromUtf8(archive_entry_pathname(entry));
        if (!safeArchivePath(name)) {
            *error = tr("The archive contains unsafe paths and was rejected.");
            return false;
        }
        const auto type = archive_entry_filetype(entry);
        if (type != AE_IFREG || archive_entry_hardlink(entry) != nullptr) {
            *error = tr("The archive contains links or special files and was rejected.");
            return false;
        }
        const QString base = name.section(QLatin1Char('/'), -1);
        if (!allowed.match(base).hasMatch()) {
            *error = tr("The archive entry is not a TTC price table: %1").arg(name);
            return false;
        }
        QByteArray data;
        const void *buffer = nullptr;
        size_t size = 0;
        la_int64_t offset = 0;
        while ((status = archive_read_data_block(reader.handle, &buffer, &size, &offset)) == ARCHIVE_OK) {
            if (offset != static_cast<la_int64_t>(data.size())) {
                *error = tr("The downloaded archive is corrupt.");
                return false;
            }
            data.append(static_cast<const char *>(buffer), static_cast<qsizetype>(size));
        }
        if (status != ARCHIVE_EOF || extracted.contains(base)) {
            *error = tr("The downloaded archive is corrupt.");
            return false;
        }
        extracted.insert(base, data);
    }
    if (status != ARCHIVE_EOF || extracted.isEmpty()) {
        *error = tr("The downloaded archive is corrupt.");
        return false;
    }
    *files = extracted;
    return true;
}

QByteArray TtcManager::fetch(const QUrl &url, QString *error) {
    HttpClient client;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    bool done = false;
    QByteArray data;
    QString fetchError;
    client.get(url, [&](const QByteArray &body, const QString &err) {
        data = body;
        fetchError = err;
        done = true;
        loop.quit();
    });
    timeout.start(60000);
    if (!done)
        loop.exec();
    timeout.stop();
    if (!done) {
        data.clear();
        fetchError = tr("Network error: %1").arg(QStringLiteral("timeout"));
    }
    *error = fetchError;
    return data;
}

bool TtcManager::runOnce() {
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (m_nextAttemptMs > 0 && nowMs < m_nextAttemptMs) {
        const qint64 remainingSeconds = qMax<qint64>(1, (m_nextAttemptMs - nowMs + 999) / 1000);
        log(QStringLiteral("INFO"),
            tr("Skipping the TTC update while backing off; next attempt in %1 s.").arg(remainingSeconds));
        return false;
    }
    if (m_busy) {
        setStatusMessage(tr("TTC update is already running."));
        return false;
    }
    if (m_addonDir.isEmpty() || !QFileInfo(m_addonDir + "/TamrielTradeCentre").isDir()) {
        const QString message = tr("TTC add-on folder not set or missing.");
        log(QStringLiteral("ERROR"), message);
        setStatusMessage(message);
        return false;
    }
    if (esoRunning()) {
        const QString message = tr("Close The Elder Scrolls Online first");
        log(QStringLiteral("WARN"), message);
        setStatusMessage(message);
        return false;
    }

    setBusy(true);
    bool ok = true;
    QString lastError;
    QStringList endpoints;
    if (m_region == QLatin1String("eu"))
        endpoints << QStringLiteral("eu");
    else if (m_region == QLatin1String("both"))
        endpoints << QStringLiteral("na") << QStringLiteral("eu");
    else
        endpoints << QStringLiteral("na");

    const QString envBase = qEnvironmentVariable("MMOAM_TTC_API_BASE");
    const QString targetDir = m_addonDir + "/TamrielTradeCentre";
    for (const QString &endpoint : endpoints) {
        const QString targetPath = targetDir + QLatin1Char('/')
                                   + (endpoint == QLatin1String("eu") ? QStringLiteral("PriceTableEU.lua")
                                                                      : QStringLiteral("PriceTableNA.lua"));
        const QFileInfo targetInfo(targetPath);
        if (targetInfo.exists() && targetInfo.lastModified().isValid()) {
            const qint64 ageMs = targetInfo.lastModified().msecsTo(QDateTime::currentDateTime());
            if (ageMs < static_cast<qint64>(m_intervalSeconds) * 1000) {
                log(QStringLiteral("INFO"), tr("Price table for %1 is fresh; skipping the download.")
                                                .arg(endpoint.toUpper()));
                continue;
            }
        }
        QString base = envBase;
        if (base.isEmpty()) {
            base = endpoint == QLatin1String("eu") ? QStringLiteral("https://eu.tamrieltradecentre.com")
                                                   : QStringLiteral("https://us.tamrieltradecentre.com");
        }
        while (base.endsWith(QLatin1Char('/')))
            base.chop(1);
        const QUrl url(base + QStringLiteral("/download/PriceTable"));
        log(QStringLiteral("INFO"), tr("Downloading the TTC price table from %1.").arg(url.toString()));
        QString fetchError;
        const QByteArray zip = fetch(url, &fetchError);
        if (!fetchError.isEmpty()) {
            lastError = fetchError;
            log(QStringLiteral("ERROR"), fetchError);
            recordDownloadFailure();
            ok = false;
            continue;
        }
        QMap<QString, QByteArray> files;
        QString extractError;
        if (!extractPriceTables(zip, &files, &extractError)) {
            lastError = extractError;
            log(QStringLiteral("ERROR"), extractError);
            recordDownloadFailure();
            ok = false;
            continue;
        }
        bool wroteAll = true;
        for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
            QSaveFile file(targetDir + QLatin1Char('/') + it.key());
            file.setDirectWriteFallback(false);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
                || file.write(it.value()) != it.value().size() || !file.commit()) {
                const QString message = tr("Could not write %1.").arg(it.key());
                lastError = message;
                log(QStringLiteral("ERROR"), message);
                recordDownloadFailure();
                ok = false;
                wroteAll = false;
                break;
            }
            log(QStringLiteral("INFO"), tr("Installed %1.").arg(it.key()));
        }
        if (wroteAll)
            resetBackoff();
    }

    if (ok) {
        const QString message = tr("TTC price table updated.");
        log(QStringLiteral("INFO"), message);
        setStatusMessage(message);
    } else {
        setStatusMessage(tr("TTC update failed: %1").arg(lastError));
    }
    setBusy(false);
    return ok;
}

void TtcManager::enableService() {
    stopTimers();
    touchHeartbeat();
    const QStringList command = enableCommand();
    if (command.isEmpty()) {
        // The Scheduled Task needs the path of the executable, and it could
        // not be worked out, or the command is too long for schtasks. Say so
        // instead of pretending it worked.
        log(QStringLiteral("ERROR"), tr("Could not create the TTC background task, so the background service was not enabled."));
        setStatusMessage(tr("Could not create the TTC background task, so the background service was not enabled."));
        setServiceState(QStringLiteral("unknown"));
        applyMode(QStringLiteral("off"));
        return;
    }
    const int code = runCommand(command);
    if (code == 0 && startServiceNow()) {
        log(QStringLiteral("INFO"), tr("TTC background service enabled."));
        setServiceState(QStringLiteral("running"));
    } else {
        log(QStringLiteral("WARN"), tr("Could not enable the TTC background service."));
        setStatusMessage(tr("Could not enable the TTC background service."));
        setServiceState(code < 0 || code == 127 ? QStringLiteral("unknown") : QStringLiteral("off"));
    }
    applyMode(QStringLiteral("persistent"));
    startWatchdog();
}

void TtcManager::disableService() {
    const int code = runCommand(disableCommand());
    if (code == 0)
        log(QStringLiteral("INFO"), tr("TTC background service disabled."));
    else {
        log(QStringLiteral("WARN"), tr("Could not disable the TTC background service."));
        setStatusMessage(tr("Could not disable the TTC background service."));
    }
    stopTimers();
    applyMode(QStringLiteral("off"));
    setServiceState(QStringLiteral("off"));
}

void TtcManager::refreshServiceState() {
    if (usesScheduledTask()) {
        // The Scheduled Task's state is read from its listing, because
        // schtasks has no "is-active" equivalent.
        QString listing;
        const int code = runCommandCapturing(statusCommand(), &listing);
        if (code == kCommandFailedToStart)
            setServiceState(QStringLiteral("unknown"));
        else
            setServiceState(ttcservice::stateName(ttcservice::parseWindowsState(listing)));
        return;
    }
    const int code = runCommand(statusCommand());
    if (code < 0 || code == 127)
        setServiceState(QStringLiteral("unknown"));
    else
        setServiceState(code == 0 ? QStringLiteral("running") : QStringLiteral("off"));
}

void TtcManager::touchHeartbeat() {
    QDir().mkpath(m_stateDir);
    QFile file(heartbeatPath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        log(QStringLiteral("WARN"), tr("Could not write the TTC heartbeat file."));
        return;
    }
    file.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8() + '\n');
    file.close();
}

void TtcManager::checkAutoOff(qint64 nowMs) {
    if (m_autoOffHours <= 0)
        return;
    const QFileInfo info(heartbeatPath());
    if (!info.exists()) {
        log(QStringLiteral("WARN"), tr("The TTC heartbeat file is missing; leaving the service running."));
        return;
    }
    const qint64 mtimeMs = info.lastModified().toMSecsSinceEpoch();
    if (mtimeMs <= 0)
        return;
    const qint64 now = nowMs < 0 ? QDateTime::currentMSecsSinceEpoch() : nowMs;
    const qint64 threshold = static_cast<qint64>(m_autoOffHours) * 3600LL * 1000LL;
    if (now - mtimeMs <= threshold)
        return;
    log(QStringLiteral("INFO"), tr("TTC background service turned off after %1 hours without the game.").arg(m_autoOffHours));
    stopTimers();
    // The mode is saved before the service is stopped: on Windows the
    // Scheduled Task is deleted while this very process is its running
    // instance, and deleting it ends the process, so anything after the
    // delete would never run.
    applyMode(QStringLiteral("off"));
    setServiceState(QStringLiteral("off"));
    runCommand(disableCommand());
}

bool TtcManager::prepareHeadless() {
    // The settings are re-read here, so the service always follows the mode
    // the user saved last. Nothing in this path talks to systemd or to the
    // Windows task scheduler: the headless entry point works the same on
    // every platform.
    loadSettings();
    if (m_mode != QLatin1String("persistent")) {
        stopTimers();
        log(QStringLiteral("INFO"), tr("TTC service is not enabled in persistent mode."));
        return false;
    }
    startIntervalTimer();
    startWatchdog();
    log(QStringLiteral("INFO"), tr("TTC background service started."));
    return true;
}
