#include "esolocator.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

namespace esolocator {

bool isWindows() {
#ifdef Q_OS_WIN
    return true;
#else
    return false;
#endif
}

namespace {

// Proton uses "My Documents" on some prefixes and "Documents" on others;
// look for both so either layout is found. The user-facing typical path in
// Help shows the "Documents" form.
const char *const kProtonLeaves[] = {"My Documents/Elder Scrolls Online", "Documents/Elder Scrolls Online"};

// Steam can keep its libraries on other disks; libraryfolders.vdf lists them
// as simple `"path"    "/mnt/games"` entries. A leading `\\` is a Windows
// separator the VDF escapes, so turn it into a slash.
QStringList libraryFolders(const QStringList &steamapps) {
    QStringList folders;
    for (const QString &root : steamapps) {
        QFile vdf(root + "/libraryfolders.vdf");
        if (!vdf.open(QIODevice::ReadOnly))
            continue;
        const QString text = QString::fromUtf8(vdf.readAll());
        static const QRegularExpression path("\"path\"\\s+\"([^\"]+)\"");
        for (auto it = path.globalMatch(text); it.hasNext();) {
            const QString folder = it.next().captured(1).replace("\\\\", "/");
            if (!folder.isEmpty())
                folders << folder + "/steamapps";
        }
    }
    return folders;
}

} // namespace

QStringList servers(bool ptsEnabled) {
    QStringList list{"live", "liveeu"};
    // The PTS folder is only offered while the user manages PTS.
    if (ptsEnabled)
        list << "pts";
    return list;
}

QStringList steamLibraries(const QString &homeDir) {
    QStringList steamapps;
    const QStringList roots{homeDir + "/.local/share/Steam/steamapps", homeDir + "/.steam/steam/steamapps",
                            homeDir + "/Steam/steamapps"};
    for (const QString &root : roots)
        if (QFileInfo(root).isDir())
            steamapps << root;

    QStringList libraries = steamapps;
    libraries << libraryFolders(steamapps);
    libraries.removeDuplicates();
    return libraries;
}

QStringList candidateBases(bool windows, const QString &homeDir, const QString &documentsDir) {
    QStringList bases;
    if (windows) {
        // The native Windows install puts ESO into the Documents known
        // folder. The caller passes that folder in, because Documents can be
        // redirected to OneDrive and only the known folder knows the new
        // location.
        if (!documentsDir.isEmpty())
            bases << QDir::cleanPath(documentsDir) + "/Elder Scrolls Online";
        return bases;
    }

    const QStringList libraries = steamLibraries(homeDir);
    for (const char *leaf : kProtonLeaves) {
        const QString suffix = "/compatdata/306130/pfx/drive_c/users/steamuser/" + QString::fromLatin1(leaf);
        for (const QString &library : libraries)
            bases << library + suffix;
    }
    // A plain Wine install keeps its documents directly in the home folder.
    bases << homeDir + "/Documents/Elder Scrolls Online";
    return bases;
}

QVector<Candidate> candidates(bool windows, const QString &homeDir, const QString &documentsDir,
                               bool ptsEnabled) {
    QVector<Candidate> result;
    const QStringList bases = candidateBases(windows, homeDir, documentsDir);
    const QStringList serverList = servers(ptsEnabled);
    QSet<QString> seen;
    for (const QString &base : bases) {
        for (const QString &server : serverList) {
            const QString serverDir = base + "/" + server;
            const QString addonDir = serverDir + "/AddOns";
            if (seen.contains(addonDir))
                continue;
            seen.insert(addonDir);
            result.append(Candidate{base, server, addonDir, savedVariablesDirFor(addonDir)});
        }
    }
    return result;
}

QString serverDirFor(const QString &addonDir) {
    if (addonDir.isEmpty())
        return QString();
    return QDir::cleanPath(addonDir + "/..");
}

QString savedVariablesDirFor(const QString &addonDir) {
    const QString server = serverDirFor(addonDir);
    if (server.isEmpty())
        return QString();
    return server + "/SavedVariables";
}

} // namespace esolocator
