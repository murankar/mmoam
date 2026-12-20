#include "manifest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace manifest {
namespace {

void appendUnique(QStringList &into, const QString &name) {
    const QString part = name.trimmed();
    if (!part.isEmpty() && !into.contains(part, Qt::CaseInsensitive))
        into << part;
}

QStringList commaList(const QString &value, QStringList &into) {
    for (const QString &part : value.split(QLatin1Char(','), Qt::SkipEmptyParts))
        appendUnique(into, part);
    return into;
}

// ESO dependency directives accept commas and/or whitespace between entries.
// Keep a version constraint (with optional spaces around it) attached to the
// name it belongs to, and preserve the legacy two-word display name case.
bool identifierLike(const QString &word) {
    for (int i = 1; i < word.size(); ++i) {
        const QChar c = word.at(i);
        if (c.isUpper() || c.isDigit() || c == QLatin1Char('-') || c == QLatin1Char('_'))
            return true;
    }
    return false;
}

bool separateWords(const QStringList &words) {
    if (words.size() != 2)
        return true;
    if (words.first().compare(words.last(), Qt::CaseInsensitive) == 0)
        return true;
    return identifierLike(words.first()) || identifierLike(words.last());
}

bool bareOperator(const QString &word) {
    for (const QChar c : word)
        if (c != QLatin1Char('<') && c != QLatin1Char('>') && c != QLatin1Char('=')
            && c != QLatin1Char('~'))
            return false;
    return !word.isEmpty();
}

QStringList dependencyList(const QString &value, QStringList &into) {
    static const QRegularExpression whitespace(QStringLiteral("\\s+"));
    static const QRegularExpression constraint(QStringLiteral("[<>=~]"));
    for (const QString &rawChunk : value.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString chunk = rawChunk.trimmed();
        if (chunk.isEmpty())
            continue;
        const QStringList words = chunk.split(whitespace, Qt::SkipEmptyParts);
        if (words.isEmpty())
            continue;
        int constraintAt = -1;
        int operatorInWord = -1;
        for (int i = 0; i < words.size(); ++i) {
            const int at = words.at(i).indexOf(constraint);
            if (at >= 0) {
                constraintAt = i;
                operatorInWord = at;
                break;
            }
        }
        if (constraintAt < 0) {
            if (!separateWords(words)) {
                appendUnique(into, words.join(QLatin1Char(' ')));
            } else {
                for (const QString &word : words)
                    appendUnique(into, word);
            }
            continue;
        }
        QStringList entries;
        if (operatorInWord == 0) {
            int end = constraintAt;
            if (bareOperator(words.at(constraintAt)) && constraintAt + 1 < words.size())
                ++end;
            entries << words.mid(0, end + 1).join(QLatin1Char(' '));
            for (int i = end + 1; i < words.size(); ++i)
                entries << words.at(i);
        } else {
            for (int i = 0; i < constraintAt; ++i)
                entries << words.at(i);
            entries << words.at(constraintAt);
            for (int i = constraintAt + 1; i < words.size(); ++i)
                entries << words.at(i);
        }
        for (const QString &entry : entries)
            appendUnique(into, entry);
    }
    return into;
}

void setFirst(QString &field, const QString &value) {
    if (field.isEmpty() && !value.isEmpty())
        field = value;
}

// Split on runs of non-alphanumerics. Digit runs stay numeric so leading
// zeroes do not make two equal releases look different.
QStringList tokens(const QString &version) {
    QStringList out;
    QString current;
    bool digits = false;
    auto flush = [&] {
        if (!current.isEmpty())
            out << (digits ? QString::number(current.toULongLong()) : current);
        current.clear();
    };
    for (const QChar c : version) {
        if (c.isLetterOrNumber()) {
            const bool isDigit = c.isDigit();
            if (!current.isEmpty() && isDigit != digits)
                flush();
            digits = isDigit;
            current += c;
        } else {
            flush();
        }
    }
    flush();
    return out;
}

} // namespace

