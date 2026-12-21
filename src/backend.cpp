#include "backend.h"

#include "appfont.h"
#include "backup.h"
#include "esolocator.h"
#include "filepicker.h"

#include <QClipboard>
#include <QColor>
#include <QDesktopServices>
#include <QDir>
#include <QEventLoopLocker>
#include <QGuiApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

namespace {

QByteArray contentOf(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Custom palette values are stored as #rrggbb, matching colors.toml.
QString normalizedColor(const QString &value) {
    static const QRegularExpression hex("^#[0-9a-fA-F]{6}$");
    const QString trimmed = value.trimmed();
    if (!hex.match(trimmed).hasMatch())
        return QString();
    const QColor color(trimmed);
    return color.isValid() ? color.name() : QString();
}

// Font size 0 means the app default; positive sizes stay within 6..72.
int normalizedFontSize(int size) {
    return size > 0 ? qBound(6, size, 72) : 0;
}

QString normalizedFontUnit(const QString &unit) {
    return unit == QLatin1String("px") ? QStringLiteral("px") : QStringLiteral("pt");
}

QJsonObject sanitizedCustomTheme(const QJsonObject &raw) {
    QJsonObject clean;
    for (auto it = raw.begin(); it != raw.end(); ++it) {
        const QString color = normalizedColor(it.value().toString());
        if (!it.key().isEmpty() && !color.isEmpty())
            clean.insert(it.key(), color);
    }
    return clean;
}

// An explicit config dir lets the look harness show a configured window
// without touching the user's settings.
QString defaultConfigDir() {
    const QString fromEnv = qEnvironmentVariable("MMOAM_CONFIG_DIR");
    return fromEnv.isEmpty() ? QDir::homePath() + "/.config/mmoam" : fromEnv;
}

} // namespace

Backend::Backend(const QString &configDir, const QString &homeDir, QObject *parent, const QString &documentsDir,
                 bool forceWindows, bool forceUnix)
    : QObject(parent),
      m_configDir(QDir::cleanPath(configDir.isEmpty() ? defaultConfigDir() : configDir)),
      m_homeDir(QDir::cleanPath(homeDir.isEmpty() ? QDir::homePath() : homeDir)),
      m_documentsDir(QDir::cleanPath(documentsDir)),
      m_forceWindows(forceWindows),
      m_forceUnix(forceUnix) {
    loadSettings();
    // The font the UI starts with, so QML can bind to it right away.
    m_appFont = appfont::resolve(m_fontFamily, m_fontSize, m_fontUnit);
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
    m_ptsEnabled = settings.value("ptsEnabled").toBool();
    m_customThemeEnabled = settings.value("customThemeEnabled").toBool();
    m_customTheme = sanitizedCustomTheme(settings.value("customTheme").toObject());
    m_fontFamily = settings.value("fontFamily").toString();
    m_fontSize = normalizedFontSize(settings.value("fontSize").toInt());
    m_fontUnit = normalizedFontUnit(settings.value("fontUnit").toString());
    m_collapsedSections = settings.value("collapsedSections").toObject();
    const QString copyDefault = settings.value("ptsCopyDefault").toString();
    m_ptsCopyDefault = (copyDefault == "copy" || copyDefault == "skip") ? copyDefault : QString();
    const QString switchDefault = settings.value("ptsSwitchDefault").toString();
    m_ptsSwitchDefault = (switchDefault == "switch" || switchDefault == "stay") ? switchDefault : QString();
    m_serverDir = settings.value("serverDir").toString();
    if (m_serverDir != "live" && m_serverDir != "liveeu" && !(m_ptsEnabled && m_serverDir == "pts"))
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

void Backend::setPtsEnabled(bool enabled) {
    if (m_ptsEnabled == enabled)
        return;
    m_ptsEnabled = enabled;
    emit ptsEnabledChanged();
    if (enabled) {
        // The pts folder only becomes a candidate once PTS is on.
        detectEsoDirs();
        if (m_ptsCopyDefault == "copy") {
            if (copyToPts())
                applyPtsSwitchRule();
        } else if (m_ptsCopyDefault.isEmpty()) {
            emit ptsCopyRequested();
        }
        return;
    }
    // Turning PTS off must not leave the app managing a hidden folder.
    const QString server = backup::serverDirFromAddonDir(m_addonDir);
    if (!m_addonDir.isEmpty() && QFileInfo(server).fileName() == QLatin1String("pts")) {
        const QString liveAddons = QFileInfo(server).absolutePath() + QStringLiteral("/live/AddOns");
        if (QFileInfo(liveAddons).isDir())
            setAddonDir(liveAddons);
    }
    if (m_serverDir == QLatin1String("pts"))
        setServerDir(QStringLiteral("live"));
    detectEsoDirs();
}

void Backend::setCustomThemeEnabled(bool enabled) {
    if (m_customThemeEnabled == enabled)
        return;
    m_customThemeEnabled = enabled;
    persistCustomTheme();
    emit customThemeEnabledChanged();
}

void Backend::setCustomThemeColor(const QString &key, const QString &value) {
    const QString color = normalizedColor(value);
    QJsonObject updated = m_customTheme;
    if (color.isEmpty()) {
        if (!updated.contains(key))
            return;
        updated.remove(key);
    } else {
        if (updated.value(key).toString() == color)
            return;
        updated.insert(key, color);
    }
    m_customTheme = updated;
    persistCustomTheme();
    emit customThemeChanged();
}

void Backend::resetCustomTheme() {
    if (m_customTheme.isEmpty())
        return;
    m_customTheme = QJsonObject();
    persistCustomTheme();
    emit customThemeChanged();
}

void Backend::persistCustomTheme() {
    QDir().mkpath(m_configDir);
    // Merge, exactly like saveSettings: the other keys must survive.
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    settings.insert("customThemeEnabled", m_customThemeEnabled);
    settings.insert("customTheme", m_customTheme);

    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    if (file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) < 0) {
        file.cancelWriting();
        return;
    }
    file.commit();
}

QFont Backend::appFont() const {
    return m_appFont;
}

int Backend::defaultFontSize() const {
    return appfont::defaultSize(m_fontUnit);
}

void Backend::setFontFamily(const QString &family) {
    if (m_fontFamily == family)
        return;
    m_fontFamily = family;
    persistFont();
    emit fontFamilyChanged();
    refreshAppFont();
}

void Backend::setFontSize(int size) {
    const int clamped = normalizedFontSize(size);
    if (m_fontSize == clamped)
        return;
    m_fontSize = clamped;
    persistFont();
    emit fontSizeChanged();
    refreshAppFont();
}

void Backend::setFontUnit(const QString &unit) {
    const QString normalized = normalizedFontUnit(unit);
    if (m_fontUnit == normalized)
        return;
    m_fontUnit = normalized;
    persistFont();
    emit fontUnitChanged();
    refreshAppFont();
}

void Backend::resetFont() {
    const bool familyChanged = !m_fontFamily.isEmpty();
    const bool sizeChanged = m_fontSize != 0;
    const bool unitChanged = m_fontUnit != QLatin1String("pt");
    if (!familyChanged && !sizeChanged && !unitChanged)
        return;
    m_fontFamily.clear();
    m_fontSize = 0;
    m_fontUnit = QStringLiteral("pt");
    persistFont();
    if (familyChanged)
        emit fontFamilyChanged();
    if (sizeChanged)
        emit fontSizeChanged();
    if (unitChanged)
        emit fontUnitChanged();
    refreshAppFont();
}

void Backend::refreshAppFont() {
    // The font the UI must use: the system default with the user's choices
    // on top. QML binds the window's font to it, because
    // QGuiApplication::setFont() does not refresh the items that already
    // resolved their inherited font.
    const QFont font = appfont::resolve(m_fontFamily, m_fontSize, m_fontUnit);
    if (m_appFont == font)
        return;
    m_appFont = font;
    emit appFontChanged();
}

void Backend::persistFont() {
    QDir().mkpath(m_configDir);
    // Merge, exactly like saveSettings: the other keys must survive.
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    settings.insert("fontFamily", m_fontFamily);
    settings.insert("fontSize", m_fontSize);
    settings.insert("fontUnit", m_fontUnit);

    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    if (file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) < 0) {
        file.cancelWriting();
        return;
    }
    file.commit();
}

