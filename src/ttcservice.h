#pragma once

#include <QString>
#include <QStringList>

// The persistent TTC background service, per platform.
//
// On Unix the service is a systemd user unit (mmoam-ttc.service) that is
// enabled and started with "systemctl --user". Windows has no systemd, so
// the same job is done with a Scheduled Task created through schtasks.exe:
// one per-user task that runs "<exe>" --ttc-headless at logon.
//
// The command lines are built by pure functions, so the Windows ones can be
// checked on any platform (they are what the Scheduled Task runs), and the
// Unix ones stay byte-for-byte what they always were.
namespace ttcservice {

// True on the native Windows build.
bool isWindows();

// The name of the systemd user unit on Unix ("mmoam-ttc.service").
QString unitName();

// The name of the Scheduled Task on Windows. A name without a folder lives
// in the root of the user's own task folder, so it never needs an elevated
// prompt and never collides with another user's task. (schtasks writes a
// folder as "folder\task".)
QString windowsTaskPath();

// The absolute path of the running executable, which is what the Scheduled
// Task has to run. Empty when it cannot be determined.
QString executablePath();

// The command line that runs the app headless, as the Scheduled Task stores
// it: the quoted executable path followed by --ttc-headless.
QString windowsTaskCommand();

// The Unix command lines. These are exactly the ones the app has always
// used, byte for byte.
QStringList unixEnableCommand();
QStringList unixDisableCommand();
QStringList unixStatusCommand();

// The Windows command lines, as schtasks.exe expects them.
//
//   schtasks /Create /TN mmoam-ttc /TR "<exe> --ttc-headless" /SC ONLOGON
//            /RL LIMITED /IT /F
//   schtasks /Run   /TN mmoam-ttc
//   schtasks /Query /TN mmoam-ttc /FO LIST /V
//   schtasks /Delete /TN mmoam-ttc /F
//
// /SC ONLOGON starts the task when the user logs on, /RL LIMITED runs it with
// the user's own (non-administrator) rights, /IT keeps it in the user's
// session (the headless updater needs the user's own files), and /F
// overwrites an existing task instead of failing.
QStringList windowsEnableCommand();
QStringList windowsRunCommand();
QStringList windowsQueryCommand();
QStringList windowsDeleteCommand();

// What the service currently does. "running", "off" or "unknown".
enum class State {
    Running,
    Off,
    Unknown,
};

// The state as a short string, for the settings and the UI.
QString stateName(State state);

// Reads the state out of a "schtasks /Query /FO LIST /V" listing. The
// listing is localized, so only the English field names are matched; an
// unknown listing is "unknown", never a guess.
//
// A task that exists but is not running is "off" (it is enabled and will
// start at the next logon), a task that is running is "running", a task
// that is disabled is "off", and a listing that names no task at all is
// "off" too (nothing is scheduled).
State parseWindowsState(const QString &listing);

// True when the listing says the task does not exist (schtasks prints
// "ERROR: The system cannot find the file specified." and exits non-zero).
bool windowsListingHasNoTask(const QString &listing);

} // namespace ttcservice
