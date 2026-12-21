#include "logging.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QOperatingSystemVersion>
#include <QStandardPaths>
#include <QSysInfo>

#include <cstdio>

#ifdef Q_OS_WIN
#include <io.h>
#define MMOAM_ISATTY _isatty
#define MMOAM_FILENO _fileno
#else
#include <unistd.h>
#define MMOAM_ISATTY isatty
#define MMOAM_FILENO fileno
#endif

namespace logging {

Q_LOGGING_CATEGORY(app, "mmoam.app")
Q_LOGGING_CATEGORY(addons, "mmoam.addons")
Q_LOGGING_CATEGORY(installer, "mmoam.installer")
Q_LOGGING_CATEGORY(backup, "mmoam.backup")
Q_LOGGING_CATEGORY(http, "mmoam.http")
Q_LOGGING_CATEGORY(ttc, "mmoam.ttc")
Q_LOGGING_CATEGORY(ui, "mmoam.ui")

namespace {

// Rotate at 1 MB and keep two old generations: mmoam.log.1, mmoam.log.2.
constexpr qint64 kMaxLogBytes = 1024 * 1024;
constexpr int kKeptRotations = 2;

QMutex g_mutex;
QString g_logDirOverride;
bool g_debug = false;
bool g_stderrIsTerminal = false;
bool g_headerWritten = false;

// The portable marker: a file named `portable` next to the executable.
constexpr const char *kPortableMarker = "portable";

QString platformStateDir() {
#ifdef Q_OS_WIN
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    if (!local.isEmpty())
        return QDir::cleanPath(local + "/mmoam");
    return QDir::cleanPath(QDir::homePath() + "/AppData/Local/mmoam");
#else
    return QDir::cleanPath(QDir::homePath() + "/.local/state/mmoam");
#endif
}

QString portableStateDir() {
    // applicationDirPath() needs a QCoreApplication; without one there is no
    // executable directory to look in, so portable mode simply does not apply.
    if (!QCoreApplication::instance())
        return QString();
    const QString exeDir = QCoreApplication::applicationDirPath();
    if (exeDir.isEmpty())
        return QString();
    if (!QFileInfo::exists(QDir(exeDir).filePath(kPortableMarker)))
        return QString();
    return QDir::cleanPath(exeDir);
}

} // namespace

QString stateDir() {
    // 1. The env override always wins.
    const QString fromEnv = qEnvironmentVariable("MMOAM_STATE_DIR");
    if (!fromEnv.isEmpty())
        return QDir::cleanPath(fromEnv);

    // 2. Portable mode: the executable's own directory.
    const QString portable = portableStateDir();
    if (!portable.isEmpty())
        return portable;

    // 3. The platform default.
    return platformStateDir();
}

// The mutex guards the file access and the shared globals below. The
// directory itself is resolved outside the lock, so nothing here may be
// called while the lock is already held.
namespace {
QString logDirUnlocked() {
    if (!g_logDirOverride.isEmpty())
        return g_logDirOverride;
    return stateDir();
}
} // namespace

QString logDir() {
    QMutexLocker locker(&g_mutex);
    const QString dir = logDirUnlocked();
    locker.unlock();
    return dir;
}

QString cacheDir() {
    const QString fromEnv = qEnvironmentVariable("MMOAM_CACHE_DIR");
    if (!fromEnv.isEmpty())
        return QDir::cleanPath(fromEnv);
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
}

QString logFilePath() {
    return QDir(logDir()).filePath(QStringLiteral("mmoam.log"));
}

void setLogDirOverride(const QString &dir) {
    QMutexLocker locker(&g_mutex);
    g_logDirOverride = dir.isEmpty() ? QString() : QDir::cleanPath(dir);
}

bool debugEnabled() {
    QMutexLocker locker(&g_mutex);
    const bool enabled = g_debug;
    locker.unlock();
    return enabled;
}

QString formatLine(const QString &timestamp, const QString &level, const QString &category,
                    const QString &message) {
    return QStringLiteral("%1 [%2] %3: %4").arg(timestamp, level, category, message);
}

QString formatLine(const QString &level, const QString &category, const QString &message) {
    return formatLine(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                       level, category, message);
}

namespace {

QString levelName(QtMsgType type) {
    switch (type) {
    case QtDebugMsg:
        return QStringLiteral("DEBUG");
    case QtInfoMsg:
        return QStringLiteral("INFO");
    case QtWarningMsg:
        return QStringLiteral("WARN");
    case QtCriticalMsg:
        return QStringLiteral("CRIT");
    case QtFatalMsg:
        return QStringLiteral("FATAL");
    }
    return QStringLiteral("INFO");
}

// Shifts mmoam.log -> mmoam.log.1 -> mmoam.log.2 and drops the oldest.
void rotateIfNeeded(const QString &path) {
    const QFileInfo info(path);
    if (!info.exists() || info.size() < kMaxLogBytes)
        return;

    // The oldest generation goes away first.
    QFile::remove(QStringLiteral("%1.%2").arg(path).arg(kKeptRotations));
    for (int i = kKeptRotations - 1; i >= 1; --i) {
        const QString from = QStringLiteral("%1.%2").arg(path).arg(i);
        const QString to = QStringLiteral("%1.%2").arg(path).arg(i + 1);
        if (!QFile::exists(from))
            continue;
        QFile::remove(to);
        QFile::rename(from, to);
    }
    QFile::remove(path + QStringLiteral(".1"));
    QFile::rename(path, path + QStringLiteral(".1"));
}

// Appends one line to the log file. The caller holds the mutex.
void writeLineLocked(const QString &line) {
    const QString dir = logDirUnlocked();
    if (dir.isEmpty())
        return;
    if (!QDir().mkpath(dir))
        return;

    const QString path = QDir(dir).filePath(QStringLiteral("mmoam.log"));
    rotateIfNeeded(path);

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    file.write(line.toUtf8());
    file.write("\n");
    file.close();
}

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message) {
    // The handler may be called from any thread, so the file access is
    // serialized by the mutex. Never log from here: that would recurse.
    QMutexLocker locker(&g_mutex);

    // Debug is opt-in; everything else is always written.
    if (type == QtDebugMsg && !g_debug)
        return;

    const QString category = context.category ? QString::fromLatin1(context.category)
                                              : QStringLiteral("default");
    const QString line = formatLine(levelName(type), category, message);

    writeLineLocked(line);

    if (g_stderrIsTerminal) {
        const QByteArray utf8 = line.toUtf8();
        std::fwrite(utf8.constData(), 1, size_t(utf8.size()), stderr);
        std::fwrite("\n", 1, 1, stderr);
        std::fflush(stderr);
    }
}

void writeHeader() {
    QMutexLocker locker(&g_mutex);

    QString version = QStringLiteral("unknown");
    if (QCoreApplication::instance())
        version = QCoreApplication::applicationVersion();
    if (version.isEmpty())
        version = QStringLiteral("unknown");

    const QString header = QStringLiteral("mmoam %1 | Qt %2 | %3 %4 | %5")
                               .arg(version,
                                    QString::fromLatin1(qVersion()),
                                    QSysInfo::prettyProductName(),
                                    QSysInfo::productVersion(),
                                    QSysInfo::currentCpuArchitecture());
    writeLineLocked(formatLine(QStringLiteral("INFO"), QStringLiteral("mmoam.app"), header));
}

} // namespace

void install() {
    {
        QMutexLocker locker(&g_mutex);
        if (g_headerWritten)
            return;
        g_headerWritten = true;

        const QByteArray debugEnv = qgetenv("MMOAM_DEBUG");
        g_debug = debugEnv == "1";

        g_stderrIsTerminal = MMOAM_ISATTY(MMOAM_FILENO(stderr)) != 0;

        QDir().mkpath(logDirUnlocked());

        qInstallMessageHandler(messageHandler);
    }

    // The header identifies the environment a pasted log came from.
    writeHeader();
}

void uninstall() {
    QMutexLocker locker(&g_mutex);
    qInstallMessageHandler(nullptr);
    g_headerWritten = false;
    g_stderrIsTerminal = false;
}

} // namespace logging