void Backend::persistPtsDefaults() {
    QDir().mkpath(m_configDir);
    // Merge, exactly like saveSettings: the other keys must survive.
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    settings.insert("ptsCopyDefault", m_ptsCopyDefault);
    settings.insert("ptsSwitchDefault", m_ptsSwitchDefault);

    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    if (file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) < 0) {
        file.cancelWriting();
        return;
    }
    file.commit();
}

bool Backend::sectionCollapsed(const QString &id) const {
    return m_collapsedSections.value(id).toBool(false);
}

void Backend::toggleSection(const QString &id) {
    if (id.isEmpty())
        return;
    if (sectionCollapsed(id))
        m_collapsedSections.remove(id);
    else
        m_collapsedSections.insert(id, true);
    persistCollapsedSections();
    emit collapsedSectionsChanged();
}

void Backend::persistCollapsedSections() {
    QDir().mkpath(m_configDir);
    // Merge, exactly like saveSettings: the other keys must survive.
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    settings.insert("collapsedSections", m_collapsedSections);

    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    if (file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) < 0) {
        file.cancelWriting();
        return;
    }
    file.commit();
}

bool Backend::switchToPtsFolder(bool quiet) {
    const QString server = backup::serverDirFromAddonDir(m_addonDir);
    const QString ptsAddons = m_addonDir.isEmpty()
                                  ? QString()
                                  : QFileInfo(server).absolutePath() + QStringLiteral("/pts/AddOns");
    if (ptsAddons.isEmpty() || !QFileInfo(ptsAddons).isDir()) {
        if (!quiet)
            setStatusMessage(tr("No PTS folder was found."));
        return false;
    }
    setAddonDir(ptsAddons);
    setServerDir(QStringLiteral("pts"));
    return true;
}

