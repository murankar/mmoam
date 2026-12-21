#include "addonindex.h"

#include "httpclient.h"
#include "installpaths.h"
#include "logging.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>

namespace {

// Every cached document is an envelope with the time it was fetched. A raw
// array is accepted as a hand-written fixture, but counts as stale.
QJsonValue readCache(const QString &path, qint64 *fetched) {
    *fetched = 0;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QJsonValue::Undefined;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (doc.isObject()) {
        *fetched = doc.object().value("fetched").toVariant().toLongLong();
        return doc.object().value("data");
    }
    if (doc.isArray()) return QJsonValue(doc.array());
    if (doc.isObject()) return QJsonValue(doc.object());
    return QJsonValue::Undefined;
}

bool saveCache(const QString &path, const QJsonValue &data) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QJsonObject envelope;
    envelope.insert("fetched", QDateTime::currentMSecsSinceEpoch());
    envelope.insert("data", data);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
           && file.write(QJsonDocument(envelope).toJson(QJsonDocument::Compact)) >= 0
           && file.commit();
}

QStringList strings(const QJsonValue &value) {
    QStringList out;
    if (value.isArray())
        for (const QJsonValue &item : value.toArray())
            if (!item.toString().isEmpty())
                out << item.toString();
    return out;
}


QVariantMap normalizeDetails(const QVariantMap &raw) {
    QVariantMap details = raw;
    details.insert("uid", raw.value("UID").toString());
    details.insert("downloadUrl", raw.value("UIDownload").toString());
    details.insert("md5", raw.value("UIMD5").toString());
    details.insert("dirs", strings(QJsonValue::fromVariant(raw.value("UIDir"))));
    return details;
}

} // namespace

AddonIndex::AddonIndex(const QString &cacheDir, const QString &baseUrl, QObject *parent)
    : QObject(parent),
      m_cacheDir(QDir::cleanPath(cacheDir.isEmpty() ? logging::cacheDir() : cacheDir)),
      m_baseUrl(qEnvironmentVariable("MMOAM_API_BASE").isEmpty()
                    ? (baseUrl.isEmpty() ? QStringLiteral("https://api.mmoui.com/v3/game/ESO") : baseUrl)
                    : qEnvironmentVariable("MMOAM_API_BASE")),
      m_http(new HttpClient(this)) {
    loadCache();
}

AddonIndex::~AddonIndex() = default;

QString AddonIndex::detailsPath(const QString &uid) const {
    return m_cacheDir + "/details/" + uid + ".json";
}

QVariantMap AddonIndex::parseAddon(const QJsonObject &object) const {
    QVariantMap addon;
    addon.insert("uid", object.value("UID").toString());
    addon.insert("name", object.value("UIName").toString());
    addon.insert("author", object.value("UIAuthorName").toString());
    addon.insert("version", object.value("UIVersion").toString());
    addon.insert("date", object.value("UIDate").toVariant().toLongLong());
    const QString categoryId = object.value("UICATID").toString();
    addon.insert("categoryId", categoryId);
    addon.insert("category", m_categoryTitles.value(categoryId));
    addon.insert("downloads", object.value("UIDownloadTotal").toVariant().toLongLong());
    addon.insert("monthly", object.value("UIDownloadMonthly").toVariant().toLongLong());
    addon.insert("favorites", object.value("UIFavoriteTotal").toVariant().toLongLong());
    addon.insert("dirs", strings(object.value("UIDir")));
    addon.insert("infoUrl", object.value("UIFileInfoURL").toString());
    addon.insert("installed", isInstalled(addon));
    return addon;
}

void AddonIndex::loadCache() {
    qint64 categoriesAt = 0;
    const QJsonValue cachedCategories = readCache(m_cacheDir + "/categories.json", &categoriesAt);
    if (cachedCategories.isArray()) {
        for (const QJsonValue &item : cachedCategories.toArray()) {
            const QJsonObject object = item.toObject();
            const QString id = object.value("UICATID").toString();
            m_categoryTitles.insert(id, object.value("UICATTitle").toString());
            QVariantMap category;
            category.insert("id", id);
            category.insert("title", object.value("UICATTitle").toString());
            category.insert("count", object.value("UICATFileCount").toVariant().toLongLong());
            m_categories << category;
        }
        emit categoriesChanged();
    }

    qint64 indexAt = 0;
    const QJsonValue cachedIndex = readCache(m_cacheDir + "/index.json", &indexAt);
    if (cachedIndex.isArray()) {
        m_addons.clear();
        m_addonsByUid.clear();
        for (const QJsonValue &item : cachedIndex.toArray()) {
            const QVariantMap addon = parseAddon(item.toObject());
            m_addons << addon;
            m_addonsByUid.insert(addon.value("uid").toString(), addon);
        }
        m_fetchedAt = indexAt;
        emit addonsChanged();
    }

    setStale(m_fetchedAt <= 0 || QDateTime::currentMSecsSinceEpoch() - m_fetchedAt > kMaxAgeMs);
    updateLastUpdated();
    setLoading(m_addons.isEmpty());
}