Manifest parse(const QString &path, const QString &folder) {
    Manifest result;
    result.folder = folder;
    result.manifestPath = path;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return result;

    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        QString line = raw.trimmed();
        if (!line.startsWith(QStringLiteral("##")))
            continue;
        line = line.mid(2).trimmed();
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon < 0)
            continue; // Malformed line: ignore it and keep what parses.
        const QString key = line.left(colon).trimmed();
        const QString value = line.mid(colon + 1).trimmed();
        if (key.isEmpty() || value.isEmpty())
            continue;

        if (key.compare(QStringLiteral("Title"), Qt::CaseInsensitive) == 0) {
            setFirst(result.title, value);
            result.valid = true;
        } else if (key.compare(QStringLiteral("Author"), Qt::CaseInsensitive) == 0) {
            setFirst(result.author, value);
            result.valid = true;
        } else if (key.compare(QStringLiteral("Version"), Qt::CaseInsensitive) == 0) {
            setFirst(result.version, value);
            result.valid = true;
        } else if (key.compare(QStringLiteral("APIVersion"), Qt::CaseInsensitive) == 0) {
            setFirst(result.apiVersion, value);
            result.valid = true;
        } else if (key.compare(QStringLiteral("AddOnVersion"), Qt::CaseInsensitive) == 0) {
            bool ok = false;
            const int number = value.toInt(&ok);
            if (ok) result.addonVersion = number;
            result.valid = true;
        } else if (key.compare(QStringLiteral("IsLibrary"), Qt::CaseInsensitive) == 0) {
            const QString lower = value.toLower();
            result.isLibrary = lower == QStringLiteral("true") || lower == QStringLiteral("1");
            result.valid = true;
        } else if (key.compare(QStringLiteral("DependsOn"), Qt::CaseInsensitive) == 0) {
            dependencyList(value, result.dependsOn);
            result.valid = true;
        } else if (key.compare(QStringLiteral("PCDependsOn"), Qt::CaseInsensitive) == 0) {
            // Newer ESO manifests split dependencies by platform; this app is
            // PC-only, so PC entries behave like the legacy DependsOn list.
            dependencyList(value, result.dependsOn);
            result.valid = true;
        } else if (key.compare(QStringLiteral("OptionalDependsOn"), Qt::CaseInsensitive) == 0) {
            dependencyList(value, result.optionalDependsOn);
            result.valid = true;
        } else if (key.compare(QStringLiteral("SavedVariables"), Qt::CaseInsensitive) == 0) {
            commaList(value, result.savedVariables);
            result.valid = true;
        } else if (key.compare(QStringLiteral("SavedVariablesPerCharacter"), Qt::CaseInsensitive) == 0) {
            commaList(value, result.savedVariablesPerCharacter);
            result.valid = true;
        } else if (key.compare(QStringLiteral("LoadBefore"), Qt::CaseInsensitive) == 0) {
            dependencyList(value, result.loadBefore);
            result.valid = true;
        } else if (key.compare(QStringLiteral("LoadAfter"), Qt::CaseInsensitive) == 0) {
            dependencyList(value, result.loadAfter);
            result.valid = true;
        } else if (key.compare(QStringLiteral("LoadDependency"), Qt::CaseInsensitive) == 0) {
            dependencyList(value, result.loadDependency);
            result.valid = true;
        } else if (key.compare(QStringLiteral("Description"), Qt::CaseInsensitive) == 0) {
            setFirst(result.description, value);
            result.valid = true;
        } else if (key.compare(QStringLiteral("Donation"), Qt::CaseInsensitive) == 0) {
            setFirst(result.donation, value);
            result.valid = true;
        } else if (key.compare(QStringLiteral("Website"), Qt::CaseInsensitive) == 0) {
            setFirst(result.website, value);
            result.valid = true;
        }
    }
    return result;
}

namespace {

// The .txt manifest is canonical, then .addon; the .xml fallback covers older
// add-ons whose manifest is XML, while many add-ons ship a UI layout file
// named <folder>.xml beside their real <folder>.addon.
Manifest scanFolder(const QFileInfo &info) {
    const QString name = info.fileName();
    Manifest entry;
    entry.folder = name;
    bool parsedAny = false;
    for (const QString &suffix : {QStringLiteral(".txt"), QStringLiteral(".addon"), QStringLiteral(".xml")}) {
        const QString candidate = info.absoluteFilePath() + QLatin1Char('/') + name + suffix;
        if (!QFileInfo::exists(candidate))
            continue;
        const Manifest parsed = parse(candidate, name);
        if (!parsedAny) {
            entry = parsed;
            parsedAny = true;
        }
        if (parsed.valid) {
            entry = parsed;
            break;
        }
    }
    return entry;
}

} // namespace

