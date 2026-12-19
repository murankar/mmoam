#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>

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

public:
    // Tests pass a temp config dir and a temp home, never the user's own.
    explicit Backend(const QString &configDir = {}, const QString &homeDir = {}, QObject *parent = nullptr);

    QString addonDir() const { return m_addonDir; }
    QString backupDir() const { return m_backupDir; }
    QString serverDir() const { return m_serverDir; }
    bool setupComplete() const { return m_setupComplete; }
    QVariantList candidates() const { return m_candidates; }
    QString statusMessage() const { return m_statusMessage; }
    QString savedVariablesDir() const;

    void setAddonDir(const QString &dir);
    void setBackupDir(const QString &dir);
    void setServerDir(const QString &dir);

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

signals:
    void addonDirChanged();
    void backupDirChanged();
    void serverDirChanged();
    void setupCompleteChanged();
    void candidatesChanged();
    void statusMessageChanged();

private:
    QString settingsPath() const;
    void loadSettings();
    void setStatusMessage(const QString &message);

    enum class PickTarget { None, Addons, Backup };

    QString m_configDir;
    QString m_homeDir;
    QString m_addonDir;
    QString m_backupDir;
    QString m_serverDir = QStringLiteral("live");
    bool m_setupComplete = false;
    QVariantList m_candidates;
    QString m_statusMessage;
    FilePicker *m_filePicker = nullptr;
    PickTarget m_pickTarget = PickTarget::None;
};
