#pragma once

#include <QString>
#include <QStringList>

// The path rules the installer follows when it unpacks an add-on archive.
//
// The rules are pure functions that take the platform as an argument, so the
// Windows ones can be checked on any platform (the same trick the ESO path
// detection uses). The Unix rules are unchanged.
namespace installpaths {

// True on the native Windows build.
bool isWindows();

// Whether an archive entry's path may be written to disk.
//
// The Unix rules are the ones the installer has always used: no empty path,
// no NUL, no absolute path, no backslash, no drive letter and no ".."
// anywhere.
//
// The Windows rules add the ones the file system itself enforces: no
// character that Windows forbids in a file name ("<", ">", "\"", "|", "?", "*"
// and the control characters), no name that Windows reserves for a device
// (CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without an extension) and no
// name that ends in a space or a period, because Windows silently drops
// those and the file would land under a different name than the one the
// add-on expects.
//
// A rejected path is refused as a whole: the archive is not unpacked.
bool isSafeArchivePath(bool windows, const QString &raw);

// Whether a single path component (one folder or file name) may be used on
// Windows. Same rules as isSafeArchivePath() for one name.
bool isSafeWindowsName(const QString &name);

// Whether a value is safe as a single file or folder name on this platform.
// Rejects empty, ".", "..", path separators, NUL and (on Windows) any name
// the file system refuses. Used for cache keys and backup manifests.
bool isSafeFileComponent(const QString &name);

} // namespace installpaths
