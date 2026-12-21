#pragma once

#include <QLoggingCategory>
#include <QString>

// A small logging system for root-cause analysis: every qCInfo/qCWarning/
// qCCritical call lands in one rotating file, so a user can paste it.
//
// Not a logging framework — no sinks, no filters, no async queue. Just a
// message handler plus the handful of categories the app uses.

namespace logging {

// Categories. Use them with qCInfo/qCWarning/qCCritical, e.g.
//   qCWarning(mmoam::ttc) << "download failed";
Q_DECLARE_LOGGING_CATEGORY(app)
Q_DECLARE_LOGGING_CATEGORY(addons)
Q_DECLARE_LOGGING_CATEGORY(installer)
Q_DECLARE_LOGGING_CATEGORY(backup)
Q_DECLARE_LOGGING_CATEGORY(http)
Q_DECLARE_LOGGING_CATEGORY(ttc)
Q_DECLARE_LOGGING_CATEGORY(ui)

// Where the app keeps its state (and therefore its logs).
//
// Resolution order:
//   1. $MMOAM_STATE_DIR, when set.
//   2. Portable mode: the executable's own directory, when a file named
//      `portable` sits next to the executable (the planned Windows portable
//      build).
//   3. The platform default: ~/.local/state/mmoam on Linux/macOS,
//      %LOCALAPPDATA%/mmoam on Windows.
QString stateDir();

// The directory the logs are written to. Same rules as stateDir(); kept as a
// separate name so callers that mean "the log directory" read clearly.
QString logDir();

// Where the app keeps its cache (the catalog index, the categories, the
// per-add-on details and the downloaded zips).
//
// Resolution order:
//   1. $MMOAM_CACHE_DIR, when set.
//   2. QStandardPaths::CacheLocation, which is
//      ~/.cache/mmoam on Linux/macOS and %LOCALAPPDATA%/mmoam/cache on
//      Windows.
//
// The env override exists for the Windows portable build: Qt resolves
// CacheLocation from the LocalAppData known folder on Windows and never
// looks at XDG_CACHE_HOME there, so without an override the portable app
// would still write its cache into the user's profile.
QString cacheDir();

// The main log file: <logDir()>/mmoam.log
QString logFilePath();

// Installs the message handler and writes the startup header. Call it as
// early as possible — before anything else logs.
//
// The handler is safe to call from any thread. It never logs itself, so it
// cannot recurse.
void install();

// Formats one log line, without the trailing newline:
//   2026-12-20 14:31:02.123 [WARN] mmoam.ttc: message
//
// Exposed for the tests.
QString formatLine(const QString &timestamp, const QString &level, const QString &category,
                    const QString &message);

// The same, but with the timestamp filled in from the current time.
QString formatLine(const QString &level, const QString &category, const QString &message);

// True when debug-level messages are enabled (MMOAM_DEBUG=1).
bool debugEnabled();

// Sets the directory the handler writes to. Only used by the tests; an empty
// path restores the resolved default.
void setLogDirOverride(const QString &dir);

// Removes the handler and restores Qt's default one. Only used by the tests,
// so a later test does not write into a deleted temp dir.
void uninstall();

} // namespace logging
