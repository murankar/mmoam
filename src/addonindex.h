#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class HttpClient;

// The public mmoui ESO catalog. Fetches are asynchronous, the last good data
// lives in ~/.cache/mmoam, and a failed refresh never throws away old data.
class AddonIndex : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList addons READ addons NOTIFY addonsChanged)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool refreshing READ refreshing NOTIFY refreshingChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString lastUpdated READ lastUpdated NOTIFY lastUpdatedChanged)
    Q_PROPERTY(bool stale READ stale NOTIFY staleChanged)
    Q_PROPERTY(QStringList installedFolders READ installedFolders NOTIFY installedFoldersChanged)
    Q_PROPERTY(int count READ count NOTIFY addonsChanged)

public:
    // An explicit cache dir and base URL let tests use fixtures and a local
    // HTTP server instead of the user's cache or the public API.
    explicit AddonIndex(const QString &cacheDir = {}, const QString &baseUrl = {}, QObject *parent = nullptr);
    ~AddonIndex() override;

    QVariantList addons() const { return m_addons; }
    QVariantList categories() const { return m_categories; }
    bool loading() const { return m_loading; }
    bool refreshing() const { return m_refreshing; }
    QString error() const { return m_error; }
    QString lastUpdated() const { return m_lastUpdated; }
    bool stale() const { return m_stale; }
    QStringList installedFolders() const { return m_installedFolders; }
    int count() const { return m_addons.size(); }

    // Substring match on name and author, a category id, and 0 = all,
    // 1 = installed only, 2 = not installed. Kept in C++ so 3600 entries stay
    // cheap and QML only sees the rows it draws.
    Q_INVOKABLE QVariantList search(const QString &query, const QString &categoryId, int installedFilter) const;
    Q_INVOKABLE QVariantMap addonFor(const QString &uid) const;
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void refreshIfStale();
    Q_INVOKABLE void clearError();

    // The installer uses these: details are cached per UID, downloads and
    // both callbacks are asynchronous.
    void requestDetails(const QString &uid,
                        std::function<void(const QVariantMap &details, const QString &error)> callback);
    void fetchBytes(const QUrl &url, std::function<void(const QByteArray &data, const QString &error)> callback);

    void setInstalledFolders(const QStringList &folders);
    bool isInstalled(const QVariantMap &addon) const;
    QString cacheDir() const { return m_cacheDir; }
    QString downloadsDir() const { return m_cacheDir + "/downloads"; }
    QString detailsPath(const QString &uid) const;
    static constexpr qint64 kMaxAgeMs = 24 * 60 * 60 * 1000LL;

signals:
    void addonsChanged();
    void categoriesChanged();
    void loadingChanged();
    void refreshingChanged();
    void errorChanged();
    void lastUpdatedChanged();
    void staleChanged();
    void installedFoldersChanged();
    void refreshed(bool ok);

private:
    void loadCache();
    void applyFetch(const QByteArray &indexJson, const QByteArray &categoriesJson);
    void setError(const QString &message);
    void setStale(bool stale);
    void setLoading(bool loading);
    void updateLastUpdated();
    QVariantMap parseAddon(const QJsonObject &object) const;

    QString m_cacheDir;
    QString m_baseUrl;
    HttpClient *m_http = nullptr;
    QVariantList m_addons;
    QVariantList m_categories;
    QHash<QString, QString> m_categoryTitles;
    QHash<QString, QVariantMap> m_addonsByUid;
    QSet<QString> m_installedLower;
    QStringList m_installedFolders;
    QString m_error;
    QString m_lastUpdated;
    qint64 m_fetchedAt = 0;
    int m_generation = 0;
    bool m_loading = true;
    bool m_refreshing = false;
    bool m_stale = true;
};