void AddonIndex::updateLastUpdated() {
    const QString value = m_fetchedAt > 0
                              ? QLocale().toString(QDateTime::fromMSecsSinceEpoch(m_fetchedAt), QLocale::ShortFormat)
                              : QString();
    if (m_lastUpdated != value) {
        m_lastUpdated = value;
        emit lastUpdatedChanged();
    }
}

void AddonIndex::setStale(bool stale) {
    if (m_stale != stale) {
        m_stale = stale;
        emit staleChanged();
    }
}

void AddonIndex::setLoading(bool loading) {
    if (m_loading != loading) {
        m_loading = loading;
        emit loadingChanged();
    }
}

void AddonIndex::setError(const QString &message) {
    if (m_error != message) {
        m_error = message;
        emit errorChanged();
    }
}

void AddonIndex::clearError() {
    setError(QString());
}

void AddonIndex::applyFetch(const QByteArray &indexJson, const QByteArray &categoriesJson) {
    const QJsonDocument indexDoc = QJsonDocument::fromJson(indexJson);
    const QJsonDocument categoriesDoc = QJsonDocument::fromJson(categoriesJson);
    if (!indexDoc.isArray() || !categoriesDoc.isArray()) {
        setError(tr("The add-on catalog response was invalid."));
        setLoading(false);
        emit refreshed(false);
        return;
    }

    QVariantList categories;
    QHash<QString, QString> titles;
    for (const QJsonValue &item : categoriesDoc.array()) {
        const QJsonObject object = item.toObject();
        const QString id = object.value("UICATID").toString();
        titles.insert(id, object.value("UICATTitle").toString());
        QVariantMap category;
        category.insert("id", id);
        category.insert("title", titles.value(id));
        category.insert("count", object.value("UICATFileCount").toVariant().toLongLong());
        categories << category;
    }

    QVariantList addons;
    QHash<QString, QVariantMap> byUid;
    for (const QJsonValue &item : indexDoc.array()) {
        const QVariantMap addon = parseAddon(item.toObject());
        addons << addon;
        byUid.insert(addon.value("uid").toString(), addon);
    }

    saveCache(m_cacheDir + "/categories.json", QJsonValue(categoriesDoc.array()));
    saveCache(m_cacheDir + "/index.json", QJsonValue(indexDoc.array()));

    m_categoryTitles = titles;
    m_categories = categories;
    m_addons = addons;
    m_addonsByUid = byUid;
    m_fetchedAt = QDateTime::currentMSecsSinceEpoch();
    emit categoriesChanged();
    emit addonsChanged();
    updateLastUpdated();
    setStale(false);
    setLoading(false);
    emit refreshed(true);
}

void AddonIndex::refresh() {
    if (m_refreshing)
        return;
    m_refreshing = true;
    emit refreshingChanged();
    setError(QString());
    qCInfo(logging::addons) << "refreshing the catalog from" << m_baseUrl;

    // Shared by both replies: their callbacks outlive this function.
    struct Fetch {
        QByteArray indexJson;
        QByteArray categoriesJson;
        QString failure;
        int remaining = 2;
        int generation = 0;
    };
    auto fetch = std::make_shared<Fetch>();
    fetch->generation = ++m_generation;
    auto done = [this, fetch] {
        if (fetch->generation != m_generation)
            return;
        if (--fetch->remaining > 0)
            return;
        m_refreshing = false;
        emit refreshingChanged();
        if (!fetch->failure.isEmpty()) {
            // Old data stays on screen; only the message changes.
            qCWarning(logging::addons) << "the catalog refresh failed:" << fetch->failure;
            setError(tr("Could not refresh the add-on catalog. Showing cached data.") + QStringLiteral(" ")
                     + fetch->failure);
            setLoading(false);
            emit refreshed(false);
            return;
        }
        applyFetch(fetch->indexJson, fetch->categoriesJson);
    };

    m_http->get(QUrl(m_baseUrl + "/filelist.json"), [this, fetch, done](const QByteArray &data, const QString &error) {
        if (fetch->generation != m_generation)
            return;
        if (!error.isEmpty())
            fetch->failure = error;
        fetch->indexJson = data;
        done();
    });
    m_http->get(QUrl(m_baseUrl + "/categorylist.json"), [this, fetch, done](const QByteArray &data, const QString &error) {
        if (fetch->generation != m_generation)
            return;
        if (!error.isEmpty() && fetch->failure.isEmpty())
            fetch->failure = error;
        fetch->categoriesJson = data;
        done();
    });
}

