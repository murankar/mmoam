#include "tradersearch.h"

#include "luaparser.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cmath>

namespace {

QString formattedNumber(double value) {
    if (!std::isfinite(value))
        return QStringLiteral("0");
    const double rounded = std::round(value);
    if (std::fabs(value - rounded) < 1e-9)
        return QString::number(static_cast<qint64>(rounded));
    return QString::number(value, 'f', 2);
}

QString capitalized(const QString &text) {
    if (text.isEmpty())
        return text;
    return text.left(1).toUpper() + text.mid(1);
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

bool parseSavedVariables(const QByteArray &data, LuaValue *root) {
    const QByteArray needle("TamrielTradeCentreVars");
    qsizetype from = 0;
    while (true) {
        const qsizetype pos = data.indexOf(needle, from);
        if (pos < 0)
            return false;
        from = pos + needle.size();
        LuaParser parser(data);
        parser.setPos(from);
        if (!parser.expect('='))
            continue;
        LuaValue value;
        if (!parser.parseValue(&value) || !value.isTable())
            continue;
        *root = std::move(value);
        return true;
    }
}

// Reads local KioskIDNPCsTable = { [0] = { GetString(TTC_NPC_X), ... }, ... }.
QHash<qint64, QStringList> parseKioskIds(const QByteArray &data) {
    QHash<qint64, QStringList> result;
    const QByteArray needle("KioskIDNPCsTable");
    const qsizetype pos = data.indexOf(needle);
    if (pos < 0)
        return result;
    LuaParser parser(data);
    parser.setPos(pos + needle.size());
    if (!parser.expect('=') || !parser.expect('{'))
        return result;
    while (true) {
        const char c = parser.peek();
        if (c == '\0')
            return result;
        if (c == '}') {
            parser.expect('}');
            break;
        }
        QString keyString;
        qint64 keyNumber = 0;
        bool keyIsString = false;
        if (!parser.parseKey(&keyString, &keyNumber, &keyIsString) || !parser.expect('=')
            || !parser.expect('{'))
            return result;
        QStringList ids;
        while (true) {
            const char inner = parser.peek();
            if (inner == '\0')
                return result;
            if (inner == '}') {
                parser.expect('}');
                break;
            }
            QString word;
            if (!parser.parseIdentifier(&word))
                return result;
            if (word == QLatin1String("GetString")) {
                if (!parser.expect('('))
                    return result;
                QString id;
                const bool parsedId = parser.peek() == '"' ? parser.parseString(&id)
                                                            : parser.parseIdentifier(&id);
                if (!parsedId || !parser.expect(')'))
                    return result;
                ids << id;
            } else {
                return result;
            }
            parser.skipSpace();
            if (parser.consume(',') || parser.consume(';'))
                continue;
            if (parser.peek() == '}') {
                parser.expect('}');
                break;
            }
            return result;
        }
        if (!keyIsString && !ids.isEmpty())
            result.insert(keyNumber, ids);
        parser.skipSpace();
        if (parser.consume(',') || parser.consume(';'))
            continue;
        if (parser.peek() == '}') {
            parser.expect('}');
            break;
        }
        return result;
    }
    return result;
}

// Reads ZO_CreateStringId("TTC_NPC_X", "display text") assignments.
QHash<QString, QString> parseLanguageNames(const QByteArray &data) {
    QHash<QString, QString> names;
    const QByteArray needle("ZO_CreateStringId");
    qsizetype from = 0;
    LuaParser parser(data);
    while (true) {
        const qsizetype pos = data.indexOf(needle, from);
        if (pos < 0)
            break;
        from = pos + needle.size();
        parser.setPos(from);
        if (!parser.expect('('))
            continue;
        QString id;
        QString text;
        if (!parser.parseString(&id) || !parser.expect(',') || !parser.parseString(&text))
            continue;
        // Ignore any additional arguments before the closing parenthesis.
        for (int guard = 0; guard < 8 && parser.consume(','); ++guard) {
            LuaValue ignored;
            if (!parser.parseValue(&ignored))
                break;
        }
        if (!parser.expect(')'))
            continue;
        names.insert(id, text);
    }
    return names;
}

QHash<int, QString> resolveKioskNpcs(const QString &addonDir) {
    const QString ttcDir = QDir(addonDir).filePath(QStringLiteral("TamrielTradeCentre"));
    const QByteArray initData = readFile(ttcDir + QStringLiteral("/TamrielTradeCentreInit.lua"));
    if (initData.isEmpty())
        return {};
    const QHash<qint64, QStringList> kioskIds = parseKioskIds(initData);
    if (kioskIds.isEmpty())
        return {};
    const QByteArray langData = readFile(ttcDir + QStringLiteral("/lang/en.lua"));
    if (langData.isEmpty())
        return {};
    const QHash<QString, QString> languageNames = parseLanguageNames(langData);

    QHash<int, QString> resolved;
    for (auto it = kioskIds.cbegin(); it != kioskIds.cend(); ++it) {
        QStringList displayNames;
        for (const QString &id : it.value()) {
            const auto name = languageNames.constFind(id);
            if (name == languageNames.cend())
                continue;
            const QString cleaned = name->trimmed();
            if (!cleaned.isEmpty())
                displayNames << capitalized(cleaned);
        }
        if (!displayNames.isEmpty())
            resolved.insert(static_cast<int>(it.key()), displayNames.join(QStringLiteral(", ")));
    }
    return resolved;
}

void processGuildsTable(const LuaValue &guilds, const QString &region,
                        QVector<TraderSearch::Listing> *out) {
    for (auto guildIt = guilds.table.cbegin(); guildIt != guilds.table.cend(); ++guildIt) {
        const LuaValue &guild = guildIt.value();
        if (!guild.isTable())
            continue;
        int kioskId = 0;
        if (const LuaValue *kiosk = guild.find(QStringLiteral("KioskLocationID")))
            kioskId = static_cast<int>(kiosk->toInteger());
        const LuaValue *entries = guild.find(QStringLiteral("Entries"));
        if (!entries || !entries->isTable())
            continue;
        for (auto entryIt = entries->table.cbegin(); entryIt != entries->table.cend(); ++entryIt) {
            const LuaValue &entry = entryIt.value();
            if (!entry.isTable())
                continue;
            const LuaValue *name = entry.find(QStringLiteral("Name"));
            const LuaValue *price = entry.find(QStringLiteral("TotalPrice"));
            if (!name || !name->isString() || name->string.isEmpty())
                continue;
            if (!price || !price->isNumber() || !std::isfinite(price->number))
                continue;
            int amount = 0;
            if (const LuaValue *amountValue = entry.find(QStringLiteral("Amount")))
                if (amountValue->isNumber())
                    amount = static_cast<int>(amountValue->number);
            TraderSearch::Listing listing;
            listing.item = name->string;
            listing.guild = guildIt.key();
            listing.kioskId = kioskId;
            listing.price = price->number;
            listing.amount = amount;
            listing.region = region;
            out->append(std::move(listing));
        }
    }
}

void collectTraderData(const LuaValue &node, const QString &inheritedRegion,
                       QVector<TraderSearch::Listing> *out, int depth) {
    if (!node.isTable() || depth > 64)
        return;
    for (auto it = node.table.cbegin(); it != node.table.cend(); ++it) {
        const LuaValue &value = it.value();
        if (!value.isTable())
            continue;
        QString region = inheritedRegion;
        if (it.key() == QLatin1String("EUData"))
            region = QStringLiteral("EU");
        else if (it.key() == QLatin1String("NAData"))
            region = QStringLiteral("NA");
        if (it.key() == QLatin1String("Guilds")) {
            // Guild entries are not traversed further: only a Guilds table
            // (including AutoRecordEntries.Guilds) holds listings.
            processGuildsTable(value, region.isEmpty() ? QStringLiteral("NA") : region, out);
            continue;
        }
        collectTraderData(value, region, out, depth + 1);
    }
}

} // namespace

TraderSearch::TraderSearch(QObject *parent) : QObject(parent) {}

void TraderSearch::setAddonDir(const QString &dir) {
    if (m_addonDir == dir)
        return;
    m_addonDir = dir;
    resetLoaded();
    setResults({});
    setStatusMessage({});
    setListingsSummary({});
    emit addonDirChanged();
}

void TraderSearch::setResults(const QVariantList &results) {
    if (m_results == results)
        return;
    m_results = results;
    emit resultsChanged();
}

void TraderSearch::setStatusMessage(const QString &message) {
    if (m_statusMessage == message)
        return;
    m_statusMessage = message;
    emit statusMessageChanged();
}

void TraderSearch::setListingsSummary(const QString &summary) {
    if (m_listingsSummary == summary)
        return;
    m_listingsSummary = summary;
    emit listingsSummaryChanged();
}

void TraderSearch::resetLoaded() {
    m_loaded = false;
    m_filePath.clear();
    m_fileMtime = 0;
    m_fileSize = 0;
    m_listings.clear();
    m_kioskNpcs.clear();
}

QString TraderSearch::savedVariablesPath() const {
    if (m_addonDir.isEmpty())
        return {};
    return QDir::cleanPath(
        QDir(m_addonDir).filePath(QStringLiteral("../SavedVariables/TamrielTradeCentre.lua")));
}

bool TraderSearch::reload(const QString &filePath) {
    const QByteArray data = readFile(filePath);
    if (data.isEmpty()) {
        resetLoaded();
        setListingsSummary({});
        setStatusMessage(tr("The TTC SavedVariables could not be read."));
        return false;
    }

    LuaValue root;
    if (!parseSavedVariables(data, &root)) {
        resetLoaded();
        setListingsSummary({});
        setStatusMessage(tr("The TTC SavedVariables could not be read."));
        return false;
    }

    QVector<Listing> parsed;
    collectTraderData(root, QString(), &parsed, 0);

    // The same guild can be recorded in several account/character branches;
    // collapse identical listings. Keep the first occurrence.
    QVector<Listing> listings;
    listings.reserve(parsed.size());
    QSet<QString> seen;
    for (Listing &listing : parsed) {
        const QString key = listing.item + QChar(0x1f) + listing.guild + QChar(0x1f)
            + QString::number(listing.kioskId) + QChar(0x1f)
            + QString::number(listing.price, 'g', 17) + QChar(0x1f)
            + QString::number(listing.amount) + QChar(0x1f) + listing.region;
        if (seen.contains(key))
            continue;
        seen.insert(key);
        listings.append(std::move(listing));
    }

    m_listings = std::move(listings);
    m_kioskNpcs = resolveKioskNpcs(m_addonDir);
    m_filePath = filePath;
    const QFileInfo info(filePath);
    m_fileMtime = info.lastModified().toMSecsSinceEpoch();
    m_fileSize = info.size();
    m_loaded = true;

    QSet<QString> guilds;
    for (const Listing &listing : m_listings)
        guilds.insert(listing.guild);
    setListingsSummary(tr("%1 listings from %2 guilds")
                           .arg(static_cast<qlonglong>(m_listings.size()))
                           .arg(static_cast<qlonglong>(guilds.size())));
    return true;
}

void TraderSearch::search(const QString &query) {
    if (query.isEmpty()) {
        setResults({});
        setStatusMessage({});
        return;
    }

    const QString filePath = savedVariablesPath();
    const QFileInfo info(filePath);
    if (filePath.isEmpty() || !info.exists() || !info.isFile()) {
        resetLoaded();
        setListingsSummary({});
        setResults({});
        setStatusMessage(tr("No TTC SavedVariables found; log out of the game once so it writes them."));
        return;
    }

    const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
    const qint64 size = info.size();
    const bool current = m_loaded && m_filePath == filePath && m_fileMtime == mtime
        && m_fileSize == size;
    if (!current) {
        if (!reload(filePath)) {
            setResults({});
            return;
        }
    }

    if (m_listings.isEmpty()) {
        setResults({});
        setStatusMessage(tr("No trader listings found."));
        return;
    }

    QVector<const Listing *> matched;
    for (const Listing &listing : m_listings)
        if (listing.item.contains(query, Qt::CaseInsensitive))
            matched.append(&listing);
    std::sort(matched.begin(), matched.end(), [](const Listing *a, const Listing *b) {
        int cmp = a->guild.compare(b->guild, Qt::CaseInsensitive);
        if (cmp != 0)
            return cmp < 0;
        cmp = a->guild.compare(b->guild, Qt::CaseSensitive);
        if (cmp != 0)
            return cmp < 0;
        cmp = a->item.compare(b->item, Qt::CaseInsensitive);
        if (cmp != 0)
            return cmp < 0;
        cmp = a->item.compare(b->item, Qt::CaseSensitive);
        if (cmp != 0)
            return cmp < 0;
        if (a->price != b->price)
            return a->price < b->price;
        if (a->amount != b->amount)
            return a->amount < b->amount;
        if (a->kioskId != b->kioskId)
            return a->kioskId < b->kioskId;
        return a->region < b->region;
    });

    QVariantList rows;
    rows.reserve(std::min<qsizetype>(matched.size(), 200));
    for (const Listing *listing : matched) {
        if (rows.size() >= 200)
            break;
        QVariantMap row;
        row.insert(QStringLiteral("item"), listing->item);
        row.insert(QStringLiteral("guild"), listing->guild);
        row.insert(QStringLiteral("npcs"), m_kioskNpcs.value(listing->kioskId));
        row.insert(QStringLiteral("kioskId"), listing->kioskId);
        row.insert(QStringLiteral("price"), formattedNumber(listing->price));
        row.insert(QStringLiteral("amount"), listing->amount);
        row.insert(QStringLiteral("region"), listing->region);
        rows << row;
    }

    setResults(rows);
    if (rows.isEmpty())
        setStatusMessage(tr("No matches."));
    else
        setStatusMessage({});
}