QList<Manifest> scan(const QString &addonDir) {
    QList<Manifest> found;
    if (addonDir.isEmpty())
        return found;
    QDir dir(addonDir);
    if (!dir.isReadable())
        return found;

    const QFileInfoList folders = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &info : folders) {
        const QString name = info.fileName();
        if (name.startsWith(QLatin1Char('.')))
            continue; // Dot dirs, .mmoam-stage-* and .mmoam-old-* are ours.
        found << scanFolder(info);
    }
    return found;
}

QList<Manifest> scanBundledLibraries(const QString &addonDir) {
    QList<Manifest> found;
    if (addonDir.isEmpty())
        return found;
    QDir dir(addonDir);
    if (!dir.isReadable())
        return found;

    const QFileInfoList folders = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QSet<QString> topNames;
    QList<QPair<QString, int>> pending;
    for (const QFileInfo &info : folders) {
        if (info.fileName().startsWith(QLatin1Char('.')))
            continue;
        topNames.insert(info.fileName().toCaseFolded());
        pending << qMakePair(info.absoluteFilePath(), 0);
    }

    // Two levels cover <addon>/<lib>/<lib>.<suffix> and
    // <addon>/libs/<lib>/<lib>.<suffix>. The cap keeps a huge AddOns tree from
    // turning every refresh into an unbounded walk.
    constexpr int kMaxFolders = 512;
    int visited = 0;
    while (!pending.isEmpty() && visited < kMaxFolders) {
        const QPair<QString, int> current = pending.takeFirst();
        if (current.second >= 2)
            continue;
        const QFileInfoList children = QDir(current.first).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &child : children) {
            if (visited >= kMaxFolders)
                break;
            ++visited;
            const QString name = child.fileName();
            if (name.startsWith(QLatin1Char('.')))
                continue;
            if (topNames.contains(name.toCaseFolded()))
                continue;
            const Manifest entry = scanFolder(child);
            if (!entry.manifestPath.isEmpty())
                found << entry;
            if (current.second + 1 < 2)
                pending << qMakePair(child.absoluteFilePath(), current.second + 1);
        }
    }
    return found;
}

QString normalizeVersion(const QString &version) {
    return version.trimmed().simplified();
}

bool sameVersion(const QString &installed, const QString &available) {
    const QString a = normalizeVersion(installed);
    const QString b = normalizeVersion(available);
    if (a.compare(b, Qt::CaseInsensitive) == 0)
        return true;
    const QStringList left = tokens(a);
    const QStringList right = tokens(b);
    if (left.size() == right.size()) {
        bool match = true;
        for (int i = 0; i < left.size(); ++i) {
            const bool numeric = left.at(i).at(0).isDigit();
            if (numeric != right.at(i).at(0).isDigit()) {
                match = false;
                break;
            }
            const bool equal = numeric ? left.at(i).toULongLong() == right.at(i).toULongLong()
                                       : left.at(i).compare(right.at(i), Qt::CaseInsensitive) == 0;
            if (!equal) {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    // Final fallback: ignore pure-alphabetic scheme markers ("r", "v", "b")
    // so "1.0.47" matches "1.0 r47" and "0.79" matches "v0.79".
    auto withoutMarkers = [](const QStringList &list) {
        QStringList out;
        for (const QString &token : list)
            if (!token.isEmpty() && token.at(0).isDigit())
                out << token;
        return out;
    };
    const QStringList filteredLeft = withoutMarkers(left);
    const QStringList filteredRight = withoutMarkers(right);
    if (filteredLeft.isEmpty() || filteredLeft.size() != filteredRight.size())
        return false;
    for (int i = 0; i < filteredLeft.size(); ++i)
        if (filteredLeft.at(i).toULongLong() != filteredRight.at(i).toULongLong())
            return false;
    return true;
}

QString dependencyName(const QString &entry) {
    static const QRegularExpression constraint(QStringLiteral("\\s*[<>=~].*$"));
    const int at = entry.indexOf(constraint);
    return (at < 0 ? entry : entry.left(at)).trimmed();
}

} // namespace manifest
