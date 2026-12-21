#pragma once

#include <QFont>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class FilePicker;

// The app's state: where ESO keeps its add-ons, where backups go, and the
// first-launch gate. Everything is persisted atomically to settings.json.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString addonDir READ addonDir WRITE setAddonDir NOTIFY addonDirChanged)
    Q_PROPERTY(QString backupDir READ backupDir WRITE setBackupDir NOTIFY backupDirChanged)
    Q_PROPERTY(QString serverDir READ serverDir WRITE setServerDir NOTIFY serverDirChanged)
    Q_PROPERTY(bool setupComplete READ setupComplete NOTIFY setupCompleteChanged)
    Q_PROPERTY(QVariantList candidates READ candidates NOTIFY candidatesChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString savedVariablesDir READ savedVariablesDir NOTIFY addonDirChanged)
    // The path the game usually keeps its add-ons in, for the Help view.
    Q_PROPERTY(QString typicalEsoPath READ typicalEsoPath NOTIFY typicalEsoPathChanged)
    Q_PROPERTY(bool esoRunningCheckAvailable READ esoRunningCheckAvailable CONSTANT)
    Q_PROPERTY(bool ptsEnabled READ ptsEnabled WRITE setPtsEnabled NOTIFY ptsEnabledChanged)
    Q_PROPERTY(QString ptsCopyDefault READ ptsCopyDefault NOTIFY ptsDefaultsChanged)
    Q_PROPERTY(QString ptsSwitchDefault READ ptsSwitchDefault NOTIFY ptsDefaultsChanged)
    Q_PROPERTY(bool customThemeEnabled READ customThemeEnabled WRITE setCustomThemeEnabled NOTIFY customThemeEnabledChanged)
    Q_PROPERTY(QVariantMap customTheme READ customTheme NOTIFY customThemeChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontFamilyChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(QString fontUnit READ fontUnit WRITE setFontUnit NOTIFY fontUnitChanged)
    // The font the UI must use. QML binds the window's font to this, because
    // QGuiApplication::setFont() does not refresh already-created items.
    Q_PROPERTY(QFont appFont READ appFont NOTIFY appFontChanged)
    // The unmodified system font size, in the unit the user picked: what the
    // Font size spinner starts on, so it never shows a word.
    Q_PROPERTY(int defaultFontSize READ defaultFontSize NOTIFY defaultFontSizeChanged)
    Q_PROPERTY(QVariantMap collapsedSections READ collapsedSections NOTIFY collapsedSectionsChanged)

public:
    // Tests pass a temp config dir and a temp home, never the user's own.
    // documentsDir overrides the Documents known folder (Windows); leave it
    // empty to use the real one. forceWindows makes the detection use the
    // Windows rules on any platform, so the Windows layout can be tested
    // on Linux. forceUnix is its counterpart: it makes the detection use the
    // Unix rules, so the Steam/Proton layout can be tested on Windows.
    explicit Backend(const QString &configDir = {}, const QString &homeDir = {}, QObject *parent = nullptr,
                     const QString &documentsDir = {}, bool forceWindows = false, bool forceUnix = false);

    QString addonDir() const { return m_addonDir; }
    QString backupDir() const { return m_backupDir; }
    QString serverDir() const { return m_serverDir; }
    bool setupComplete() const { return m_setupComplete; }
    QVariantList candidates() const { return m_candidates; }
    QString statusMessage() const { return m_statusMessage; }
    QString savedVariablesDir() const;
    // The path the game usually keeps its add-ons in on this platform.
    QString typicalEsoPath() const;
    // Whether the app can tell whether the game is running. It can on Unix
    // (the /proc scan), but not on Windows, where the check always reports
    // "not running" and never blocks the user. The UI says so, instead of
    // implying a check it does not do.
    bool esoRunningCheckAvailable() const;
    bool ptsEnabled() const { return m_ptsEnabled; }
    QString ptsCopyDefault() const { return m_ptsCopyDefault; }
    QString ptsSwitchDefault() const { return m_ptsSwitchDefault; }
    bool customThemeEnabled() const { return m_customThemeEnabled; }
    QVariantMap customTheme() const { return m_customTheme.toVariantMap(); }
    QString fontFamily() const { return m_fontFamily; }
    int fontSize() const { return m_fontSize; }
    QString fontUnit() const { return m_fontUnit; }
    QFont appFont() const;
    int defaultFontSize() const;
    QVariantMap collapsedSections() const { return m_collapsedSections.toVariantMap(); }

    void setAddonDir(const QString &dir);
    void setBackupDir(const QString &dir);
    void setServerDir(const QString &dir);
    // Turning PTS on offers the one-time copy; turning it off falls back to
    // live so the app never keeps managing a folder the user hid.
    void setPtsEnabled(bool enabled);
    // Persist immediately so the toggle and palette survive without pressing Save.
    void setCustomThemeEnabled(bool enabled);
    // Font choices also persist immediately; 0 and "" mean the app default.
    void setFontFamily(const QString &family);
    void setFontSize(int size);
    void setFontUnit(const QString &unit);

    // The real portal picker in the app, a fake one in the tests.
    void setFilePicker(FilePicker *picker);

    Q_INVOKABLE QVariantList detectEsoDirs();
    Q_INVOKABLE void applyCandidate(int index);
    Q_INVOKABLE bool saveSettings(const QString &addonDir, const QString &backupDir,
                                  const QString &serverDirLabel);
    Q_INVOKABLE void browseAddonDir();
    Q_INVOKABLE void browseBackupDir();
    Q_INVOKABLE void openWebsite();
    // Opens an ESOUI detail page; other URLs are refused and reported.
    Q_INVOKABLE void openUrl(const QString &url);
    // User-facing server names: live is Live NA, liveeu is Live EU.
    Q_INVOKABLE QString serverLabel(const QString &dir) const;
    // The Help view copies read-only paths to the clipboard through the backend.
    Q_INVOKABLE void copyToClipboard(const QString &text);
    // Copies the current server profile into its sibling pts folder, once.
    Q_INVOKABLE bool copyToPts();
    Q_INVOKABLE void answerPtsCopy(bool copy, bool permanent);
    Q_INVOKABLE void answerPtsSwitch(bool switchToPts, bool permanent);
    Q_INVOKABLE void resetPtsChoice();
    Q_INVOKABLE void setCustomThemeColor(const QString &key, const QString &value);
    Q_INVOKABLE void resetCustomTheme();
    Q_INVOKABLE void resetFont();
    Q_INVOKABLE bool sectionCollapsed(const QString &id) const;
    Q_INVOKABLE void toggleSection(const QString &id);

signals:
    void addonDirChanged();
    void backupDirChanged();
    void serverDirChanged();
    void setupCompleteChanged();
    void candidatesChanged();
    void statusMessageChanged();
    void typicalEsoPathChanged();
    void ptsEnabledChanged();
    void ptsDefaultsChanged();
    void ptsCopyRequested();
    void ptsSwitchRequested();
    void customThemeEnabledChanged();
    void customThemeChanged();
    void fontFamilyChanged();
    void fontSizeChanged();
    void fontUnitChanged();
    void appFontChanged();
    void defaultFontSizeChanged();
    void collapsedSectionsChanged();

private:
    QString settingsPath() const;
    // Whether the detection uses the Windows rules: the real platform,
    // unless a test forces the other platform's rules.
    bool usesWindowsRules() const;
    void loadSettings();
    void setStatusMessage(const QString &message);
    // Writes the PTS defaults on their own so a dialog answer survives even
    // when the user never presses Save.
    void persistPtsDefaults();
    void persistCustomTheme();
    void persistFont();
    void persistCollapsedSections();
    // Recomputes the font the UI must use and tells QML about it.
    void refreshAppFont();
    bool switchToPtsFolder(bool quiet);
    void applyPtsSwitchRule();

    enum class PickTarget { None, Addons, Backup };

    QString m_configDir;
    QString m_homeDir;
    // The Documents known folder; empty means "ask the platform". On Windows
    // this is where ESO installs itself, so it must be the known folder and
    // not a guessed path: Documents can be redirected to OneDrive.
    QString m_documentsDir;
    // Forces the Windows detection rules; only the tests set this, so the
    // Windows layout can be checked on any platform.
    bool m_forceWindows = false;
    // Forces the Unix detection rules; the counterpart of m_forceWindows,
    // so the Steam/Proton layout can be checked on any platform.
    bool m_forceUnix = false;
    QString m_addonDir;
    QString m_backupDir;
    QString m_serverDir = QStringLiteral("live");
    bool m_setupComplete = false;
    bool m_ptsEnabled = false;
    QString m_ptsCopyDefault;
    QString m_ptsSwitchDefault;
    bool m_customThemeEnabled = false;
    QJsonObject m_customTheme;
    QString m_fontFamily;
    int m_fontSize = 0;
    QString m_fontUnit = QStringLiteral("pt");
    // The resolved font the UI uses; QML binds the window's font to it.
    QFont m_appFont;
    QJsonObject m_collapsedSections;
    QVariantList m_candidates;
    QString m_statusMessage;
    FilePicker *m_filePicker = nullptr;
    PickTarget m_pickTarget = PickTarget::None;
};
