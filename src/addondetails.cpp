#include "addondetails.h"

#include "addonindex.h"
#include "bbcode.h"
#include "translator.h"

#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QUrl>

namespace {

QString firstString(const QVariantMap &map, const QString &key) {
    const QVariant value = map.value(key);
    if (value.userType() == QMetaType::QVariantList) {
        const QVariantList list = value.toList();
        return list.isEmpty() ? QString() : list.first().toString();
    }
    return value.toString();
}

QString formattedDate(QLocale locale, qint64 timestamp) {
    if (timestamp <= 0)
        return QString();
    // The API has shipped both seconds and milliseconds in UIDate.
    const qint64 ms = timestamp > 100000000000LL ? timestamp : timestamp * 1000;
    return locale.toString(QDateTime::fromMSecsSinceEpoch(ms).date(), QLocale::ShortFormat);
}

} // namespace

AddonDetails::AddonDetails(AddonIndex *index, Translator *translator, QObject *parent)
    : QObject(parent), m_index(index), m_translator(translator) {
    // A date in the pane must follow a language switch like any other text.
    if (m_translator)
        connect(m_translator, &Translator::changed, this, &AddonDetails::reformatDate);
}

void AddonDetails::setOpen(bool open) {
    if (m_open == open)
        return;
    m_open = open;
    emit openChanged();
}

void AddonDetails::setLoading(bool loading) {
    if (m_loading == loading)
        return;
    m_loading = loading;
    emit detailChanged();
}

void AddonDetails::begin(const QString &uid, const QVariantMap &row, bool localOnly) {
    const int generation = ++m_generation;
    Q_UNUSED(generation) // The callbacks capture their own generation below.
    setOpen(true);
    m_uid = row.value(QStringLiteral("uid"), uid).toString();
    if (m_uid.isEmpty())
        m_uid = uid;
    m_key = row.value(QStringLiteral("key"), m_uid).toString();
    if (m_key.isEmpty())
        m_key = m_uid;
    m_error.clear();
    m_installed = localOnly || row.value(QStringLiteral("installed")).toBool();
    m_localOnly = localOnly;
    m_localDescription.clear();
    m_infoUrl = row.value(QStringLiteral("infoUrl")).toString();
    m_description.clear();
    m_changelog.clear();
    m_imageUrl.clear();

    if (localOnly) {
        m_name = row.value(QStringLiteral("title")).toString();
        m_author = row.value(QStringLiteral("author")).toString();
        m_version = row.value(QStringLiteral("installedVersion")).toString();
        m_downloads.clear();
        m_category.clear();
        m_timestamp = 0;
        m_localDescription = row.value(QStringLiteral("description")).toString();
        m_description = bbcode::toPlainText(m_localDescription);
    } else {
        m_name = row.value(QStringLiteral("name")).toString();
        m_author = row.value(QStringLiteral("author")).toString();
        m_version = row.value(QStringLiteral("version")).toString();
        m_downloads = row.value(QStringLiteral("downloads")).toString();
        m_category = row.value(QStringLiteral("category")).toString();
        m_timestamp = row.value(QStringLiteral("date")).toLongLong();
    }
    m_date = formattedDate(m_translator ? Translator::formatLocale(m_translator->language()) : QLocale::system(),
                           m_timestamp);
    emit detailChanged();

    setLoading(true);
    if (m_index && !m_uid.isEmpty()) {
        const int requested = m_generation;
        m_index->requestDetails(m_uid, [this, requested](const QVariantMap &details, const QString &error) {
            if (requested != m_generation)
                return;
            setLoading(false);
            if (!error.isEmpty()) {
                m_error = error;
                if (m_localOnly && m_description.isEmpty())
                    m_description = bbcode::toPlainText(m_localDescription);
                emit detailChanged();
                return;
            }
            applyDetails(details);
        });
    } else {
        setLoading(false);
    }
}

