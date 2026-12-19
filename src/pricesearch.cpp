#include "pricesearch.h"

#include "luaparser.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace {

bool isStatsKey(const QString &key) {
    return key == QLatin1String("A") || key == QLatin1String("X") || key == QLatin1String("N")
        || key == QLatin1String("EC") || key == QLatin1String("AC") || key == QLatin1String("S")
        || key == QLatin1String("SAC") || key == QLatin1String("SE") || key == QLatin1String("SA");
}

QString formattedNumber(double value) {
    if (!std::isfinite(value))
        return QStringLiteral("0");
    const double rounded = std::round(value);
    if (std::fabs(value - rounded) < 1e-9)
        return QString::number(static_cast<qint64>(rounded));
    return QString::number(value, 'f', 2);
}

// Walks the nested item table, collecting every stats table as one Leaf. The
// generated format nests three, four or seven levels deep depending on the
// item type; the first four path keys become quality/level/trait/variant.
bool parseItemTable(LuaParser &parser, QVector<PriceSearch::Leaf> &leaves, int depth,
                    int quality, int level, int trait, qint64 variant) {
    if (depth > 64)
        return false;
    if (!parser.expect('{'))
        return false;
    PriceSearch::Leaf leaf;
    leaf.quality = quality;
    leaf.level = level;
    leaf.trait = trait;
    leaf.variant = variant;
    bool isLeaf = false;
    while (true) {
        const char c = parser.peek();
        if (c == '\0')
            return false;
        if (c == '}') {
            parser.expect('}');
            break;
        }
        QString keyString;
        qint64 keyNumber = 0;
        bool keyIsString = false;
        if (!parser.parseKey(&keyString, &keyNumber, &keyIsString))
            return false;
        if (!parser.expect('='))
            return false;
        const char valueStart = parser.peek();
        if (valueStart == '{') {
            int nextQuality = quality;
            int nextLevel = level;
            int nextTrait = trait;
            qint64 nextVariant = variant;
            if (depth == 0)
                nextQuality = keyIsString ? 0 : static_cast<int>(keyNumber);
            else if (depth == 1)
                nextLevel = keyIsString ? 0 : static_cast<int>(keyNumber);
            else if (depth == 2)
                nextTrait = keyIsString ? 0 : static_cast<int>(keyNumber);
            else if (depth == 3)
                nextVariant = keyIsString ? static_cast<qint64>(qHash(keyString)) : keyNumber;
            if (!parseItemTable(parser, leaves, depth + 1, nextQuality, nextLevel, nextTrait, nextVariant))
                return false;
        } else if (valueStart == '"') {
            QString ignored;
            if (!parser.parseString(&ignored))
                return false;
        } else if ((valueStart >= '0' && valueStart <= '9') || valueStart == '-'
                   || valueStart == '+' || valueStart == '.') {
            double number = 0;
            if (!parser.parseNumber(&number))
                return false;
            if (keyIsString && isStatsKey(keyString)) {
                isLeaf = true;
                if (keyString == QLatin1String("A")) leaf.average = number;
                else if (keyString == QLatin1String("X")) leaf.max = number;
                else if (keyString == QLatin1String("N")) leaf.min = number;
                else if (keyString == QLatin1String("EC")) leaf.entries = number;
                else if (keyString == QLatin1String("AC")) leaf.amountCount = number;
                else if (keyString == QLatin1String("S")) leaf.stddev = number;
                else if (keyString == QLatin1String("SA")) {
                    leaf.suggested = number;
                    leaf.hasSuggested = true;
                }
            }
        } else if (!parser.skipLiteral()) {
            return false;
        }
        parser.skipSpace();
        if (parser.consume(','))
            continue;
        if (parser.peek() == '}') {
            parser.expect('}');
            break;
        }
        return false;
    }
    if (isLeaf)
        leaves.append(leaf);
    return true;
}