void Backend::applyPtsSwitchRule() {
    if (m_ptsSwitchDefault == "switch")
        switchToPtsFolder(true);
    else if (m_ptsSwitchDefault.isEmpty())
        emit ptsSwitchRequested();
}

bool Backend::copyToPts() {
    if (m_addonDir.isEmpty()) {
        setStatusMessage(tr("Choose an ESO add-on folder in Settings first."));
        return false;
    }
    const QString server = backup::serverDirFromAddonDir(m_addonDir);
    if (QFileInfo(server).fileName() == QLatin1String("pts")) {
        setStatusMessage(tr("You are already using the PTS folder."));
        return false;
    }
    const QString target = QFileInfo(server).absolutePath() + QStringLiteral("/pts");
    QString token;
    bool copied = false;
    {
        // A copy can take a while; the window must not quit mid-job.
        QEventLoopLocker locker;
        copied = backup::copyServerProfile(server, target, &token);
    }
    if (!copied) {
        if (token == QLatin1String("source"))
            setStatusMessage(tr("There was nothing to copy from the current server folder."));
        else if (token == QLatin1String("exists"))
            setStatusMessage(tr("The PTS folder already has add-ons. Nothing was copied."));
        else
            setStatusMessage(tr("Could not copy add-ons to PTS. Nothing was changed."));
        return false;
    }
    setStatusMessage(tr("Copied add-ons and SavedVariables to PTS."));
    detectEsoDirs();
    return true;
}

