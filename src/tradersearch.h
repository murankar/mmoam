#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVector>

// Offline trader-listing search over the TTC add-on's SavedVariables
// (SavedVariables/TamrielTradeCentre.lua beside the AddOns folder). Listings
// are parsed lazily on the first search and reparsed when the file's mtime or
// size changes. Kiosk IDs are resolved to NPC trader names from the add-on's
// TamrielTradeCentreInit.lua and lang/en.lua. No network access is ever made.
class TraderSearch : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString addonDir READ addonDir WRITE setAddonDir NOTIFY addonDirChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString listingsSummary READ listingsSummary NOTIFY listingsSummaryChanged)

public:
    struct Listing {
        QString item;
        QString guild;
        int kioskId = 0;
        double price = 0;
        int amount = 0;
        QString region;
    };

    explicit TraderSearch(QObject *parent = nullptr);

    QString addonDir() const { return m_addonDir; }
    QVariantList results() const { return m_results; }
    QString statusMessage() const { return m_statusMessage; }
    QString listingsSummary() const { return m_listingsSummary; }

    void setAddonDir(const QString &dir);
    Q_INVOKABLE void search(const QString &query);

signals:
    void addonDirChanged();
    void resultsChanged();
    void statusMessageChanged();
    void listingsSummaryChanged();

private:
    void setResults(const QVariantList &results);
    void setStatusMessage(const QString &message);
    void setListingsSummary(const QString &summary);
    void resetLoaded();
    QString savedVariablesPath() const;
    bool reload(const QString &filePath);

    QString m_addonDir;
    QVariantList m_results;
    QString m_statusMessage;
    QString m_listingsSummary;

    QString m_filePath;
    qint64 m_fileMtime = 0;
    qint64 m_fileSize = 0;
    bool m_loaded = false;

    QVector<Listing> m_listings;
    QHash<int, QString> m_kioskNpcs;
};
