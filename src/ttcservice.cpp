#include "ttcservice.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace ttcservice {

namespace {
// schtasks refuses a task whose program path is longer than this.
constexpr int kMaxTaskPathLength = 262;
} // namespace

bool isWindows() {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

QString unitName() {
    return QStringLiteral("mmoam-ttc.service");
}

QString windowsTaskPath() {
    // A task name without a folder lives in the root of the user's own task
    // folder, so it needs no elevated prompt and never collides with another
    // user's task. (A folder would be written "folder\task".)
    return QStringLiteral("mmoam-ttc");
}

QString executablePath() {
    const QString path = QCoreApplication::applicationFilePath();
    if (path.isEmpty())
        return QString();
    return QDir::cleanPath(path);
}

QString windowsTaskCommand() {
    const QString exe = executablePath();
    if (exe.isEmpty())
        return QString();
    // The task runs the program, not a shell, so the path is quoted (it can
    // contain spaces) and the flag follows it.
    //
    // The quotes belong to the command itself, not to the argument list:
    // schtasks takes the whole "/TR" value as one argument, and the C
    // runtime rules that both schtasks and QProcess follow turn this value
    // into exactly "<exe>" --ttc-headless, quotes included. Do not drop
    // them, and do not add a second layer of quotes.
    return QStringLiteral("\"%1\" --ttc-headless").arg(exe);
}

QStringList unixEnableCommand() {
    return {QStringLiteral("systemctl"), QStringLiteral("--user"), QStringLiteral("enable"),
            QStringLiteral("--now"), unitName()};
}

QStringList unixDisableCommand() {
    return {QStringLiteral("systemctl"), QStringLiteral("--user"), QStringLiteral("disable"),
            QStringLiteral("--now"), unitName()};
}

QStringList unixStatusCommand() {
    return {QStringLiteral("systemctl"), QStringLiteral("--user"), QStringLiteral("is-active"), unitName()};
}

QStringList windowsEnableCommand() {
    const QString command = windowsTaskCommand();
    if (command.isEmpty())
        return QStringList();
    // schtasks refuses a task whose program path is longer than 262
    // characters. The app is not going to fit anywhere else, so the task is
    // not created and the caller says so.
    if (executablePath().size() > kMaxTaskPathLength)
        return QStringList();
    // /Create /TN <task> /TR "<command>" /SC ONLOGON /RL LIMITED /IT /F
    return {QStringLiteral("schtasks"), QStringLiteral("/Create"), QStringLiteral("/TN"),
            windowsTaskPath(), QStringLiteral("/TR"), command, QStringLiteral("/SC"),
            QStringLiteral("ONLOGON"), QStringLiteral("/RL"), QStringLiteral("LIMITED"),
            QStringLiteral("/IT"), QStringLiteral("/F")};
}

QStringList windowsRunCommand() {
    return {QStringLiteral("schtasks"), QStringLiteral("/Run"), QStringLiteral("/TN"),
            windowsTaskPath()};
}

QStringList windowsQueryCommand() {
    // /FO LIST gives one "Field: value" pair per line, which is far easier
    // to read than the table.
    return {QStringLiteral("schtasks"), QStringLiteral("/Query"), QStringLiteral("/TN"),
            windowsTaskPath(), QStringLiteral("/FO"), QStringLiteral("LIST"), QStringLiteral("/V")};
}

QStringList windowsDeleteCommand() {
    return {QStringLiteral("schtasks"), QStringLiteral("/Delete"), QStringLiteral("/TN"),
            windowsTaskPath(), QStringLiteral("/F")};
}

QString stateName(State state) {
    switch (state) {
    case State::Running:
        return QStringLiteral("running");
    case State::Off:
        return QStringLiteral("off");
    case State::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

namespace {

// The value of one "Field: value" line of a /FO LIST listing.
QString listingValue(const QString &listing, const QString &field) {
    const QStringList lines = listing.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue;
        if (line.left(colon).trimmed().compare(field, Qt::CaseInsensitive) == 0)
            return line.mid(colon + 1).trimmed();
    }
    return QString();
}

} // namespace

bool windowsListingHasNoTask(const QString &listing) {
    // schtasks reports a missing task with "ERROR: The system cannot find the
    // file specified." and a non-zero exit code. The text is matched loosely
    // because it is localized.
    if (listing.trimmed().isEmpty())
        return false;
    return listing.contains(QStringLiteral("cannot find"), Qt::CaseInsensitive)
           || listing.contains(QStringLiteral("not found"), Qt::CaseInsensitive);
}

State parseWindowsState(const QString &listing) {
    if (listing.trimmed().isEmpty())
        return State::Unknown;
    if (windowsListingHasNoTask(listing))
        return State::Off;

    // "Scheduled Task State:" is Enabled or Disabled; a disabled task never
    // runs, so it is off.
    const QString taskState = listingValue(listing, QStringLiteral("Scheduled Task State"));
    if (!taskState.isEmpty() && taskState.compare(QStringLiteral("Disabled"), Qt::CaseInsensitive) == 0)
        return State::Off;

    // "Status:" is the current state: Running while the updater works, and
    // Ready when the task exists but is not running.
    const QString status = listingValue(listing, QStringLiteral("Status"));
    if (status.compare(QStringLiteral("Running"), Qt::CaseInsensitive) == 0)
        return State::Running;
    if (!status.isEmpty())
        return State::Off;
    return State::Unknown;
}

} // namespace ttcservice
