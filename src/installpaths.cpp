#include "installpaths.h"

#include <QDir>

namespace installpaths {

bool isWindows() {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

namespace {

// The device names Windows reserves. A file called "NUL" or "CON.txt" cannot
// be created there, so an add-on carrying such a folder is refused instead
// of failing halfway through the unpack.
bool isReservedDeviceName(const QString &name) {
    // The name without its extension: "CON.txt" is reserved too.
    const int dot = name.indexOf(QLatin1Char('.'));
    const QString base = (dot < 0 ? name : name.left(dot)).toUpper();
    static const QStringList reserved{QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"),
                                      QStringLiteral("NUL")};
    if (reserved.contains(base))
        return true;
    // COM1-COM9 and LPT1-LPT9 are reserved as well; COM0 and LPT0 are not.
    static const QStringList prefixes{QStringLiteral("COM"), QStringLiteral("LPT")};
    for (const QString &prefix : prefixes) {
        if (!base.startsWith(prefix))
            continue;
        const QString digit = base.mid(prefix.size());
        if (digit.size() == 1 && digit.at(0).isDigit() && digit != QStringLiteral("0"))
            return true;
    }
    return false;
}

// The characters Windows refuses in a file name. The backslash and the
// colon are already refused by the shared rules.
bool hasForbiddenWindowsChar(const QString &name) {
    for (const QChar c : name) {
        if (c.unicode() < 0x20)
            return true;
        if (c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char('"')
            || c == QLatin1Char('|') || c == QLatin1Char('?') || c == QLatin1Char('*')
            || c == QLatin1Char('\\') || c == QLatin1Char(':'))
            return true;
    }
    return false;
}

// One path component of an archive entry, checked against the Windows rules.
bool isSafeWindowsComponent(const QString &part) {
    if (part.isEmpty())
        return false;
    if (hasForbiddenWindowsChar(part))
        return false;
    // Windows drops trailing spaces and periods, so the name that lands on
    // disk would not be the name the add-on asks for.
    if (part.endsWith(QLatin1Char(' ')) || part.endsWith(QLatin1Char('.')))
        return false;
    if (isReservedDeviceName(part))
        return false;
    return true;
}

} // namespace

bool isSafeArchivePath(bool windows, const QString &raw) {
    if (raw.isEmpty() || raw.contains(QChar(0)) || raw.startsWith(QLatin1Char('/')) || raw.contains(QLatin1Char('\\'))
        || raw.contains(QLatin1Char(':')))
        return false;
    const QString clean = QDir::cleanPath(raw);
    if (clean == QStringLiteral("..") || clean.startsWith(QStringLiteral("../")) || clean.startsWith(QLatin1Char('/')))
        return false;
    const QStringList parts = raw.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts)
        if (part == QStringLiteral(".."))
            return false;
    if (windows) {
        for (const QString &part : parts)
            if (!isSafeWindowsComponent(part))
                return false;
    }
    return true;
}

bool isSafeWindowsName(const QString &name) {
    return isSafeWindowsComponent(name);
}

bool isSafeFileComponent(const QString &name) {
    if (name.isEmpty() || name == QStringLiteral(".") || name == QStringLiteral("..")
        || name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))
        || name.contains(QChar(0)))
        return false;
    return !isWindows() || isSafeWindowsComponent(name);
}

} // namespace installpaths