bool parseDataTable(LuaParser &parser, QHash<qint64, QVector<PriceSearch::Leaf>> *prices) {
    if (!parser.expect('{'))
        return false;
    while (true) {
        const char c = parser.peek();
        if (c == '\0')
            return false;
        if (c == '}') {
            parser.expect('}');
            break;
        }
        QString keyString;
        qint64 keyNumber = 0;
        bool keyIsString = false;
        if (!parser.parseKey(&keyString, &keyNumber, &keyIsString))
            return false;
        if (!parser.expect('='))
            return false;
        if (!keyIsString) {
            if (parser.peek() != '{')
                return false;
            QVector<PriceSearch::Leaf> leaves;
            if (!parseItemTable(parser, leaves, 0, 0, 0, 0, 0))
                return false;
            if (!leaves.isEmpty())
                prices->insert(keyNumber, leaves);
        } else if (!parser.skipValue(0)) {
            return false;
        }
        parser.skipSpace();
        if (parser.consume(','))
            continue;
        if (parser.peek() == '}') {
            parser.expect('}');
            break;
        }
        return false;
    }
    return true;
}

bool parsePriceData(const QByteArray &data, QHash<qint64, QVector<PriceSearch::Leaf>> *prices,
                    qint64 *timeStamp) {
    const QByteArray needle("self.PriceTable");
    const qsizetype pos = data.indexOf(needle);
    if (pos < 0)
        return false;
    LuaParser parser(data);
    parser.setPos(pos + needle.size());
    if (!parser.expect('=') || !parser.expect('{'))
        return false;
    bool sawData = false;
    while (true) {
        const char c = parser.peek();
        if (c == '\0')
            return false;
        if (c == '}') {
            parser.expect('}');
            break;
        }
        QString keyString;
        qint64 keyNumber = 0;
        bool keyIsString = false;
        if (!parser.parseKey(&keyString, &keyNumber, &keyIsString) || !parser.expect('='))
            return false;
        if (keyIsString && keyString == QLatin1String("Data")) {
            if (!parseDataTable(parser, prices))
                return false;
            sawData = true;
        } else if (keyIsString && keyString == QLatin1String("TimeStamp")) {
            double value = 0;
            if (!parser.parseNumber(&value))
                return false;
            *timeStamp = static_cast<qint64>(value);
        } else if (!parser.skipValue(0)) {
            return false;
        }
        parser.skipSpace();
        if (parser.consume(','))
            continue;
        if (parser.peek() == '}') {
            parser.expect('}');
            break;
        }
        return false;
    }
    return sawData;
}

bool parseLookupData(const QByteArray &data, QHash<QString, qint64> *names) {
    const QByteArray needle("self.ItemLookUpTable");
    const qsizetype pos = data.indexOf(needle);
    if (pos < 0)
        return false;
    LuaParser parser(data);
    parser.setPos(pos + needle.size());
    if (!parser.expect('=') || !parser.expect('{'))
        return false;
    while (true) {
        const char c = parser.peek();
        if (c == '\0')
            return false;
        if (c == '}') {
            parser.expect('}');
            break;
        }
        QString name;
        qint64 keyNumber = 0;
        bool keyIsString = false;
        if (!parser.parseKey(&name, &keyNumber, &keyIsString) || !parser.expect('='))
            return false;
        if (!keyIsString) {
            if (!parser.skipValue(0))
                return false;
        } else {
            if (parser.peek() != '{' || !parser.expect('{'))
                return false;
            qint64 itemId = 0;
            bool hasItemId = false;
            while (true) {
                const char inner = parser.peek();
                if (inner == '\0')
                    return false;
                if (inner == '}') {
                    parser.expect('}');
                    break;
                }
                QString levelKey;
                qint64 levelNumber = 0;
                bool levelIsString = false;
                if (!parser.parseKey(&levelKey, &levelNumber, &levelIsString) || !parser.expect('='))
                    return false;
                const char valueStart = parser.peek();
                if (!((valueStart >= '0' && valueStart <= '9') || valueStart == '-'
                      || valueStart == '+' || valueStart == '.'))
                    return false;
                double value = 0;
                if (!parser.parseNumber(&value))
                    return false;
                itemId = static_cast<qint64>(value);
                hasItemId = true;
                parser.skipSpace();
                if (parser.consume(','))
                    continue;
                if (parser.peek() == '}') {
                    parser.expect('}');
                    break;
                }
                return false;
            }
            if (hasItemId)
                names->insert(name, itemId);
        }
        parser.skipSpace();
        if (parser.consume(','))
            continue;
        if (parser.peek() == '}') {
            parser.expect('}');
            break;
        }
        return false;
    }
    return true;
}

} // namespace

