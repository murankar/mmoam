#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include "manifest.h"

class AddonIndex;

// Dependency information is only available after an add-on's archive has been
// unpacked: mmoui's filedetails rarely carry DependsOn, but every ESO add-on
// ships a manifest. The resolver works on the manifests that were extracted
// into staging, so no add-on is moved into AddOns before its dependencies are
// known. It also works on installed manifests, which is how the Installed view
// finds add-ons whose dependencies are missing.
namespace dependencies {

struct AddonInfo {
    QString folder;
    QString name;
    QString author;
    QString version;
    QString uid;
    QStringList dependsOn;
};

struct Dependency {
    QString name;             // Name without the version constraint.
    QString entry;            // As written in DependsOn, e.g. "LibStub >=1.0".
    QStringList requiredBy;   // Add-ons that need it.
    QString state;            // satisfied, missing, outdated or unresolved.
    QString uid;              // Catalog UID to install, when one was found.
    QString author;
    QString version;          // Version offered by the catalog.
    QString installedVersion;

    QVariantMap toMap() const;
    QString requiredByLabel() const;
};

AddonInfo fromManifest(const Manifest &manifest, const QString &uid = {});
AddonInfo fromMap(const QVariantMap &map);

// `candidates` are the add-ons about to be installed; `available` is what will
// be on disk afterwards (installed add-ons plus the staged ones). Cycles are
// cut by a visited set and a depth cap. OptionalDependsOn is never passed in.
QList<Dependency> resolve(const QList<AddonInfo> &candidates, const QList<AddonInfo> &available,
                          const AddonIndex *index);

// The catalog UID for a dependency name, preferring a UIDir match over UIName;
// empty when the index is null/empty or the name is unknown.
QString catalogUidFor(const AddonIndex *index, const QString &name);

QList<Dependency> missingFor(const AddonInfo &addon, const QList<AddonInfo> &installed, const AddonIndex *index);

} // namespace dependencies

// The QObject wrapper gives QML and the tests a property-driven view of the
// same resolution the installer performs.
class DependencyResolver : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList dependencies READ dependencies NOTIFY dependenciesChanged)
    Q_PROPERTY(int missingCount READ missingCount NOTIFY dependenciesChanged)

public:
    explicit DependencyResolver(AddonIndex *index, QObject *parent = nullptr);

    QVariantList dependencies() const { return m_dependencies; }
    int missingCount() const;

    Q_INVOKABLE QVariantList resolve(const QVariantList &candidates, const QVariantList &available);
    QList<dependencies::Dependency> resolveTyped(const QList<dependencies::AddonInfo> &candidates,
                                                 const QList<dependencies::AddonInfo> &available);
    void setIndex(AddonIndex *index) { m_index = index; }

signals:
    void dependenciesChanged();

private:
    AddonIndex *m_index = nullptr;
    QVariantList m_dependencies;
};

// Reused by the version checks in the resolver and the installed model.
namespace manifest {
bool versionAtLeast(const QString &version, const QString &required);
bool satisfies(const QString &version, const QString &entry);
} // namespace manifest
