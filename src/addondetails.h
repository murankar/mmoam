#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QVariantMap>

class AddonIndex;
class Translator;

// The state behind the details pane. One instance is shared by Browse and
// Installed: opening a row fills it from the catalog index and lazily asks
// AddonIndex for filedetails/<UID>.json, which caches the reply on disk. Every
// field is a property with a NOTIFY signal so QML bindings follow a fetch.
class AddonDetails : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)
    Q_PROPERTY(QString detailUid READ detailUid NOTIFY detailChanged)
    Q_PROPERTY(bool detailLoading READ detailLoading NOTIFY detailChanged)
    Q_PROPERTY(QString detailError READ detailError NOTIFY detailChanged)
    Q_PROPERTY(QString detailName READ detailName NOTIFY detailChanged)
    Q_PROPERTY(QString detailAuthor READ detailAuthor NOTIFY detailChanged)
    Q_PROPERTY(QString detailVersion READ detailVersion NOTIFY detailChanged)
    Q_PROPERTY(QString detailDate READ detailDate NOTIFY detailChanged)
    Q_PROPERTY(QString detailDownloads READ detailDownloads NOTIFY detailChanged)
    Q_PROPERTY(QString detailCategory READ detailCategory NOTIFY detailChanged)
    Q_PROPERTY(QString detailDescription READ detailDescription NOTIFY detailChanged)
    Q_PROPERTY(QString detailChangelog READ detailChangelog NOTIFY detailChanged)
    Q_PROPERTY(QString detailImageUrl READ detailImageUrl NOTIFY detailChanged)
    Q_PROPERTY(QString detailInfoUrl READ detailInfoUrl NOTIFY detailChanged)
    Q_PROPERTY(QString detailKey READ detailKey NOTIFY detailChanged)
    Q_PROPERTY(bool detailInstalled READ detailInstalled NOTIFY detailChanged)
    Q_PROPERTY(bool localOnly READ localOnly NOTIFY detailChanged)

public:
    explicit AddonDetails(AddonIndex *index, Translator *translator = nullptr, QObject *parent = nullptr);

    bool isOpen() const { return m_open; }
    QString detailUid() const { return m_uid; }
    bool detailLoading() const { return m_loading; }
    QString detailError() const { return m_error; }
    QString detailName() const { return m_name; }
    QString detailAuthor() const { return m_author; }
    QString detailVersion() const { return m_version; }
    QString detailDate() const { return m_date; }
    QString detailDownloads() const { return m_downloads; }
    QString detailCategory() const { return m_category; }
    QString detailDescription() const { return m_description; }
    QString detailChangelog() const { return m_changelog; }
    QString detailImageUrl() const { return m_imageUrl; }
    QString detailInfoUrl() const { return m_infoUrl; }
    QString detailKey() const { return m_key; }
    bool detailInstalled() const { return m_installed; }
    bool localOnly() const { return m_localOnly; }

    // Browse rows: everything but the long text comes from the index row;
    // the description, changelog and image are fetched when the pane opens.
    Q_INVOKABLE void openCatalog(const QString &uid, const QVariantMap &row);
    // Installed rows: start with the local manifest description and only
    // enrich it when the row matches a catalog UID.
    Q_INVOKABLE void openInstalled(const QVariantMap &row, const QString &localDescription);
    Q_INVOKABLE void close();
    // A fixture for tests and the offscreen look harness: no network at all.
    Q_INVOKABLE void showPreview(const QString &imagePath);

signals:
    void openChanged();
    void detailChanged();

private:
    void begin(const QString &uid, const QVariantMap &row, bool localOnly);
    void applyDetails(const QVariantMap &details);
    void reformatDate();
    void setOpen(bool open);
    void setLoading(bool loading);

    AddonIndex *m_index = nullptr;
    Translator *m_translator = nullptr;
    int m_generation = 0;
    QString m_uid, m_error, m_name, m_author, m_version, m_date, m_downloads, m_category;
    QString m_description, m_changelog, m_imageUrl, m_infoUrl, m_key, m_localDescription;
    qint64 m_timestamp = 0;
    bool m_open = false;
    bool m_loading = false;
    bool m_installed = false;
    bool m_localOnly = false;
};