void AddonDetails::applyDetails(const QVariantMap &details) {
    const QString rawDescription = details.value(QStringLiteral("UIDescription")).toString();
    const QString rawChangelog = details.value(QStringLiteral("UIChangeLog")).toString();
    m_description = rawDescription.trimmed().isEmpty() ? bbcode::toPlainText(m_localDescription)
                                                       : bbcode::toPlainText(rawDescription);
    m_changelog = bbcode::toPlainText(rawChangelog);
    QString image = firstString(details, QStringLiteral("UIIMGs"));
    if (image.isEmpty())
        image = firstString(details, QStringLiteral("UIIMG_Thumbs"));
    m_imageUrl = image;
    const QString info = details.value(QStringLiteral("UIFileInfoURL")).toString();
    if (!info.isEmpty())
        m_infoUrl = info;
    if (!m_localOnly) {
        const QString name = details.value(QStringLiteral("UIName")).toString();
        const QString author = details.value(QStringLiteral("UIAuthorName")).toString();
        const QString version = details.value(QStringLiteral("UIVersion")).toString();
        const qint64 date = details.value(QStringLiteral("UIDate")).toLongLong();
        if (!name.isEmpty()) m_name = name;
        if (!author.isEmpty()) m_author = author;
        if (!version.isEmpty()) m_version = version;
        if (m_timestamp <= 0 && date > 0) {
            m_timestamp = date;
            m_date = formattedDate(m_translator ? Translator::formatLocale(m_translator->language())
                                                : QLocale::system(),
                                   m_timestamp);
        }
        const QString downloads = details.value(QStringLiteral("UIDownloadTotal")).toString();
        if (!downloads.isEmpty()) m_downloads = downloads;
        const QString category = details.value(QStringLiteral("UICATID")).toString();
        if (!category.isEmpty()) m_category = category;
    }
    m_error.clear();
    emit detailChanged();
}

void AddonDetails::openCatalog(const QString &uid, const QVariantMap &row) {
    begin(uid, row, false);
}

void AddonDetails::openInstalled(const QVariantMap &row, const QString &localDescription) {
    QVariantMap enriched = row;
    enriched.insert(QStringLiteral("description"), localDescription);
    begin(row.value(QStringLiteral("uid")).toString(), enriched, true);
}

void AddonDetails::close() {
    // Invalidate a pending reply: a pane closed before it arrives must not
    // reopen or replace what the next row shows.
    ++m_generation;
    setLoading(false);
    setOpen(false);
}

void AddonDetails::reformatDate() {
    const QString date = formattedDate(m_translator ? Translator::formatLocale(m_translator->language())
                                                    : QLocale::system(),
                                       m_timestamp);
    if (m_date != date) {
        m_date = date;
        emit detailChanged();
    }
}

void AddonDetails::showPreview(const QString &imagePath) {
    ++m_generation;
    setOpen(true);
    setLoading(false);
    m_uid = QStringLiteral("900");
    m_key = QStringLiteral("uid:900");
    m_error.clear();
    m_installed = false;
    m_localOnly = false;
    m_name = QStringLiteral("SkyUI");
    m_author = QStringLiteral("schlangster");
    m_version = QStringLiteral("5.2");
    m_downloads = QStringLiteral("184203");
    m_category = QStringLiteral("UI");
    m_timestamp = QDateTime::currentMSecsSinceEpoch();
    m_date = formattedDate(m_translator ? Translator::formatLocale(m_translator->language()) : QLocale::system(),
                           m_timestamp);
    m_infoUrl = QStringLiteral("https://www.esoui.com/info900");
    m_description = bbcode::toPlainText(
        QStringLiteral("[HEADER]About SkyUI[/HEADER]\r\n\r\na [B]better[/B] inventory "
                       "with [URL=https://www.esoui.com]sorting[/URL].\r\n"
                       "[LIST][*]Faster search[*]Item icons[/LIST]\r\n"
                       "[QUOTE]Made for Elder Scrolls Online[/QUOTE]\r\n"
                       "Visit [IMG]https://invalid.example/image.png[/IMG] for more."));
    m_changelog = bbcode::toPlainText(
        QStringLiteral("[LIST][*]5.2: [COLOR=gold]Updated[/COLOR] for the new patch[*]5.1: Fixed the bank view[/LIST]"));
    if (imagePath.trimmed().isEmpty()) {
        m_imageUrl.clear();
    } else {
        const QUrl url = QUrl::fromUserInput(imagePath, QDir::currentPath(), QUrl::AssumeLocalFile);
        m_imageUrl = url.isValid() ? url.toString() : QString();
    }
    emit detailChanged();
}