void Backend::answerPtsCopy(bool copy, bool permanent) {
    if (permanent) {
        m_ptsCopyDefault = copy ? QStringLiteral("copy") : QStringLiteral("skip");
        persistPtsDefaults();
        emit ptsDefaultsChanged();
    }
    if (copy && copyToPts())
        applyPtsSwitchRule();
}

void Backend::answerPtsSwitch(bool switchToPts, bool permanent) {
    if (permanent) {
        m_ptsSwitchDefault = switchToPts ? QStringLiteral("switch") : QStringLiteral("stay");
        persistPtsDefaults();
        emit ptsDefaultsChanged();
    }
    if (switchToPts)
        switchToPtsFolder(false);
}

void Backend::resetPtsChoice() {
    m_ptsCopyDefault.clear();
    m_ptsSwitchDefault.clear();
    persistPtsDefaults();
    emit ptsDefaultsChanged();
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

bool Backend::usesWindowsRules() const {
    // The real platform decides, unless a test forces the other platform's
    // rules: forceUnix wins over forceWindows, so a test always knows which
    // layout it is looking at.
    if (m_forceUnix)
        return false;
    return m_forceWindows || esolocator::isWindows();
}

QVariantList Backend::detectEsoDirs() {
    // Windows and Unix keep their add-ons in different places: the native
    // Windows install lives in the Documents known folder, the Unix one runs
    // through Proton/Wine. The known folder is asked for by name, because
    // Documents can be redirected to OneDrive.
    QString documentsDir = m_documentsDir;
    const bool windows = usesWindowsRules();
    if (documentsDir.isEmpty() && windows)
        documentsDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);

    const QVector<esolocator::Candidate> list =
        esolocator::candidates(windows, m_homeDir, documentsDir, m_ptsEnabled);

    QVariantList found;
    for (const esolocator::Candidate &candidate : list) {
        if (!QFileInfo(candidate.addonDir).isDir())
            continue;
        QVariantMap entry;
        entry.insert("label", serverLabel(candidate.server));
        entry.insert("addonDir", QDir::toNativeSeparators(candidate.addonDir));
        entry.insert("serverDir", candidate.server);
        found << entry;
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
    if (serverDirLabel == "pts" && !m_ptsEnabled) {
        setStatusMessage(tr("Enable PTS before choosing the PTS server folder."));
        return false;
    }
    if (serverDirLabel != "live" && serverDirLabel != "liveeu" && serverDirLabel != "pts") {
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
    settings.insert("ptsEnabled", m_ptsEnabled);
    settings.insert("customThemeEnabled", m_customThemeEnabled);
    settings.insert("customTheme", m_customTheme);
    settings.insert("fontFamily", m_fontFamily);
    settings.insert("fontSize", m_fontSize);
    settings.insert("fontUnit", m_fontUnit);
    settings.insert("collapsedSections", m_collapsedSections);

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
    // The server dir is the parent of the AddOns folder, whatever platform
    // the add-ons live on.
    return QDir::toNativeSeparators(esolocator::savedVariablesDirFor(m_addonDir));
}

QString Backend::typicalEsoPath() const {
    const bool windows = usesWindowsRules();
    if (windows) {
        QString documents = m_documentsDir;
        if (documents.isEmpty())
            documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        if (documents.isEmpty())
            return QString();
        return QDir::toNativeSeparators(QDir::cleanPath(documents) + "/Elder Scrolls Online") + "/";
    }
    return QStringLiteral("~/.steam/steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/"
                           "Documents/Elder Scrolls Online/");
}

QString Backend::serverLabel(const QString &dir) const {
    if (dir == QLatin1String("pts"))
        return tr("PTS");
    return dir == QLatin1String("liveeu") ? tr("Live EU") : tr("Live NA");
}

bool Backend::esoRunningCheckAvailable() const {
    // The check reads /proc, which only exists on Unix. On Windows it always
    // reports "not running", so it never blocks the user.
#ifdef Q_OS_UNIX
    return true;
#else
    return false;
#endif
}

void Backend::copyToClipboard(const QString &text) {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}