void AddonIndex::refreshIfStale() {
    if (stale())
        refresh();
}

bool AddonIndex::isInstalled(const QVariantMap &addon) const {
    for (const QVariant &entry : addon.value("dirs").toList())
        if (m_installedLower.contains(entry.toString().toLower()))
            return true;
    return false;
}

void AddonIndex::setInstalledFolders(const QStringList &folders) {
    if (m_installedFolders == folders)
        return;
    m_installedFolders = folders;
    m_installedLower.clear();
    for (const QString &folder : folders)
        m_installedLower.insert(folder.toLower());
    emit installedFoldersChanged();
    // The installed flag is baked into each row, so rebuild the rows too.
    if (!m_addons.isEmpty()) {
        for (int i = 0; i < m_addons.size(); ++i) {
            QVariantMap addon = m_addons.at(i).toMap();
            addon.insert("installed", isInstalled(addon));
            m_addons[i] = addon;
            m_addonsByUid.insert(addon.value("uid").toString(), addon);
        }
        emit addonsChanged();
    }
}

QVariantList AddonIndex::search(const QString &query, const QString &categoryId, int installedFilter) const {
    const QString needle = query.trimmed().toCaseFolded();
    QVariantList out;
    out.reserve(m_addons.size());
    for (const QVariant &entry : m_addons) {
        QVariantMap addon = entry.toMap();
        if (!needle.isEmpty() && !addon.value("name").toString().toCaseFolded().contains(needle)
            && !addon.value("author").toString().toCaseFolded().contains(needle))
            continue;
        if (!categoryId.isEmpty() && addon.value("categoryId").toString() != categoryId)
            continue;
        const bool installed = isInstalled(addon);
        if (installedFilter == 1 && !installed)
            continue;
        if (installedFilter == 2 && installed)
            continue;
        addon.insert("installed", installed);
        out << addon;
    }
    return out;
}

QVariantMap AddonIndex::addonFor(const QString &uid) const {
    return m_addonsByUid.value(uid);
}

void AddonIndex::requestDetails(const QString &uid,
                                std::function<void(const QVariantMap &, const QString &)> callback) {
    // The UID becomes part of a cache file name, so it must be a plain name.
    if (!installpaths::isSafeFileComponent(uid)) {
        callback(QVariantMap(), tr("Add-on details are unavailable for %1.").arg(uid));
        return;
    }
    qint64 fetched = 0;
    const QJsonValue cached = readCache(detailsPath(uid), &fetched);
    if ((cached.isObject() || cached.isArray()) && fetched > 0
        && QDateTime::currentMSecsSinceEpoch() - fetched <= kMaxAgeMs) {
        const QJsonArray saved = cached.isArray() ? cached.toArray() : QJsonArray{cached.toObject()};
        callback(saved.isEmpty() ? QVariantMap() : normalizeDetails(saved.first().toObject().toVariantMap()), QString());
        return;
    }

    m_http->get(QUrl(m_baseUrl + "/filedetails/" + uid + ".json"),
                [this, uid, callback](const QByteArray &data, const QString &error) {
                    if (!error.isEmpty()) {
                        callback(QVariantMap(), tr("Could not read add-on details for %1.").arg(uid) + QStringLiteral(" ") + error);
                        return;
                    }
                    const QJsonDocument doc = QJsonDocument::fromJson(data);
                    const QJsonArray array = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
                    if (array.isEmpty() || !array.first().isObject()) {
                        callback(QVariantMap(), tr("Add-on details are unavailable for %1.").arg(uid));
                        return;
                    }
                    const QJsonObject object = array.first().toObject();
                    const QVariantMap details = normalizeDetails(object.toVariantMap());
                    saveCache(detailsPath(uid), QJsonValue(QJsonObject::fromVariantMap(details)));
                    callback(details, QString());
                });
}

void AddonIndex::fetchBytes(const QUrl &url,
                            std::function<void(const QByteArray &, const QString &)> callback) {
    m_http->get(url, callback);
}
