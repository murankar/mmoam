#include "backend.h"

#include "filepicker.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>

namespace {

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

QByteArray contentOf(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// An explicit config dir lets the look harness show a configured window
// without touching the user's settings.
QString defaultConfigDir() {
    const QString fromEnv = qEnvironmentVariable("MMOAM_CONFIG_DIR");
    return fromEnv.isEmpty() ? QDir::homePath() + "/.config/mmoam" : fromEnv;
}

} // namespace

Backend::Backend(const QString &configDir, const QString &homeDir, QObject *parent)
    : QObject(parent),
      m_configDir(QDir::cleanPath(configDir.isEmpty() ? defaultConfigDir() : configDir)),
      m_homeDir(QDir::cleanPath(homeDir.isEmpty() ? QDir::homePath() : homeDir)) {
    loadSettings();
    // Found locations are offered in Settings; none is ever applied silently.
    detectEsoDirs();
}

QString Backend::settingsPath() const {
    return m_configDir + "/settings.json";
}

void Backend::loadSettings() {
    QFile file(settingsPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject settings = QJsonDocument::fromJson(file.readAll()).object();
    m_addonDir = settings.value("addonDir").toString();
    m_backupDir = settings.value("backupDir").toString();
    m_serverDir = settings.value("serverDir").toString();
    if (m_serverDir != "live" && m_serverDir != "liveeu")
        m_serverDir = "live";
    m_setupComplete = settings.value("setupComplete").toBool() && !m_addonDir.isEmpty() && !m_backupDir.isEmpty();
}

void Backend::setStatusMessage(const QString &message) {
    if (m_statusMessage != message) {
        m_statusMessage = message;
        emit statusMessageChanged();
    }
}

void Backend::setAddonDir(const QString &dir) {
    if (m_addonDir != dir) {
        m_addonDir = dir;
        emit addonDirChanged();
    }
}

void Backend::setBackupDir(const QString &dir) {
    if (m_backupDir != dir) {
        m_backupDir = dir;
        emit backupDirChanged();
    }
}

void Backend::setServerDir(const QString &dir) {
    if (m_serverDir != dir) {
        m_serverDir = dir;
        emit serverDirChanged();
    }
}

void Backend::setFilePicker(FilePicker *picker) {
    if (m_filePicker)
        m_filePicker->disconnect(this);
    m_filePicker = picker;
    if (!m_filePicker)
        return;
    connect(m_filePicker, &FilePicker::directorySelected, this, [this](const QUrl &url) {
        const QString path = QDir::cleanPath(url.toLocalFile());
        if (path.isEmpty())
            return;
        if (m_pickTarget == PickTarget::Backup)
            setBackupDir(path);
        else
            setAddonDir(path);
        m_pickTarget = PickTarget::None;
    });
    connect(m_filePicker, &FilePicker::failed, this, &Backend::setStatusMessage);
}

QVariantList Backend::detectEsoDirs() {
    QStringList steamapps;
    const QStringList roots{m_homeDir + "/.local/share/Steam/steamapps", m_homeDir + "/.steam/steam/steamapps",
                            m_homeDir + "/Steam/steamapps"};
    for (const QString &root : roots)
        if (QFileInfo(root).isDir())
            steamapps << root;

    QStringList libraries = steamapps;
    libraries << libraryFolders(steamapps);
    libraries.removeDuplicates();

    QStringList esoBases;
    // Proton uses "My Documents" on some prefixes and "Documents" on others;
    // look for both so either layout is found. The user-facing typical path in
    // Help shows the "Documents" form.
    for (const char *leaf : {"My Documents/Elder Scrolls Online", "Documents/Elder Scrolls Online"}) {
        const QString suffix = "/compatdata/306130/pfx/drive_c/users/steamuser/" + QString::fromLatin1(leaf);
        for (const QString &library : libraries)
            esoBases << library + suffix;
    }
    // A plain Wine install keeps its documents directly in the home folder.
    esoBases << m_homeDir + "/Documents/Elder Scrolls Online";

    QVariantList found;
    QSet<QString> seen;
    const QStringList servers{"live", "liveeu"};
    for (const QString &base : esoBases) {
        for (const QString &server : servers) {
            const QString addonDir = base + "/" + server + "/AddOns";
            if (!QFileInfo(addonDir).isDir() || seen.contains(addonDir))
                continue;
            seen.insert(addonDir);
            QVariantMap candidate;
            candidate.insert("label", serverLabel(server));
            candidate.insert("addonDir", QDir::toNativeSeparators(addonDir));
            candidate.insert("serverDir", server);
            found << candidate;
        }
    }

    m_candidates = found;
    emit candidatesChanged();
    return found;
}

void Backend::applyCandidate(int index) {
    if (index < 0 || index >= m_candidates.size()) {
        setStatusMessage(tr("No detected locations are available."));
        return;
    }
    const QVariantMap candidate = m_candidates.at(index).toMap();
    setAddonDir(candidate.value("addonDir").toString());
    setServerDir(candidate.value("serverDir").toString());
    setStatusMessage(tr("Detected location applied. Review and save."));
}

bool Backend::saveSettings(const QString &addonDir, const QString &backupDir, const QString &serverDirLabel) {
    const QFileInfo addon(addonDir);
    if (!addon.exists() || !addon.isDir()) {
        setStatusMessage(tr("Choose an existing AddOns folder."));
        return false;
    }
    const QDir dir(addonDir);
    // An empty folder can be chosen before ESO has created AddOns in it.
    if (dir.dirName().compare("AddOns", Qt::CaseInsensitive) != 0 && !dir.isEmpty()) {
        setStatusMessage(tr("Select an AddOns folder or an empty directory."));
        return false;
    }
    if (backupDir.trimmed().isEmpty()) {
        setStatusMessage(tr("Choose a backup folder."));
        return false;
    }
    if (serverDirLabel != "live" && serverDirLabel != "liveeu") {
        setStatusMessage(tr("Choose live or liveeu as the server folder."));
        return false;
    }
    if (!QDir().mkpath(backupDir) || !QFileInfo(backupDir).isDir()) {
        setStatusMessage(tr("Could not create the backup folder."));
        return false;
    }
    QDir().mkpath(m_configDir);

    // Read the current file first: the key-binding registry saves its own
    // overrides into the same settings.json, and those must survive a Save.
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    settings.insert("addonDir", QDir::cleanPath(addonDir));
    settings.insert("backupDir", QDir::cleanPath(backupDir));
    settings.insert("serverDir", serverDirLabel);
    settings.insert("setupComplete", true);

    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        || file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
        setStatusMessage(tr("Could not write the settings file."));
        return false;
    }

    setAddonDir(settings.value("addonDir").toString());
    setBackupDir(settings.value("backupDir").toString());
    setServerDir(serverDirLabel);
    m_setupComplete = true;
    emit setupCompleteChanged();
    setStatusMessage(tr("Settings saved."));
    return true;
}

void Backend::browseAddonDir() {
    if (!m_filePicker)
        return;
    m_pickTarget = PickTarget::Addons;
    const QString start = m_addonDir.isEmpty() ? m_homeDir : m_addonDir;
    m_filePicker->openDirectory(tr("ESO add-on folder"), QUrl::fromLocalFile(start));
}

void Backend::browseBackupDir() {
    if (!m_filePicker)
        return;
    m_pickTarget = PickTarget::Backup;
    const QString start = m_backupDir.isEmpty() ? m_homeDir : m_backupDir;
    m_filePicker->openDirectory(tr("Backup folder"), QUrl::fromLocalFile(start));
}

void Backend::openWebsite() {
    QDesktopServices::openUrl(QUrl("https://uritechlab.com"));
}

void Backend::openUrl(const QString &value) {
    const QUrl url(value);
    const QString host = url.host().toLower();
    if (!url.isValid() || url.scheme() != QStringLiteral("https")
        || (host != QStringLiteral("www.esoui.com") && host != QStringLiteral("esoui.com"))) {
        setStatusMessage(tr("That link is not an ESOUI page."));
        return;
    }
    QDesktopServices::openUrl(url);
}

QString Backend::savedVariablesDir() const {
    if (m_addonDir.isEmpty())
        return QString();
    // ESO keeps SavedVariables beside AddOns, directly inside the server dir.
    return QDir::cleanPath(m_addonDir + "/..") + "/SavedVariables";
}

QString Backend::serverLabel(const QString &dir) const {
    return dir == QLatin1String("liveeu") ? tr("Live EU") : tr("Live NA");
}

void Backend::copyToClipboard(const QString &text) {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}