PriceSearch::PriceSearch(QObject *parent) : QObject(parent) {}

void PriceSearch::setAddonDir(const QString &dir) {
    if (m_addonDir == dir)
        return;
    m_addonDir = dir;
    resetLoaded();
    setResults({});
    setStatusMessage({});
    setUpdatedText({});
    emit addonDirChanged();
}

void PriceSearch::setResults(const QVariantList &results) {
    if (m_results == results)
        return;
    m_results = results;
    emit resultsChanged();
}

void PriceSearch::setStatusMessage(const QString &message) {
    if (m_statusMessage == message)
        return;
    m_statusMessage = message;
    emit statusMessageChanged();
}

void PriceSearch::setBusy(bool busy) {
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void PriceSearch::setUpdatedText(const QString &text) {
    if (m_updatedText == text)
        return;
    m_updatedText = text;
    emit updatedTextChanged();
}

void PriceSearch::resetLoaded() {
    m_loaded = false;
    m_pricePath.clear();
    m_lookupPath.clear();
    m_region.clear();
    m_priceMtime = 0;
    m_priceSize = 0;
    m_lookupMtime = 0;
    m_lookupSize = 0;
    m_timeStamp = 0;
    m_prices.clear();
    m_names.clear();
}

bool PriceSearch::reload(const QString &pricePath, const QString &lookupPath, const QString &region) {
    QFile priceFile(pricePath);
    if (!priceFile.open(QIODevice::ReadOnly)) {
        resetLoaded();
        setUpdatedText({});
        setStatusMessage(tr("The price table could not be read."));
        return false;
    }
    const QByteArray priceData = priceFile.readAll();
    priceFile.close();

    QHash<qint64, QVector<Leaf>> prices;
    qint64 timeStamp = 0;
    if (!parsePriceData(priceData, &prices, &timeStamp)) {
        resetLoaded();
        setUpdatedText({});
        setStatusMessage(tr("The price table could not be read."));
        return false;
    }

    QFile lookupFile(lookupPath);
    if (!lookupFile.open(QIODevice::ReadOnly)) {
        resetLoaded();
        setUpdatedText({});
        if (!QFileInfo::exists(lookupPath))
            setStatusMessage(tr("No local item lookup table found."));
        else
            setStatusMessage(tr("The item lookup table could not be read."));
        return false;
    }
    const QByteArray lookupData = lookupFile.readAll();
    lookupFile.close();

    QHash<QString, qint64> names;
    if (!parseLookupData(lookupData, &names)) {
        resetLoaded();
        setUpdatedText({});
        setStatusMessage(tr("The item lookup table could not be read."));
        return false;
    }

    m_prices = std::move(prices);
    m_names = std::move(names);
    m_timeStamp = timeStamp;
    m_pricePath = pricePath;
    m_lookupPath = lookupPath;
    m_region = region;
    const QFileInfo priceInfo(pricePath);
    const QFileInfo lookupInfo(lookupPath);
    m_priceMtime = priceInfo.lastModified().toMSecsSinceEpoch();
    m_priceSize = priceInfo.size();
    m_lookupMtime = lookupInfo.lastModified().toMSecsSinceEpoch();
    m_lookupSize = lookupInfo.size();
    m_loaded = true;
    if (m_timeStamp > 0)
        setUpdatedText(QDateTime::fromSecsSinceEpoch(m_timeStamp).toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    else
        setUpdatedText({});
    return true;
}

void PriceSearch::search(const QString &query) {
    if (query.isEmpty()) {
        setResults({});
        setStatusMessage({});
        return;
    }

    if (m_addonDir.isEmpty()) {
        resetLoaded();
        setUpdatedText({});
        setResults({});
        setStatusMessage(tr("No local price table found; update it from the TTC view."));
        return;
    }

    const QString ttcDir = QDir(m_addonDir).filePath(QStringLiteral("TamrielTradeCentre"));
    QString pricePath;
    QString region;
    const QString naPath = QDir(ttcDir).filePath(QStringLiteral("PriceTableNA.lua"));
    const QString euPath = QDir(ttcDir).filePath(QStringLiteral("PriceTableEU.lua"));
    if (QFileInfo::exists(naPath)) {
        pricePath = naPath;
        region = QStringLiteral("NA");
    } else if (QFileInfo::exists(euPath)) {
        pricePath = euPath;
        region = QStringLiteral("EU");
    }
    if (pricePath.isEmpty() || !QFileInfo(ttcDir).isDir()) {
        resetLoaded();
        setUpdatedText({});
        setResults({});
        setStatusMessage(tr("No local price table found; update it from the TTC view."));
        return;
    }

    QString lookupPath = QDir(ttcDir).filePath(QStringLiteral("ItemLookUpTable_EN.lua"));
    if (!QFileInfo::exists(lookupPath)) {
        lookupPath.clear();
        const QDir dir(ttcDir);
        const QStringList candidates = dir.entryList({QStringLiteral("ItemLookUpTable_*.lua")},
                                                      QDir::Files, QDir::Name);
        if (!candidates.isEmpty())
            lookupPath = dir.filePath(candidates.first());
    }
    if (lookupPath.isEmpty()) {
        resetLoaded();
        setUpdatedText({});
        setResults({});
        setStatusMessage(tr("No local item lookup table found."));
        return;
    }

    const QFileInfo priceInfo(pricePath);
    const QFileInfo lookupInfo(lookupPath);
    const qint64 priceMtime = priceInfo.lastModified().toMSecsSinceEpoch();
    const qint64 priceSize = priceInfo.size();
    const qint64 lookupMtime = lookupInfo.lastModified().toMSecsSinceEpoch();
    const qint64 lookupSize = lookupInfo.size();
    const bool current = m_loaded && m_pricePath == pricePath && m_lookupPath == lookupPath
        && m_priceMtime == priceMtime && m_priceSize == priceSize
        && m_lookupMtime == lookupMtime && m_lookupSize == lookupSize;
    if (!current) {
        setBusy(true);
        const bool ok = reload(pricePath, lookupPath, region);
        setBusy(false);
        if (!ok) {
            setResults({});
            return;
        }
    }

    QStringList matched;
    for (auto it = m_names.cbegin(); it != m_names.cend(); ++it) {
        if (!it.key().contains(query, Qt::CaseInsensitive))
            continue;
        const auto price = m_prices.constFind(it.value());
        if (price != m_prices.cend() && !price->isEmpty())
            matched << it.key();
    }
    matched.sort(Qt::CaseInsensitive);

    QVariantList rows;
    rows.reserve(std::min<qsizetype>(matched.size(), 200));
    for (const QString &name : matched) {
        if (rows.size() >= 200)
            break;
        const qint64 itemId = m_names.value(name);
        const auto price = m_prices.constFind(itemId);
        if (price == m_prices.cend() || price->isEmpty())
            continue;
        const Leaf *best = nullptr;
        for (const Leaf &leaf : *price) {
            if (!best || leaf.entries > best->entries
                || (leaf.entries == best->entries && leaf.amountCount > best->amountCount))
                best = &leaf;
        }
        if (!best)
            continue;
        const double suggested = best->hasSuggested ? best->suggested : best->average;
        QVariantMap row;
        row.insert(QStringLiteral("name"), name);
        row.insert(QStringLiteral("itemId"), itemId);
        row.insert(QStringLiteral("region"), m_region);
        row.insert(QStringLiteral("suggested"), formattedNumber(suggested));
        row.insert(QStringLiteral("average"), formattedNumber(best->average));
        row.insert(QStringLiteral("min"), formattedNumber(best->min));
        row.insert(QStringLiteral("max"), formattedNumber(best->max));
        row.insert(QStringLiteral("entries"), formattedNumber(best->entries));
        row.insert(QStringLiteral("variants"), static_cast<int>(price->size()));
        rows << row;
    }

    setResults(rows);
    if (rows.isEmpty())
        setStatusMessage(tr("No matches."));
    else
        setStatusMessage({});
}
