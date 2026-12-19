#include "dependencyresolver.h"

#include "addonindex.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace dependencies {
namespace {

QString key(const QString &name) {
    return name.trimmed().toCaseFolded();
}

QStringList splitTokens(const QString &version) {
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

const AddonInfo *findIn(const QList<AddonInfo> &list, const QString &name) {
    const QString wanted = key(name);
    // A folder match is stronger than a title match: ESO's DependsOn almost
    // always names the folder, while titles change between translations.
    for (const AddonInfo &addon : list)
        if (key(addon.folder) == wanted)
            return &addon;
    for (const AddonInfo &addon : list)
        if (key(addon.name) == wanted)
            return &addon;
    return nullptr;
}

struct CatalogMatch {
    QString uid;
    QString name;
    QString author;
    QString version;
};

CatalogMatch findCatalog(const AddonIndex *index, const QString &name) {
    CatalogMatch result;
    if (!index)
        return result;
    const QString wanted = key(name);
    const QVariantList addons = index->addons();
    // Prefer UIDir (the folder the dependency is installed into).
    for (const QVariant &entry : addons) {
        const QVariantMap addon = entry.toMap();
        for (const QVariant &dir : addon.value("dirs").toList())
            if (key(dir.toString()) == wanted) {
                result.uid = addon.value("uid").toString();
                result.name = addon.value("name").toString();
                result.author = addon.value("author").toString();
                result.version = addon.value("version").toString();
                return result;
            }
    }
    for (const QVariant &entry : addons) {
        const QVariantMap addon = entry.toMap();
        if (key(addon.value("name").toString()) == wanted) {
            result.uid = addon.value("uid").toString();
            result.name = addon.value("name").toString();
            result.author = addon.value("author").toString();
            result.version = addon.value("version").toString();
            return result;
        }
    }
    return result;
}

struct Accumulated {
    Dependency dep;
    QString state;
    QStringList checks; // Every constraint, including those from nested add-ons.
};

int severity(const QString &state) {
    if (state == QStringLiteral("missing")) return 4;
    if (state == QStringLiteral("outdated")) return 3;
    if (state == QStringLiteral("unresolved")) return 2;
    return 1; // satisfied
}

struct Step {
    QString entry;
    QString requiredBy;
    int depth = 0;
};

} // namespace

QString catalogUidFor(const AddonIndex *index, const QString &name) {
    return findCatalog(index, name).uid;
}

QVariantMap Dependency::toMap() const {
    QVariantMap map;
    map.insert(QStringLiteral("name"), name);
    map.insert(QStringLiteral("entry"), entry);
    map.insert(QStringLiteral("requiredBy"), requiredByLabel());
    map.insert(QStringLiteral("requiredByList"), requiredBy);
    map.insert(QStringLiteral("state"), state);
    map.insert(QStringLiteral("uid"), uid);
    map.insert(QStringLiteral("author"), author);
    map.insert(QStringLiteral("version"), version);
    map.insert(QStringLiteral("installedVersion"), installedVersion);
    return map;
}

QString Dependency::requiredByLabel() const {
    return requiredBy.join(QStringLiteral(", "));
}

AddonInfo fromManifest(const Manifest &manifest, const QString &uid) {
    AddonInfo info;
    info.folder = manifest.folder;
    info.name = manifest.title.isEmpty() ? manifest.folder : manifest.title;
    info.author = manifest.author;
    info.version = manifest.version;
    info.uid = uid;
    info.dependsOn = manifest.dependsOn;
    return info;
}

AddonInfo fromMap(const QVariantMap &map) {
    AddonInfo info;
    info.folder = map.value(QStringLiteral("folder")).toString();
    info.name = map.value(QStringLiteral("name")).toString();
    if (info.name.isEmpty())
        info.name = map.value(QStringLiteral("title")).toString();
    info.author = map.value(QStringLiteral("author")).toString();
    info.version = map.value(QStringLiteral("version")).toString();
    info.uid = map.value(QStringLiteral("uid")).toString();
    info.dependsOn = map.value(QStringLiteral("dependsOn")).toStringList();
    return info;
}

QList<Dependency> resolve(const QList<AddonInfo> &candidates, const QList<AddonInfo> &available,
                          const AddonIndex *index) {
    QList<Accumulated> found;
    QHash<QString, int> at;
    QSet<QString> visited;
    QList<Step> queue;
    for (const AddonInfo &addon : candidates)
        for (const QString &entry : addon.dependsOn)
            queue << Step{entry, addon.name.isEmpty() ? addon.folder : addon.name, 0};

    int processed = 0;
    while (!queue.isEmpty() && processed++ < 512) {
        const Step step = queue.takeFirst();
        const QString name = manifest::dependencyName(step.entry);
        if (name.isEmpty())
            continue;
        const QString nameKey = key(name);
        const bool firstVisit = !visited.contains(nameKey);
        visited.insert(nameKey);

        const AddonInfo *match = findIn(available, name);
        const CatalogMatch catalog = findCatalog(index, name);

        int slot = at.value(nameKey, -1);
        if (slot < 0) {
            slot = found.size();
            at.insert(nameKey, slot);
            Accumulated accumulated;
            accumulated.dep.name = name;
            accumulated.dep.entry = step.entry;
            accumulated.dep.uid = catalog.uid;
            accumulated.dep.author = catalog.author;
            accumulated.dep.version = catalog.version;
            found << accumulated;
        }
        Accumulated &item = found[slot];
        if (!item.dep.requiredBy.contains(step.requiredBy))
            item.dep.requiredBy << step.requiredBy;
        if (!item.checks.contains(step.entry))
            item.checks << step.entry;

        QString state;
        if (!match) {
            state = catalog.uid.isEmpty() ? QStringLiteral("unresolved") : QStringLiteral("missing");
        } else {
            state = manifest::satisfies(match->version, step.entry) ? QStringLiteral("satisfied")
                                                                    : QStringLiteral("outdated");
            item.dep.installedVersion = match->version;
            if (item.dep.author.isEmpty() && !match->author.isEmpty())
                item.dep.author = match->author;
            if (catalog.uid.isEmpty() && !match->uid.isEmpty())
                item.dep.uid = match->uid;
            // Dependencies of dependencies: the installed or staged add-on is
            // walked once, so a cycle can never grow the queue forever.
            if (firstVisit && step.depth < 16)
                for (const QString &child : match->dependsOn)
                    queue << Step{child, name, step.depth + 1};
        }
        if (severity(state) > severity(item.state))
            item.state = state;
    }

    // A later encounter may have added a stricter constraint than the first
    // one, so decide satisfied/outdated from all constraints we collected.
    QList<Dependency> out;
    for (Accumulated &item : found) {
        if (item.state != QStringLiteral("missing") && item.state != QStringLiteral("unresolved")) {
            const AddonInfo *match = findIn(available, item.dep.name);
            if (!match) {
                item.state = item.dep.uid.isEmpty() ? QStringLiteral("unresolved") : QStringLiteral("missing");
            } else {
                bool ok = true;
                // Every requester's constraint has to hold.
                for (const QString &check : item.checks)
                    if (!manifest::satisfies(match->version, check))
                        ok = false;
                item.dep.installedVersion = match->version;
                item.state = ok ? QStringLiteral("satisfied") : QStringLiteral("outdated");
            }
        }
        item.dep.state = item.state;
        out << item.dep;
    }
    return out;
}

QList<Dependency> missingFor(const AddonInfo &addon, const QList<AddonInfo> &installed, const AddonIndex *index) {
    QList<Dependency> result;
    // An unresolved name also leaves the add-on broken, and the Installed
    // view offers an action that explains why no catalog entry was found.
    for (const Dependency &dep : resolve({addon}, installed, index))
        if (dep.state != QStringLiteral("satisfied"))
            result << dep;
    return result;
}

} // namespace dependencies

