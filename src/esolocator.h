#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// Where Elder Scrolls Online may keep its add-on folders, per platform.
//
// The candidate computation is pure: it takes the platform, the home folder
// and the Documents folder and returns the ordered list of locations to look
// at, without touching the file system. That keeps it unit-testable on any
// platform (a fake Windows layout can be fed in on Linux) and keeps the
// per-platform rules in one place.
namespace esolocator {

// True on the native Windows build. The detection rules differ there: ESO
// installs into the Documents known folder instead of a Steam/Proton prefix.
bool isWindows();

// One place ESO may have put its add-ons.
struct Candidate {
    // The "Elder Scrolls Online" folder the server lives in.
    QString base;
    // The server folder name: "live", "liveeu" or "pts".
    QString server;
    // The AddOns folder inside the server folder.
    QString addonDir;
    // The SavedVariables folder beside AddOns, inside the server folder.
    QString savedVariablesDir;
};

// The server folders to look for, in the order they are offered. The PTS
// folder only counts while the user manages PTS.
QStringList servers(bool ptsEnabled);

// The "Elder Scrolls Online" folders to look for, in the order they are
// offered.
//
// On Windows (windows == true) the game installs into the Documents known
// folder, so the base is <documents>/Elder Scrolls Online. The documents
// folder must come from QStandardPaths::DocumentsLocation: Documents can be
// redirected to OneDrive, and only the known folder knows where it went.
// The Steam/Proton roots are not scanned on Windows.
//
// On Unix (windows == false) the game runs through Proton/Wine, so the bases
// are the Steam library roots (with their Proton prefixes) and a plain Wine
// install in the home folder. The documents folder is not used there.
QStringList candidateBases(bool windows, const QString &homeDir, const QString &documentsDir);

// The full ordered candidate list: every base, every server folder, in the
// same order the app has always offered them. Duplicates are removed, keeping
// the first occurrence.
QVector<Candidate> candidates(bool windows, const QString &homeDir, const QString &documentsDir,
                               bool ptsEnabled);

// The Steam library roots (the steamapps folders) that exist below the home
// folder, plus the ones named by their libraryfolders.vdf. Unix only; the
// Windows branch never looks at Steam.
QStringList steamLibraries(const QString &homeDir);

// The server folder of an AddOns folder: its parent. ESO keeps AddOns and
// SavedVariables side by side inside the server folder.
QString serverDirFor(const QString &addonDir);

// The SavedVariables folder of an AddOns folder: beside it, inside the
// server folder. Works on every platform, because it is relative to the
// AddOns folder the user picked.
QString savedVariablesDirFor(const QString &addonDir);

} // namespace esolocator
