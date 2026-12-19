#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVector>

// Offline item price search over the local Tamriel Trade Centre price table and
// item lookup table found in <AddOns>/TamrielTradeCentre/. The generated Lua
// files are parsed directly into compact structures on the first search (and
// reparsed when either file changes); no network endpoint is ever contacted and
// nothing is written to the TTC log.
class PriceSearch : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString addonDir READ addonDir WRITE setAddonDir NOTIFY addonDirChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString updatedText READ updatedText NOTIFY updatedTextChanged)

public:
    // Compact price leaf. Only the stats and the four path components are
    // kept; the generated tables can nest deeper, but nothing deeper is shown.
    struct Leaf {
        int quality = 0;
        int level = 0;
        int trait = 0;
        qint64 variant = 0;
        double average = 0;
        double max = 0;
        double min = 0;
        double entries = 0;
        double amountCount = 0;
        double stddev = 0;
        double suggested = 0;
        bool hasSuggested = false;
    };

    explicit PriceSearch(QObject *parent = nullptr);

    QString addonDir() const { return m_addonDir; }
    QVariantList results() const { return m_results; }
    QString statusMessage() const { return m_statusMessage; }
    bool busy() const { return m_busy; }
    QString updatedText() const { return m_updatedText; }

    void setAddonDir(const QString &dir);
    Q_INVOKABLE void search(const QString &query);

signals:
    void addonDirChanged();
    void resultsChanged();
    void statusMessageChanged();
    void busyChanged();
    void updatedTextChanged();

private:
    void setResults(const QVariantList &results);
    void setStatusMessage(const QString &message);
    void setBusy(bool busy);
    void setUpdatedText(const QString &text);
    void resetLoaded();
    bool reload(const QString &pricePath, const QString &lookupPath, const QString &region);

    QString m_addonDir;
    QVariantList m_results;
    QString m_statusMessage;
    bool m_busy = false;
    QString m_updatedText;

    QString m_pricePath;
    QString m_lookupPath;
    QString m_region;
    qint64 m_priceMtime = 0;
    qint64 m_priceSize = 0;
    qint64 m_lookupMtime = 0;
    qint64 m_lookupSize = 0;
    qint64 m_timeStamp = 0;
    bool m_loaded = false;

    QHash<qint64, QVector<Leaf>> m_prices;
    QHash<QString, qint64> m_names;
};