namespace manifest {

bool versionAtLeast(const QString &version, const QString &required) {
    const QStringList left = dependencies::splitTokens(normalizeVersion(version));
    const QStringList right = dependencies::splitTokens(normalizeVersion(required));
    const int count = qMin(left.size(), right.size());
    for (int i = 0; i < count; ++i) {
        const bool aNum = left.at(i).at(0).isDigit();
        const bool bNum = right.at(i).at(0).isDigit();
        int compare = 0;
        if (aNum && bNum)
            compare = left.at(i).toULongLong() > right.at(i).toULongLong() ? 1
                      : left.at(i).toULongLong() < right.at(i).toULongLong() ? -1 : 0;
        else if (aNum != bNum)
            compare = aNum ? -1 : 1; // "2.0a" is newer than "2.0".
        else
            compare = left.at(i).compare(right.at(i), Qt::CaseInsensitive);
        if (compare != 0)
            return compare > 0;
    }
    return left.size() >= right.size();
}

bool satisfies(const QString &version, const QString &entry) {
    const QString value = entry.trimmed();
    const int at = value.indexOf(QRegularExpression(QStringLiteral("[<>=~]")));
    if (at < 0)
        return true; // A bare name only requires the add-on to be present.
    const QString op = value.mid(at).trimmed();
    const QString required = op.mid(op.indexOf(QRegularExpression(QStringLiteral("[0-9A-Za-z]")))).trimmed();
    if (required.isEmpty())
        return true;
    const bool equal = sameVersion(version, required);
    if (op.startsWith(QStringLiteral(">=")) || op.startsWith(QStringLiteral("~")))
        return equal || versionAtLeast(version, required);
    if (op.startsWith(QStringLiteral("<=")))
        return equal || !versionAtLeast(version, required);
    if (op.startsWith(QStringLiteral("==")) || op.startsWith(QStringLiteral("=")))
        return equal;
    if (op.startsWith(QStringLiteral(">")))
        return !equal && versionAtLeast(version, required);
    if (op.startsWith(QStringLiteral("<")))
        return !equal && !versionAtLeast(version, required);
    return true;
}

} // namespace manifest

DependencyResolver::DependencyResolver(AddonIndex *index, QObject *parent) : QObject(parent), m_index(index) {}

int DependencyResolver::missingCount() const {
    int count = 0;
    for (const QVariant &entry : m_dependencies) {
        const QString state = entry.toMap().value(QStringLiteral("state")).toString();
        if (state == QStringLiteral("missing") || state == QStringLiteral("outdated"))
            ++count;
    }
    return count;
}

QList<dependencies::Dependency> DependencyResolver::resolveTyped(const QList<dependencies::AddonInfo> &candidates,
                                                                  const QList<dependencies::AddonInfo> &available) {
    const QList<dependencies::Dependency> result = dependencies::resolve(candidates, available, m_index);
    QVariantList maps;
    for (const dependencies::Dependency &dep : result)
        maps << dep.toMap();
    if (m_dependencies != maps) {
        m_dependencies = maps;
        emit dependenciesChanged();
    }
    return result;
}

QVariantList DependencyResolver::resolve(const QVariantList &candidates, const QVariantList &available) {
    QList<dependencies::AddonInfo> candidateInfos, availableInfos;
    for (const QVariant &entry : candidates)
        candidateInfos << dependencies::fromMap(entry.toMap());
    for (const QVariant &entry : available)
        availableInfos << dependencies::fromMap(entry.toMap());
    resolveTyped(candidateInfos, availableInfos);
    return m_dependencies;
}
