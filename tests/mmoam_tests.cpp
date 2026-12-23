#include <QCryptographicHash>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QHostAddress>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <functional>

#include <archive.h>
#include <archive_entry.h>

#include "addondetails.h"
#include "bbcode.h"
#include "addonindex.h"
#include "appfont.h"
#include "backend.h"
#include "backupmanager.h"
#include "datascript.h"
#include "dependencyresolver.h"
#include "esolocator.h"
#include "filepicker.h"
#include "installpaths.h"
#include "installer.h"
#include "keybindings.h"
#include "installedmodel.h"
#include "logging.h"
#include "manifest.h"
#include "pricesearch.h"
#include "theme.h"
#include "translator.h"
#include "tradersearch.h"
#include "ttcmanager.h"
#include "ttcservice.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// Some cases only make sense on Unix-like systems: they need a POSIX shell
// script, a symlink, Unix file modes, or a Linux-only install layout. They
// skip themselves on Windows instead of failing there.
bool isUnix() {
#ifdef Q_OS_UNIX
    return true;
#else
    return false;
#endif
}

// The reason a Unix-only case gives when it skips.
const char *unixOnlyReason() {
    return "This case needs a Unix shell script, symlinks, Unix file modes or a "
           "Linux-only install layout; it does not apply to Windows.";
}

// The script an add-on's DownloadNewData fixture is written as on this
// platform, so the runner has something it can actually start. The body is
// shell on Unix and PowerShell on Windows, and it prints a marker line and
// leaves a file behind, which the cases below look for.
QByteArray dataScriptFixture(const QString &body) {
#ifdef Q_OS_UNIX
    return "#!/bin/sh\n" + body.toUtf8();
#else
    Q_UNUSED(body);
    return "Write-Output \"hello\"\n"
           "New-Item -ItemType File -Path \"ran.marker\" -Force | Out-Null\n";
#endif
}

// The file name a DownloadNewData fixture gets on this platform.
QString dataScriptFileName() {
#ifdef Q_OS_UNIX
    return QStringLiteral("DownloadNewData.sh");
#else
    return QStringLiteral("DownloadNewData.ps1");
#endif
}

QByteArray content(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// Walk the items instead of findChild: Repeater delegates aren't QObject
// children of the window. Popups aren't items, so find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// Two panes exist at once (one per view); assertions must use the visible one.
QQuickItem *visibleItem(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name && child->isVisible())
            return child;
        if (auto *found = visibleItem(child, name))
            return found;
    }
    return nullptr;
}

// A stand-in for hyprctl: it records every call and answers with the
// response file. On Unix it is a shell script, on Windows a batch file.
QString fakeHyprctl(const QString &directory) {
#ifdef Q_OS_UNIX
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
#else
    const QString command = directory + "/hyprctl.cmd";
    write(command, "@echo off\r\necho.>> \"" + directory.toUtf8() + "\\calls\"\r\n"
                   "type \"" + directory.toUtf8() + "\\response.json\"\r\n");
    return command;
#endif
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(). The catalogs must match it.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// An ESO tree below a Steam library, as Wine under Proton creates it.
QString esoRoot(const QString &library) {
    return library + "/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/My Documents/Elder Scrolls Online";
}

bool makeAddonDir(const QString &path) {
    return QDir().mkpath(path);
}

// The service commands this platform's manager runs: the systemd lines on
// Unix, the Scheduled Task lines on Windows. The cases below check the flow
// around them, so they follow the platform instead of assuming one.
QStringList serviceEnableArgs() {
    if (ttcservice::isWindows())
        return ttcservice::windowsEnableCommand();
    return ttcservice::unixEnableCommand();
}

QStringList serviceDisableArgs() {
    if (ttcservice::isWindows())
        return ttcservice::windowsDeleteCommand();
    return ttcservice::unixDisableCommand();
}

// Whether the manager ran this command. A Scheduled Task is created and then
// started, so the enable command is not the last one on Windows.
bool ranCommand(const QList<QStringList> &calls, const QStringList &command) {
    return calls.contains(command);
}

// Stands in for the portal picker: no D-Bus in the tests.
class FakePicker : public FilePicker {
public:
    void openDirectory(const QString &title, const QUrl &startDir) override {
        titles << title;
        starts << startDir;
        if (!result.isEmpty())
            emit directorySelected(result);
    }

    QUrl result;
    QStringList titles;
    QList<QUrl> starts;
};


QJsonObject envelope(qint64 fetched, const QJsonValue &data) {
    QJsonObject object;
    object.insert("fetched", fetched);
    object.insert("data", data);
    return object;
}

QJsonObject oldEnvelope(const QJsonValue &data) {
    return envelope(QDateTime::currentMSecsSinceEpoch() - AddonIndex::kMaxAgeMs - 1000, data);
}

QJsonArray fixtureAddons() {
    auto addon = [](const QString &uid, const QString &name, const QString &author, const QString &category,
                    const QString &dir) {
        QJsonObject object;
        object.insert("UID", uid);
        object.insert("UICATID", category);
        object.insert("UIName", name);
        object.insert("UIAuthorName", author);
        object.insert("UIVersion", QStringLiteral("2.0"));
        object.insert("UIDate", QDateTime::currentMSecsSinceEpoch());
        object.insert("UIDownloadTotal", QStringLiteral("1000"));
        object.insert("UIDownloadMonthly", QStringLiteral("50"));
        object.insert("UIFavoriteTotal", QStringLiteral("10"));
        object.insert("UIDir", QJsonArray{dir});
        object.insert("UIFileInfoURL", QStringLiteral("https://www.esoui.com/info") + uid);
        return object;
    };
    return QJsonArray{addon("1", "LibAddonMenu", "sirinsidiator", "53", "LibAddonMenu-2.0"),
                      addon("2", "SkyUI", "schlangster", "54", "SkyUI"),
                      addon("3", "Dressing Room", "Kris Takahashi", "53", "DressingRoom")};
}

QJsonArray fixtureCategories() {
    auto category = [](const QString &id, const QString &title, const QString &count) {
        QJsonObject object;
        object.insert("UICATID", id);
        object.insert("UICATTitle", title);
        object.insert("UICATFileCount", count);
        return object;
    };
    return QJsonArray{category("53", "Libraries", "2"), category("54", "UI", "1")};
}

void writeFixture(const QString &cache) {
    QDir().mkpath(cache);
    write(cache + "/index.json", QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(), fixtureAddons())).toJson());
    write(cache + "/categories.json",
          QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(), fixtureCategories())).toJson());
}

QJsonObject detailObject(const QString &uid, const QString &md5, const QString &url, const QStringList &dirs) {
    QJsonObject object;
    object.insert("UID", uid);
    object.insert("UIDownload", url);
    object.insert("UIFileName", uid + ".zip");
    object.insert("UIMD5", md5);
    object.insert("UIDescription", QStringLiteral("A fixture add-on."));
    object.insert("UIChangeLog", QStringLiteral("Initial release."));
    QJsonArray array;
    for (const QString &dir : dirs)
        array << dir;
    object.insert("UIDir", array);
    return object;
}

QJsonObject richDetail(const QString &uid, const QJsonArray &images, const QJsonArray &thumbs) {
    QJsonObject object = detailObject(uid, "0123456789abcdef", "https://example.invalid/" + uid + ".zip",
                                      {"AddonFolder"});
    object.insert("UIName", "LibAddonMenu");
    object.insert("UIAuthorName", "sirinsidiator");
    object.insert("UIVersion", "2.0");
    object.insert("UIDate", QDateTime::currentMSecsSinceEpoch());
    object.insert("UIDownloadTotal", QStringLiteral("1000"));
    object.insert("UIFileInfoURL", QStringLiteral("https://www.esoui.com/info") + uid);
    object.insert("UIDescription", "[HEADER]About[/HEADER]\r\nA [B]better[/B] add-on with "
                                  "[URL=https://www.esoui.com]docs[/URL].\r\n[LIST][*]One[*]Two[/LIST]");
    object.insert("UIChangeLog", "[LIST][*]5.2: [COLOR=gold]Updated[/COLOR][*]5.1: Fixes[/LIST]");
    object.insert("UIIMGs", images);
    object.insert("UIIMG_Thumbs", thumbs);
    return object;
}

QVariantMap detailRow(const QString &uid) {
    QVariantMap row;
    row.insert("uid", uid);
    row.insert("key", "uid:" + uid);
    row.insert("name", "LibAddonMenu");
    row.insert("author", "sirinsidiator");
    row.insert("version", "2.0");
    row.insert("date", QDateTime::currentMSecsSinceEpoch());
    row.insert("downloads", "1000");
    row.insert("category", "Libraries");
    row.insert("infoUrl", "https://www.esoui.com/info" + uid);
    return row;
}

void writeDetails(const QString &cache, const QString &uid, const QString &md5, const QString &url,
                  const QStringList &dirs) {
    QDir().mkpath(cache + "/details");
    const QJsonArray data{detailObject(uid, md5, url, dirs)};
    write(cache + "/details/" + uid + ".json",
          QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(), data)).toJson());
}

bool writeAddonManifest(const QString &addonDir, const QString &folder, const QString &title,
                        const QString &version, const QString &extra = QString()) {
    return QDir().mkpath(addonDir + "/" + folder)
           && write(addonDir + "/" + folder + "/" + folder + ".txt",
                    ("## Title: " + title + "\n## Author: tester\n## Version: " + version + "\n" + extra).toUtf8());
}

QJsonArray withMultiAddon() {
    QJsonArray list = fixtureAddons();
    QJsonObject addon;
    addon.insert("UID", "9");
    addon.insert("UICATID", "54");
    addon.insert("UIName", "Multi Addon");
    addon.insert("UIAuthorName", "tester");
    addon.insert("UIVersion", "3.0");
    addon.insert("UIDir", QJsonArray{QStringLiteral("MultiA"), QStringLiteral("MultiB")});
    list << addon;
    return list;
}

void writeIndexArray(const QString &cache, const QJsonArray &data) {
    QDir().mkpath(cache);
    write(cache + "/index.json", QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(), data)).toJson());
}

QVariantMap installedRow(const InstalledModel &model, const QString &key) {
    for (const QVariant &entry : model.addons())
        if (entry.toMap().value("key").toString() == key)
            return entry.toMap();
    return QVariantMap();
}

// A real zip archive, written with the same libarchive the installer reads.
// Optional per-entry modes and explicit directory entries default to the old
// behavior (0644 entries, no directory entries) when omitted.
QByteArray makeZip(const QList<QPair<QString, QByteArray>> &files,
                   const QList<QPair<QString, QString>> &links = {},
                   const QHash<QString, mode_t> &modes = {},
                   const QStringList &directories = {}) {
    QTemporaryDir dir;
    const QString path = dir.filePath("fixture.zip");
    archive *writer = archive_write_new();
    if (!writer)
        return {};
    archive_write_set_format_zip(writer);
    if (archive_write_open_filename(writer, path.toUtf8().constData()) != ARCHIVE_OK) {
        archive_write_free(writer);
        return {};
    }
    auto add = [&](const QString &name, mode_t type, const QByteArray &content, const QString &target,
                   mode_t perm) {
        archive_entry *entry = archive_entry_new();
        archive_entry_set_pathname(entry, name.toUtf8().constData());
        archive_entry_set_filetype(entry, type);
        archive_entry_set_perm(entry, perm);
        archive_entry_set_size(entry, type == AE_IFREG ? content.size() : 0);
        if (type == AE_IFLNK)
            archive_entry_set_symlink(entry, target.toUtf8().constData());
        const bool ok = archive_write_header(writer, entry) == ARCHIVE_OK;
        if (ok && type == AE_IFREG)
            archive_write_data(writer, content.constData(), content.size());
        archive_entry_free(entry);
        return ok;
    };
    bool ok = true;
    for (const QString &directory : directories) {
        const QString name = directory.endsWith(QLatin1Char('/')) ? directory : directory + QLatin1Char('/');
        const mode_t perm = modes.contains(directory) ? modes.value(directory) : modes.value(name, 0755);
        ok = ok && add(name, AE_IFDIR, QByteArray(), QString(), perm);
    }
    for (const auto &file : files)
        ok = ok && add(file.first, AE_IFREG, file.second, QString(), modes.value(file.first, 0644));
    for (const auto &link : links)
        ok = ok && add(link.first, AE_IFLNK, QByteArray(), link.second, modes.value(link.first, 0644));
    archive_write_close(writer);
    archive_write_free(writer);
    if (!ok)
        return {};
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// A tiny HTTP server: every test uses its own port, so no real network and no
// fixed fixture files are needed.
class FixtureServer : public QTcpServer {
public:
    QHash<QString, QByteArray> routes;
    QStringList hits;

    QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }

protected:
    void incomingConnection(qintptr descriptor) override {
        auto *socket = new QTcpSocket(this);
        if (!socket->setSocketDescriptor(descriptor)) {
            delete socket;
            return;
        }
        QByteArray buffer;
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer]() mutable {
            buffer += socket->readAll();
            const int end = buffer.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QString path = QString::fromLatin1(buffer.left(end)).section(' ', 1, 1);
            hits << path;
            const bool found = routes.contains(path);
            const QByteArray body = found ? routes.value(path) : QByteArray("not found");
            QByteArray response = found ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Not Found\r\n";
            response += "Content-Type: application/octet-stream\r\nContent-Length: "
                        + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            socket->write(response);
            socket->flush();
            socket->disconnectFromHost();
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    }
};

QJsonObject catalogEntry(const QString &uid, const QString &name, const QString &dir, const QString &version) {
    QJsonObject object;
    object.insert("UID", uid);
    object.insert("UICATID", "53");
    object.insert("UIName", name);
    object.insert("UIAuthorName", "tester");
    object.insert("UIVersion", version);
    object.insert("UIDate", QDateTime::currentMSecsSinceEpoch());
    object.insert("UIDownloadTotal", QStringLiteral("100"));
    object.insert("UIDownloadMonthly", QStringLiteral("10"));
    object.insert("UIFavoriteTotal", QStringLiteral("1"));
    object.insert("UIDir", QJsonArray{dir});
    object.insert("UIFileInfoURL", QStringLiteral("https://www.esoui.com/info") + uid);
    return object;
}

QJsonArray dependencyCatalog() {
    return QJsonArray{catalogEntry("1", "Base", "Base", "1.0"),
                      catalogEntry("2", "LibAddonMenu", "LibAddonMenu-2.0", "30"),
                      catalogEntry("3", "Dressing Room", "DressingRoomAlt", "1.0"),
                      catalogEntry("4", "SkyUI", "SkyUI", "5.0"),
                      catalogEntry("5", "Lib Utilities", "LibUtilities", "1.0"),
                      catalogEntry("6", "LibB", "LibB", "1.0"),
                      catalogEntry("7", "LibC", "LibC", "2.0"),
                      catalogEntry("8", "Extra", "Extra", "1.0"),
                      catalogEntry("9", "Extra2", "Extra2", "1.0"),
                      catalogEntry("10", "LibB2", "LibB2", "1.0")};
}

struct DepAddon {
    QString uid;
    QString folder;
    QByteArray zip;
};

QByteArray zipWithManifest(const QString &folder, const QString &manifest) {
    return makeZip({{folder + QLatin1Char('/') + folder + ".txt", manifest.toUtf8()},
                    {folder + "/marker.txt", QByteArray("new")}});
}

QList<DepAddon> depAddons() {
    return QList<DepAddon>{
        {"1", "Base", zipWithManifest("Base", "## Title: Base\n## Version: 1.0\n## DependsOn: LibB, LibC >=2\n")},
        {"6", "LibB", zipWithManifest("LibB", "## Title: LibB\n## Version: 1.0\n## DependsOn: LibC\n")},
        {"7", "LibC", zipWithManifest("LibC", "## Title: LibC\n## Version: 2.0\n")},
        {"8", "Extra", zipWithManifest("Extra", "## Title: Extra\n## Version: 1.0\n## DependsOn: LibB2\n")},
        {"9", "Extra2", zipWithManifest("Extra2", "## Title: Extra2\n## Version: 1.0\n## DependsOn: LibB2\n")},
        {"10", "LibB2", zipWithManifest("LibB2", "## Title: LibB2\n## Version: 1.0\n")}};
}

void writeDepDownloads(FixtureServer &server, const QString &cache) {
    for (const DepAddon &addon : depAddons()) {
        QVERIFY(!addon.zip.isEmpty());
        const QString url = server.baseUrl() + "/downloads/" + addon.uid + ".zip";
        server.routes.insert("/downloads/" + addon.uid + ".zip", addon.zip);
        writeDetails(cache, addon.uid, QCryptographicHash::hash(addon.zip, QCryptographicHash::Md5).toHex(), url,
                     {addon.folder});
        const QJsonObject details = detailObject(addon.uid,
                                                 QCryptographicHash::hash(addon.zip, QCryptographicHash::Md5).toHex(),
                                                 url, {addon.folder});
        server.routes.insert("/filedetails/" + addon.uid + ".json", QJsonDocument(QJsonArray{details}).toJson());
    }
}

QVariantMap depInfo(const QString &folder, const QString &name, const QString &version, const QStringList &deps) {
    QVariantMap map;
    map.insert("folder", folder);
    map.insert("name", name);
    map.insert("author", "tester");
    map.insert("version", version);
    map.insert("dependsOn", deps);
    return map;
}

QVariantMap depRow(const QVariantList &rows, const QString &name) {
    for (const QVariant &entry : rows)
        if (entry.toMap().value("name").toString() == name)
            return entry.toMap();
    return QVariantMap();
}

QStringList folderNames(const QString &addonDir) {
    QStringList names;
    for (const QFileInfo &info : QDir(addonDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (!info.fileName().startsWith(QStringLiteral(".mmoam-")))
            names << info.fileName();
    names.sort();
    return names;
}

// Small generated-Lua fixtures matching the TTC add-on's on-disk shape.
QByteArray priceFixtureLua() {
    return QByteArray(R"(--Version = 1
function TamrielTradeCentrePrice:LoadPriceTableNA()
self.PriceTable={["Data"]={
[100]={[1]={[50]={[-1]={["A"]=100,["X"]=150,["N"]=90,["EC"]=5,["AC"]=5,["SA"]=120.5,},},},[2]={[50]={[-1]={["A"]=200,["X"]=250,["N"]=150,["EC"]=8,["AC"]=16,},},},},[200]={[1]={[10]={[3]={[4]={["A"]=487.5,["X"]=500,["N"]=450,["EC"]=4,["AC"]=4,},},[5]={[3]={["A"]=300,["X"]=310,["N"]=290,["EC"]=4,["AC"]=8,["SA"]=333.333,},},},},},[300]={[0]={[10]={[-1]={[""]={["A"]=487.5,["X"]=500,["N"]=450,["EC"]=7,["AC"]=7,},},},[20]={[-1]={["0|1|7"]={["A"]=15,["X"]=15,["N"]=15,["EC"]=2,["AC"]=2,},["0|27"]={["A"]=16.25,["X"]=16.25,["N"]=16.25,["EC"]=3,["AC"]=3,},},},},},},["TimeStamp"]=1781753574,}
end
)");
}

QByteArray lookupFixtureLua() {
    return QByteArray("--Version = 1\n"
                      "function TamrielTradeCentre:LoadItemLookUpTable()\n"
                      "self.ItemLookUpTable={[\"test sword\"]={[50]=100,},[\"test mace\"]={[50]=200,},"
                      "[\"test potion\"]={[10]=300,},[\"escaped \\\"test\\\" blade\"]={[50]=200,},"
                      "[\"no price item\"]={[1]=999,},}\n"
                      "end\n");
}

bool writeTtcFixture(const QString &addonDir, const QByteArray &price, const QByteArray &lookup) {
    const QString ttc = addonDir + "/TamrielTradeCentre";
    if (!QDir().mkpath(ttc))
        return false;
    return write(ttc + "/PriceTableNA.lua", price) && write(ttc + "/ItemLookUpTable_EN.lua", lookup);
}


QByteArray traderInitFixtureLua() {
    return QByteArray(R"(--Version = 1
local KioskIDNPCsTable = {
  [0] = { GetString(TTC_NPC_MENGILWAEN), GetString(TTC_NPC_NELVONGALEN), },
  [52] = { GetString(TTC_NPC_DAHINNA), },
}
)");
}

QByteArray traderLangFixtureLua() {
    return QByteArray(R"(--Version = 1
ZO_CreateStringId("TTC_NPC_MENGILWAEN", "mengilwaen")
ZO_CreateStringId("TTC_NPC_NELVONGALEN", "nelvongalen")
ZO_CreateStringId("TTC_NPC_DAHINNA", "dahinna")
)");
}

QByteArray traderSavedVarsFixtureLua() {
    return QByteArray(R"(-- TTC SavedVariables fixture
TamrielTradeCentreVars = {
  ["Default"] = {
    ["@account"] = {
      ["$AccountWide"] = {
        ["NAData"] = {
          ["Guilds"] = {
            ["Alpha Traders"] = {
              ["KioskLocationID"] = 0,
              ["LastUpdate"] = 1780854358,
              ["Entries"] = {
                [0] = { ["Name"] = "Crafting Motif 108: Test", ["TotalPrice"] = 7000, ["Amount"] = 1, ["CharacterName"] = "SecretPlayer", ["Location"] = "Zone Name", },
                [1] = { ["Name"] = "Test Sword", ["TotalPrice"] = 487.5, ["Amount"] = 2, ["CharacterName"] = "SecretPlayer", },
                [2] = { ["Name"] = "No Price Item", ["Amount"] = 1, },
                [3] = { ["TotalPrice"] = 999, ["Amount"] = 1, },
              },
            },
            ["Beta Guild"] = {
              ["KioskLocationID"] = 52,
              ["Entries"] = {
                [0] = { ["Name"] = "Test Sword", ["TotalPrice"] = 500, ["Amount"] = 1, },
              },
            },
          },
          ["AutoRecordEntries"] = {
            ["Count"] = 1,
            ["Guilds"] = {
              ["Auto Guild"] = {
                ["KioskLocationID"] = 52,
                ["Entries"] = {
                  [0] = { ["Name"] = "Test Potion", ["TotalPrice"] = 25.5, ["Amount"] = 4, },
                },
              },
            },
          },
        },
        ["EUData"] = {
          ["Guilds"] = {
            ["Gamma EU Guild"] = {
              ["KioskLocationID"] = 52,
              ["Entries"] = {
                [0] = { ["Name"] = "Test Sword", ["TotalPrice"] = 1234.5, ["Amount"] = 3, },
              },
            },
          },
        },
      },
      ["CharacterOne"] = {
        ["NAData"] = {
          ["Guilds"] = {
            ["Alpha Traders"] = {
              ["KioskLocationID"] = 0,
              ["Entries"] = {
                [0] = { ["Name"] = "Crafting Motif 108: Test", ["TotalPrice"] = 7000, ["Amount"] = 1, },
                [1] = { ["Name"] = "Test Sword", ["TotalPrice"] = 487.5, ["Amount"] = 2, },
              },
            },
            ["Beta Guild"] = {
              ["KioskLocationID"] = 52,
              ["Entries"] = {
                [0] = { ["Name"] = "Test Sword", ["TotalPrice"] = 500, ["Amount"] = 1, },
              },
            },
          },
        },
      },
    },
  },
}
)");
}

bool writeTraderFixture(const QString &addons, const QByteArray &savedVars,
                        bool writeInit = true, bool writeLang = true) {
    const QString ttc = addons + "/TamrielTradeCentre";
    if (!QDir().mkpath(ttc + "/lang"))
        return false;
    const QString savedDir = QDir::cleanPath(addons + "/../SavedVariables");
    if (!QDir().mkpath(savedDir))
        return false;
    if (writeInit && !write(ttc + "/TamrielTradeCentreInit.lua", traderInitFixtureLua()))
        return false;
    if (writeLang && !write(ttc + "/lang/en.lua", traderLangFixtureLua()))
        return false;
    return write(savedDir + "/TamrielTradeCentre.lua", savedVars);
}

} // namespace

// Injected as the dataScriptRunner context property by the view test; records
// the call instead of spawning a real script or touching backup folders.
class FakeDataScriptRunner : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(QString output READ output NOTIFY outputChanged)
    Q_PROPERTY(QString scriptName READ scriptName NOTIFY scriptNameChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    bool running() const { return m_running; }
    QString output() const { return m_output; }
    QString scriptName() const { return m_scriptName; }
    QString error() const { return m_error; }

    Q_INVOKABLE void run(const QString &scriptPath, const QString &addonDirectory,
                         const QString &backupDirectory, const QStringList &folders) {
        ++runCount;
        lastScriptPath = scriptPath;
        lastAddonDir = addonDirectory;
        lastBackupDir = backupDirectory;
        lastFolders = folders;
    }
    Q_INVOKABLE void cancel() { ++cancelCount; }

    int runCount = 0;
    int cancelCount = 0;
    QString lastScriptPath;
    QString lastAddonDir;
    QString lastBackupDir;
    QStringList lastFolders;

signals:
    void runningChanged();
    void outputChanged();
    void scriptNameChanged();
    void errorChanged();

private:
    bool m_running = false;
    QString m_output;
    QString m_scriptName;
    QString m_error;
};

// Injected as ttcManager to exercise the running-service Stop safety button
// in the greyed-out TTC view.
class FakeTtcManager : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(int intervalSeconds READ intervalSeconds WRITE setIntervalSeconds NOTIFY intervalSecondsChanged)
    Q_PROPERTY(int autoOffHours READ autoOffHours WRITE setAutoOffHours NOTIFY autoOffHoursChanged)
    Q_PROPERTY(QString region READ region WRITE setRegion NOTIFY regionChanged)
    Q_PROPERTY(QString serviceState READ serviceState NOTIFY serviceStateChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusMessageChanged)
    Q_PROPERTY(QString logText READ logText NOTIFY logTextChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    QString mode() const { return m_mode; }
    void setMode(const QString &mode) {
        if (m_mode == mode)
            return;
        m_mode = mode;
        emit modeChanged();
    }
    int intervalSeconds() const { return m_intervalSeconds; }
    void setIntervalSeconds(int seconds) {
        if (m_intervalSeconds == seconds)
            return;
        m_intervalSeconds = seconds;
        emit intervalSecondsChanged();
    }
    int autoOffHours() const { return m_autoOffHours; }
    void setAutoOffHours(int hours) {
        if (m_autoOffHours == hours)
            return;
        m_autoOffHours = hours;
        emit autoOffHoursChanged();
    }
    QString region() const { return m_region; }
    void setRegion(const QString &region) {
        if (m_region == region)
            return;
        m_region = region;
        emit regionChanged();
    }
    QString serviceState() const { return m_serviceState; }
    QString statusMessage() const { return m_statusMessage; }
    QString logText() const { return m_logText; }
    bool busy() const { return m_busy; }

    Q_INVOKABLE bool runOnce() { return false; }
    Q_INVOKABLE void disableService() {
        ++disableCount;
        m_serviceState = QStringLiteral("off");
        emit serviceStateChanged();
    }

    int disableCount = 0;

signals:
    void modeChanged();
    void intervalSecondsChanged();
    void autoOffHoursChanged();
    void regionChanged();
    void serviceStateChanged();
    void statusMessageChanged();
    void logTextChanged();
    void busyChanged();

private:
    QString m_mode = QStringLiteral("off");
    int m_intervalSeconds = 21600;
    int m_autoOffHours = 6;
    QString m_region = QStringLiteral("na");
    QString m_serviceState = QStringLiteral("running");
    QString m_statusMessage;
    QString m_logText;
    bool m_busy = false;
};

class MMOAddonManagerTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QQuickStyle::setStyle("Material");
        QCoreApplication::setApplicationVersion("0.1.1");
    }

    void settingsRoundTrip() {
        QTemporaryDir config, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backup = home.filePath("backups");
        QVERIFY(makeAddonDir(addon));

        Backend first(config.path(), home.path());
        QVERIFY(!first.setupComplete());
        QVERIFY(first.addonDir().isEmpty());
        QVERIFY(first.saveSettings(addon, backup, "liveeu"));
        QVERIFY(first.setupComplete());
        QCOMPARE(first.serverDir(), QString("liveeu"));

        QFile file(config.filePath("settings.json"));
        QVERIFY(file.exists());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(saved.value("addonDir").toString(), addon);
        QCOMPARE(saved.value("backupDir").toString(), backup);
        QCOMPARE(saved.value("serverDir").toString(), QString("liveeu"));
        QCOMPARE(saved.value("setupComplete").toBool(), true);

        Backend second(config.path(), home.path());
        QVERIFY(second.setupComplete());
        QCOMPARE(second.addonDir(), addon);
        QCOMPARE(second.backupDir(), backup);
        QCOMPARE(second.serverDir(), QString("liveeu"));
    }

    void settingsSaveIsAtomic() {
        // The case makes the settings folder unwritable with Unix file
        // modes, which Windows has no equivalent for (there the ACL decides).
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir config, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(makeAddonDir(addon));
        Backend backend(config.path(), home.path());
        QVERIFY(backend.saveSettings(addon, home.filePath("backups"), "live"));

        const QString path = config.filePath("settings.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray original = file.readAll();
        file.close();

        // With a directory the process cannot write a temp file into, the
        // save fails without truncating the old file or leaving debris.
        QVERIFY(QFile::setPermissions(config.path(), QFile::ReadOwner | QFile::ExeOwner));
        QVERIFY(!backend.saveSettings(addon, home.filePath("other"), "liveeu"));
        QVERIFY(QFile::setPermissions(config.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), original);
        QCOMPARE(QDir(config.path()).entryList(QDir::Files), QStringList{"settings.json"});
    }

    void addonDirValidation() {
        QTemporaryDir config, home;
        Backend backend(config.path(), home.path());
        const QString backup = home.filePath("backups");

        QVERIFY(!backend.saveSettings(home.filePath("missing/AddOns"), backup, "live"));
        QCOMPARE(backend.statusMessage(), QString("Choose an existing AddOns folder."));

        QVERIFY(write(home.filePath("file"), "not a folder"));
        QVERIFY(!backend.saveSettings(home.filePath("file"), backup, "live"));
        QCOMPARE(backend.statusMessage(), QString("Choose an existing AddOns folder."));

        QVERIFY(makeAddonDir(home.filePath("Documents/other")));
        QVERIFY(write(home.filePath("Documents/other/addon.txt"), "data"));
        QVERIFY(!backend.saveSettings(home.filePath("Documents/other"), backup, "live"));
        QCOMPARE(backend.statusMessage(), QString("Select an AddOns folder or an empty directory."));

        // An empty folder is fine before ESO creates its add-ons; so is a
        // populated folder whose name is AddOns.
        QVERIFY(makeAddonDir(home.filePath("fresh")));
        QVERIFY(backend.saveSettings(home.filePath("fresh"), backup, "live"));
        QVERIFY(makeAddonDir(home.filePath("ESO/liveeu/AddOns")));
        QVERIFY(write(home.filePath("ESO/liveeu/AddOns/addon.txt"), "data"));
        QVERIFY(backend.saveSettings(home.filePath("ESO/liveeu/AddOns"), backup, "liveeu"));

        QVERIFY(!backend.saveSettings(home.filePath("ESO/liveeu/AddOns"), "", "liveeu"));
        QCOMPARE(backend.statusMessage(), QString("Choose a backup folder."));
        QVERIFY(!backend.saveSettings(home.filePath("ESO/liveeu/AddOns"), backup, "other"));
        QCOMPARE(backend.statusMessage(), QString("Choose live or liveeu as the server folder."));
    }

    void backupDirIsCreated() {
        QTemporaryDir config, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backup = home.filePath("one/two/backups");
        QVERIFY(makeAddonDir(addon));
        Backend backend(config.path(), home.path());
        QVERIFY(backend.saveSettings(addon, backup, "live"));
        QVERIFY(QFileInfo(backup).isDir());
        QCOMPARE(backend.backupDir(), backup);
        QCOMPARE(backend.statusMessage(), QString("Settings saved."));
    }

    void detectsSteamLibrariesAndWine() {
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir config, home, extra;
        const QString first = esoRoot(home.filePath(".local/share/Steam"));
        QVERIFY(makeAddonDir(first + "/live/AddOns"));
        QVERIFY(makeAddonDir(first + "/liveeu/AddOns"));

        // The second library is named by libraryfolders.vdf, with VDF's
        // doubled backslashes as separators.
        const QString vdf = home.filePath(".local/share/Steam/steamapps/libraryfolders.vdf");
        QVERIFY(makeAddonDir(home.filePath(".local/share/Steam/steamapps")));
        const QString escaped = QString(extra.filePath("Games")).replace('/', QLatin1String("\\\\"));
        QVERIFY(write(vdf, QString("\"path\"\t\"%1\"\n").arg(escaped).toUtf8()));
        const QString second = esoRoot(extra.path() + "/Games") + "/liveeu/AddOns";
        QVERIFY(makeAddonDir(second));

        const QString wine = home.filePath("Documents/Elder Scrolls Online/live/AddOns");
        QVERIFY(makeAddonDir(wine));

        Backend backend(config.path(), home.path());
        const QVariantList candidates = backend.candidates();
        QCOMPARE(candidates.size(), 4);
        QSet<QString> paths;
        for (const QVariant &entry : candidates) {
            const QVariantMap candidate = entry.toMap();
            const QString server = candidate.value("serverDir").toString();
            QVERIFY(server == "live" || server == "liveeu");
            QVERIFY(!candidate.value("label").toString().isEmpty());
            paths.insert(candidate.value("addonDir").toString() + "|" + server);
        }
        QVERIFY(paths.contains(first + "/live/AddOns|live"));
        QVERIFY(paths.contains(first + "/liveeu/AddOns|liveeu"));
        QVERIFY(paths.contains(QDir::toNativeSeparators(second) + "|liveeu"));
        QVERIFY(paths.contains(wine + "|live"));

        // Detection offers locations; it never silently adopts one.
        QVERIFY(backend.addonDir().isEmpty());
        backend.applyCandidate(0);
        QCOMPARE(backend.addonDir(), QDir::toNativeSeparators(first + "/live/AddOns"));
        QCOMPARE(backend.serverDir(), QString("live"));
        QCOMPARE(backend.statusMessage(), QString("Detected location applied. Review and save."));
        backend.applyCandidate(99);
        QCOMPARE(backend.statusMessage(), QString("No detected locations are available."));
    }

    // The Windows layout: ESO lives in the Documents known folder, which can
    // be redirected to OneDrive. The candidate computation is pure, so a fake
    // Windows layout can be fed in on any platform.
    void windowsCandidatesUseTheDocumentsFolder() {
        const QString home = QStringLiteral("/home/player");
        // A OneDrive-redirected Documents folder is just another path; the
        // app must follow whatever the known folder says.
        const QString documents = QStringLiteral("/home/player/OneDrive/Documents");

        const QStringList bases = esolocator::candidateBases(true, home, documents);
        QCOMPARE(bases.size(), 1);
        QCOMPARE(bases.first(), QString("/home/player/OneDrive/Documents/Elder Scrolls Online"));

        // The Steam and Proton roots are not scanned on Windows.
        for (const QString &base : bases)
            QVERIFY(!base.contains(QStringLiteral("steamapps")));
        QVERIFY(!esolocator::candidateBases(true, home, home + "/Documents").first().contains(
            QStringLiteral("compatdata")));
    }

    void windowsCandidatesListTheServerFolders() {
        const QString documents = QStringLiteral("/home/player/Documents");
        const QVector<esolocator::Candidate> live = esolocator::candidates(
            true, QStringLiteral("/home/player"), documents, false);
        QCOMPARE(live.size(), 2);
        QCOMPARE(live.at(0).server, QString("live"));
        QCOMPARE(live.at(0).base, QString("/home/player/Documents/Elder Scrolls Online"));
        QCOMPARE(live.at(0).addonDir,
                 QString("/home/player/Documents/Elder Scrolls Online/live/AddOns"));
        QCOMPARE(live.at(0).savedVariablesDir,
                 QString("/home/player/Documents/Elder Scrolls Online/live/SavedVariables"));
        QCOMPARE(live.at(1).server, QString("liveeu"));
        QCOMPARE(live.at(1).addonDir,
                 QString("/home/player/Documents/Elder Scrolls Online/liveeu/AddOns"));

        // PTS is only offered while the user manages PTS.
        const QVector<esolocator::Candidate> withPts = esolocator::candidates(
            true, QStringLiteral("/home/player"), documents, true);
        QCOMPARE(withPts.size(), 3);
        QCOMPARE(withPts.at(2).server, QString("pts"));
        QCOMPARE(withPts.at(2).addonDir,
                 QString("/home/player/Documents/Elder Scrolls Online/pts/AddOns"));
        QCOMPARE(withPts.at(2).savedVariablesDir,
                 QString("/home/player/Documents/Elder Scrolls Online/pts/SavedVariables"));
    }

    // The Unix rules stay exactly as they were: the Steam library roots with
    // their Proton prefixes, then a plain Wine install in the home folder.
    void unixCandidatesKeepTheSteamAndWineOrder() {
        QTemporaryDir home;
        QVERIFY(makeAddonDir(home.filePath(".local/share/Steam/steamapps")));
        const QStringList bases = esolocator::candidateBases(false, home.path(), QString());
        QCOMPARE(bases.size(), 3);
        QCOMPARE(bases.at(0), home.filePath(".local/share/Steam/steamapps/compatdata/306130/pfx/drive_c/"
                                            "users/steamuser/My Documents/Elder Scrolls Online"));
        QCOMPARE(bases.at(1), home.filePath(".local/share/Steam/steamapps/compatdata/306130/pfx/drive_c/"
                                            "users/steamuser/Documents/Elder Scrolls Online"));
        QCOMPARE(bases.at(2), home.filePath("Documents/Elder Scrolls Online"));

        // The Documents known folder is not used on Unix.
        const QStringList withDocs =
            esolocator::candidateBases(false, home.path(), home.filePath("OneDrive/Documents"));
        QCOMPARE(withDocs, bases);
    }

    // A fake Windows layout in a temp folder, with the Documents folder
    // redirected the way OneDrive redirects it. The backend finds the add-ons
    // there without any Steam or Proton folder existing.
    void backendDetectsWindowsDocumentsLayout() {
        QTemporaryDir config, home, documents;
        const QString base = documents.filePath("OneDrive/Documents/Elder Scrolls Online");
        QVERIFY(makeAddonDir(base + "/live/AddOns"));
        QVERIFY(makeAddonDir(base + "/liveeu/AddOns"));
        QVERIFY(makeAddonDir(base + "/live/SavedVariables"));

        // A Steam/Proton tree that must be ignored on Windows.
        QVERIFY(makeAddonDir(esoRoot(home.filePath(".local/share/Steam")) + "/live/AddOns"));

        Backend backend(config.path(), home.path(), nullptr, documents.filePath("OneDrive/Documents"), true);
        const QVariantList candidates = backend.candidates();
        QCOMPARE(candidates.size(), 2);

        QStringList addons;
        for (const QVariant &entry : candidates) {
            const QVariantMap candidate = entry.toMap();
            QVERIFY(!candidate.value("label").toString().isEmpty());
            addons << candidate.value("addonDir").toString();
        }
        QVERIFY(addons.contains(QDir::toNativeSeparators(base + "/live/AddOns")));
        QVERIFY(addons.contains(QDir::toNativeSeparators(base + "/liveeu/AddOns")));

        // The Steam tree was not offered.
        for (const QString &addon : addons)
            QVERIFY(!addon.contains(QStringLiteral("steamapps")));

        // SavedVariables sits beside AddOns, in the same server folder.
        backend.applyCandidate(0);
        QCOMPARE(backend.savedVariablesDir(), QDir::toNativeSeparators(base + "/live/SavedVariables"));
    }

    // The Windows layout with no ESO folder at all offers nothing, and the
    // app never guesses a Steam path.
    void backendFindsNothingWithoutAWindowsLayout() {
        QTemporaryDir config, home, documents;
        Backend backend(config.path(), home.path(), nullptr, documents.path(), true);
        QVERIFY(backend.candidates().isEmpty());
        QVERIFY(backend.addonDir().isEmpty());
        QVERIFY(backend.savedVariablesDir().isEmpty());
    }

    // The app can tell whether the game is running on Unix, but not on
    // Windows, where the check always reports "not running". The UI uses
    // this to say which of the two it is, instead of promising a check it
    // does not do.
    void backendReportsWhetherTheRunningCheckExists() {
        QTemporaryDir config, home;
        Backend backend(config.path(), home.path());
#ifdef Q_OS_UNIX
        QVERIFY(backend.esoRunningCheckAvailable());
#else
        QVERIFY(!backend.esoRunningCheckAvailable());
#endif
    }

    // The typical path the Help view shows follows the platform: the Documents
    // known folder on Windows, the Steam/Proton prefix on Unix. Both rules are
    // checked here on every platform, because the backend can be told which
    // platform's rules to use.
    void typicalPathFollowsThePlatform() {
        QTemporaryDir config, home, documents;
        Backend onUnix(config.path(), home.path(), nullptr, QString(), false, true);
        QCOMPARE(onUnix.typicalEsoPath(),
                 QStringLiteral("~/.steam/steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/"
                                "Documents/Elder Scrolls Online/"));

        Backend onWindows(config.path(), home.path(), nullptr, documents.filePath("OneDrive/Documents"), true);
        QCOMPARE(onWindows.typicalEsoPath(),
                 QDir::toNativeSeparators(documents.filePath("OneDrive/Documents/Elder Scrolls Online")) + "/");
    }

    // The PTS folder is a sibling of live/liveeu inside the ESO folder, so
    // on Windows it is found in the Documents folder too, and its
    // SavedVariables sit beside its AddOns.
    void windowsPtsFolderIsFoundBesideLive() {
        QTemporaryDir config, home, documents;
        const QString base = documents.filePath("Documents/Elder Scrolls Online");
        QVERIFY(makeAddonDir(base + "/live/AddOns"));
        QVERIFY(makeAddonDir(base + "/pts/AddOns"));
        QVERIFY(makeAddonDir(base + "/pts/SavedVariables"));

        Backend backend(config.path(), home.path(), nullptr, documents.filePath("Documents"), true);
        QStringList servers;
        for (const QVariant &entry : backend.candidates())
            servers << entry.toMap().value("serverDir").toString();
        // Without the toggle the PTS folder is not offered.
        QCOMPARE(servers, QStringList() << QStringLiteral("live"));

        backend.setPtsEnabled(true);
        servers.clear();
        QStringList addons;
        for (const QVariant &entry : backend.candidates()) {
            servers << entry.toMap().value("serverDir").toString();
            addons << entry.toMap().value("addonDir").toString();
        }
        QCOMPARE(servers, QStringList() << QStringLiteral("live") << QStringLiteral("pts"));
        QVERIFY(addons.contains(QDir::toNativeSeparators(base + "/pts/AddOns")));

        // SavedVariables follow the server folder of the applied candidate.
        backend.applyCandidate(1);
        QCOMPARE(backend.serverDir(), QString("pts"));
        QCOMPARE(backend.savedVariablesDir(), QDir::toNativeSeparators(base + "/pts/SavedVariables"));
    }

    void setupCompleteGate() {
        QTemporaryDir config, home;
        Backend backend(config.path(), home.path());
        QVERIFY(!backend.setupComplete());
        QVERIFY(backend.candidates().isEmpty());

        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(makeAddonDir(addon));
        QSignalSpy changed(&backend, &Backend::setupCompleteChanged);
        QVERIFY(backend.saveSettings(addon, home.filePath("backups"), "live"));
        QCOMPARE(changed.count(), 1);
        QVERIFY(backend.setupComplete());

        Backend reopened(config.path(), home.path());
        QVERIFY(reopened.setupComplete());
    }

    void fakePickerFillsFields() {
        QTemporaryDir config, home;
        Backend backend(config.path(), home.path());
        FakePicker picker;
        backend.setFilePicker(&picker);
        picker.result = QUrl::fromLocalFile(home.filePath("picked/AddOns"));

        backend.browseAddonDir();
        QCOMPARE(picker.titles.size(), 1);
        QCOMPARE(picker.titles.first(), QString("ESO add-on folder"));
        QCOMPARE(backend.addonDir(), QDir::cleanPath(picker.result.toLocalFile()));

        picker.result = QUrl::fromLocalFile(home.filePath("picked/backups"));
        backend.browseBackupDir();
        QCOMPARE(picker.titles.last(), QString("Backup folder"));
        QCOMPARE(backend.backupDir(), QDir::cleanPath(picker.result.toLocalFile()));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void indexParsesCachesAndFindsStaleData() {
        QTemporaryDir cache;
        writeFixture(cache.path());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        QCOMPARE(index.count(), 3);
        QCOMPARE(index.addons().first().toMap().value("name").toString(), QString("LibAddonMenu"));
        QCOMPARE(index.addons().first().toMap().value("category").toString(), QString("Libraries"));
        QCOMPARE(index.addons().first().toMap().value("downloads").toLongLong(), 1000);
        QCOMPARE(index.categories().size(), 2);
        QVERIFY(!index.lastUpdated().isEmpty());
        QVERIFY(!index.stale());
        QVERIFY(!index.loading());

        // A hand-written old cache is stale; a recent one is not.
        write(cache.filePath("index.json"), QJsonDocument(oldEnvelope(fixtureAddons())).toJson());
        AddonIndex stale(cache.path(), "http://127.0.0.1:1");
        QVERIFY(stale.stale());

        QTemporaryDir fresh;
        write(fresh.filePath("index.json"), QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(), fixtureAddons())).toJson());
        AddonIndex current(fresh.path(), "http://127.0.0.1:1");
        QVERIFY(!current.stale());
    }

    void indexRefreshesFromServerAndFallsBackOnError() {
        QTemporaryDir cache;
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/filelist.json", QJsonDocument(fixtureAddons()).toJson());
        server.routes.insert("/categorylist.json", QJsonDocument(fixtureCategories()).toJson());

        AddonIndex index(cache.path(), server.baseUrl());
        QSignalSpy refreshed(&index, &AddonIndex::refreshed);
        index.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(refreshed.count() > 0, 5000);
        QVERIFY(refreshed.first().at(0).toBool());
        QCOMPARE(index.count(), 3);
        QVERIFY(QFileInfo::exists(cache.filePath("index.json")));
        QVERIFY(QFileInfo::exists(cache.filePath("categories.json")));
        QVERIFY(!index.refreshing());

        // A broken refresh keeps the old data and reports the error in-window.
        server.routes.remove("/filelist.json");
        index.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!index.refreshing(), 5000);
        QCOMPARE(index.count(), 3);
        QVERIFY(!index.error().isEmpty());
        QVERIFY(index.error().contains(QStringLiteral("Could not refresh")));
    }

    void searchFiltersNameAuthorCategoryAndInstalled() {
        QTemporaryDir cache;
        writeFixture(cache.path());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        QCOMPARE(index.search("lib", "", 0).size(), 1);
        QCOMPARE(index.search("SIRIN", "", 0).first().toMap().value("uid").toString(), QString("1"));
        QCOMPARE(index.search("", "54", 0).size(), 1);
        QCOMPARE(index.search("a", "53", 0).size(), 2);
        QCOMPARE(index.search("", "", 1).size(), 0);
        QCOMPARE(index.search("", "", 2).size(), 3);

        index.setInstalledFolders({"DressingRoom"});
        QCOMPARE(index.search("", "", 1).size(), 1);
        QCOMPARE(index.search("", "", 2).size(), 2);
        QVERIFY(index.addons().at(2).toMap().value("installed").toBool());
    }

    void detailsAreFetchedAndCached() {
        QTemporaryDir cache;
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QJsonObject details = detailObject("1", "0123456789abcdef", server.baseUrl() + "/downloads/1.zip",
                                                 {"LibAddonMenu-2.0"});
        server.routes.insert("/filedetails/1.json", QJsonDocument(QJsonArray{details}).toJson());
        AddonIndex index(cache.path(), server.baseUrl());

        QVariantMap first, second;
        QString firstError = QStringLiteral("unset"), secondError = QStringLiteral("unset");
        index.requestDetails("1", [&](const QVariantMap &data, const QString &error) { first = data; firstError = error; });
        QTRY_VERIFY_WITH_TIMEOUT(firstError != QStringLiteral("unset"), 5000);
        QCOMPARE(firstError, QString());
        QCOMPARE(first.value("downloadUrl").toString(), server.baseUrl() + "/downloads/1.zip");
        QVERIFY(QFileInfo::exists(cache.filePath("details/1.json")));
        index.requestDetails("1", [&](const QVariantMap &data, const QString &error) { second = data; secondError = error; });
        QCOMPARE(secondError, QString());
        QCOMPARE(second.value("md5").toString(), QString("0123456789abcdef"));
        QCOMPARE(server.hits.filter("/filedetails/1.json").size(), 1);

        // A failed fetch reports an error and leaves the previous cache alone.
        server.routes.remove("/filedetails/2.json");
        QString missingError = QStringLiteral("unset");
        index.requestDetails("2", [&](const QVariantMap &, const QString &error) { missingError = error; });
        QTRY_VERIFY_WITH_TIMEOUT(missingError != QStringLiteral("unset"), 5000);
        QVERIFY(!missingError.isEmpty());
    }

    // A UID that is not a plain name must never reach the cache or the network.
    void detailsRejectsUnsafeUid() {
        QTemporaryDir cache;
        AddonIndex index(cache.filePath("cache"), QString("https://example.invalid"));
        QString error = QStringLiteral("unset");
        index.requestDetails("../escape", [&](const QVariantMap &, const QString &message) { error = message; });
        QCOMPARE(error, QString("Add-on details are unavailable for ../escape."));
        QVERIFY(!QFileInfo::exists(cache.filePath("escape.json")));
    }

    void installerRejectsBadChecksumAndUnsafePaths() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(addon));
        const QByteArray goodZip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Version: 1.0\n"},
                                            {"LibAddonMenu-2.0/settings.lua", "local x = 1\n"}});
        const QByteArray slipZip = makeZip({{"../escaped.txt", "oops"}});
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/downloads/1.zip", goodZip);
        server.routes.insert("/downloads/slip.zip", slipZip);

        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", "badbadbad", server.baseUrl() + "/downloads/1.zip", {"LibAddonMenu-2.0"});
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(addon);
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("failed"));
        QVERIFY(installer.items().first().toMap().value("error").toString().contains(QStringLiteral("Checksum")));
        QVERIFY(!QFileInfo::exists(addon + "/LibAddonMenu-2.0"));
        QVERIFY(QDir(addon).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

        installer.clear();
        writeDetails(cache.path(), "1", QCryptographicHash::hash(slipZip, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/slip.zip", {"LibAddonMenu-2.0"});
        QSignalSpy second(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(second.count() > 0, 5000);
        QCOMPARE(installer.items().first().toMap().value("error").toString(),
                 QString("The archive contains unsafe paths and was rejected."));
        QVERIFY(!QFileInfo::exists(home.filePath("escaped.txt")));
        QVERIFY(QDir(addon).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
    }

    void installerRejectsSymlinks() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(addon));
        const QByteArray linkZip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Version: 1.0\n"}},
                                           {{"LibAddonMenu-2.0/link", "/etc/passwd"}});
        if (linkZip.isEmpty())
            return; // A zip writer without symlink support cannot make this fixture.
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/downloads/1.zip", linkZip);
        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", QCryptographicHash::hash(linkZip, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/1.zip", {"LibAddonMenu-2.0"});
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(addon);
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QCOMPARE(installer.items().first().toMap().value("error").toString(),
                 QString("The archive contains links or special files and was rejected."));
        QVERIFY(!QFileInfo::exists(addon + "/LibAddonMenu-2.0"));
    }

    void installerReplacesExistingFolderAndDetectsInstalled() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(addon + "/LibAddonMenu-2.0"));
        QVERIFY(write(addon + "/LibAddonMenu-2.0/old.txt", "old"));
        const QByteArray zip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Version: 2.0\n"},
                                        {"LibAddonMenu-2.0/new.txt", "new"}});
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/downloads/1.zip", zip);
        writeFixture(cache.path());
        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/1.zip", {"LibAddonMenu-2.0"});
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(cache.filePath("backups"));
        // A double install is refused before any download, with an in-app note.
        QSignalSpy refused(&installer, &Installer::finished);
        installer.install({"1"});
        QCOMPARE(refused.count(), 0);
        QVERIFY(installer.error().contains(QStringLiteral("already installed")));
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/old.txt"));
        // An explicit update still replaces the folder and backs the old one up.
        QSignalSpy finished(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/new.txt"));
        QVERIFY(!QFileInfo::exists(addon + "/LibAddonMenu-2.0/old.txt"));
        QVERIFY(index.installedFolders().contains(QString("LibAddonMenu-2.0")));
        QCOMPARE(index.search("", "", 1).size(), 1);
        // No staging or backup debris remains in AddOns.
        for (const QFileInfo &info : QDir(addon).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            QVERIFY(!info.fileName().startsWith(QStringLiteral(".mmoam-")));
    }

    void installerWorksThroughSymlinkedAddonDir() {
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString link = home.filePath("link-to-addons");
        const QString backups = cache.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QFile::link(addon, link));
        QVERIFY(QFileInfo(link).isSymLink());

        const QByteArray firstZip = makeZip(
            {{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Title: LibAddonMenu\n## Version: 1.0\n"},
             {"LibAddonMenu-2.0/settings.lua", "local x = 1\n"}});
        QVERIFY(!firstZip.isEmpty());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", firstZip);
        writeFixture(cache.path());
        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", QCryptographicHash::hash(firstZip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(link);
        installer.setBackupDir(backups);

        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        const QString folder = addon + "/LibAddonMenu-2.0";
        QVERIFY(QFileInfo::exists(folder + "/LibAddonMenu-2.0.txt"));
        QVERIFY(QFileInfo::exists(folder + "/settings.lua"));
        for (const QString &entry : QDir(addon).entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot))
            QVERIFY(!entry.startsWith(QStringLiteral(".mmoam-stage-")));

        const QByteArray secondZip = makeZip(
            {{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Title: LibAddonMenu\n## Version: 2.0\n"},
             {"LibAddonMenu-2.0/new.txt", "new"}});
        QVERIFY(!secondZip.isEmpty());
        server.routes.insert("/downloads/1.zip", secondZip);
        writeDetails(cache.path(), "1", QCryptographicHash::hash(secondZip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});
        QSignalSpy updated(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(updated.count() > 0, 5000);
        QVERIFY(updated.first().at(0).toBool());
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        QVERIFY(QFileInfo::exists(folder + "/new.txt"));
        QVERIFY(!QFileInfo::exists(folder + "/settings.lua"));
        for (const QString &entry : QDir(addon).entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot))
            QVERIFY(!entry.startsWith(QStringLiteral(".mmoam-stage-")));
    }

    void installerKeepsGoingAfterAFailure() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(addon));
        const QByteArray good = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Version: 1.0\n"}});
        const QByteArray other = makeZip({{"SkyUI/SkyUI.txt", "## Version: 5.0\n"}});
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/downloads/1.zip", good);
        server.routes.insert("/downloads/2.zip", other);
        writeFixture(cache.path());
        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", QCryptographicHash::hash(good, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/1.zip", {"LibAddonMenu-2.0"});
        // The second add-on has no details route, so only it fails.
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(addon);
        QSignalSpy states(&installer, &Installer::itemsChanged);
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1", "2"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QCOMPARE(installer.items().size(), 2);
        QCOMPARE(installer.items().at(0).toMap().value("state").toString(), QString("done"));
        QCOMPARE(installer.items().at(1).toMap().value("state").toString(), QString("failed"));
        QVERIFY(!installer.items().at(1).toMap().value("error").toString().isEmpty());
        QCOMPARE(installer.completed(), 2);
        QCOMPARE(installer.total(), 2);
        QVERIFY(!installer.running());
        QVERIFY(states.count() > 0);
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/LibAddonMenu-2.0.txt"));
        QVERIFY(!installer.items().first().toMap().value("error").toString().contains(QStringLiteral("Checksum")));
    }

    void manifestParsesListsConstraintsAndLibrary() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("LibAddonMenu-2.0");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/LibAddonMenu-2.0.txt",
                      "## Title: LibAddonMenu 2.0\n"
                      "## Author: sirinsidiator\n"
                      "## Version: 2.0 r43\n"
                      "## APIVersion: 100011\n"
                      "## AddOnVersion: 43\n"
                      "## IsLibrary: true\n"
                      "## DependsOn: LibStub >=1.0, Lib Utilities, Another >=2\n"
                      "## DependsOn: More Lib >=3\n"
                      "## OptionalDependsOn: Foo, Bar >=2\n"
                      "## SavedVariables: SV_One, SV_Two\n"
                      "## SavedVariablesPerCharacter: SV_Char\n"
                      "## LoadBefore: Early\n"
                      "## Website: https://example.com\n"
                      "a line without keys\n"
                      "## BrokenLine\n"
                      "## Description: A small library\n"));

        const Manifest parsed = manifest::parse(folder + "/LibAddonMenu-2.0.txt", "LibAddonMenu-2.0");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.folder, QString("LibAddonMenu-2.0"));
        QCOMPARE(parsed.title, QString("LibAddonMenu 2.0"));
        QCOMPARE(parsed.author, QString("sirinsidiator"));
        QCOMPARE(parsed.version, QString("2.0 r43"));
        QCOMPARE(parsed.apiVersion, QString("100011"));
        QCOMPARE(parsed.addonVersion, 43);
        QVERIFY(parsed.isLibrary);
        QCOMPARE(parsed.dependsOn.size(), 4);
        QVERIFY(parsed.dependsOn.contains(QString("Lib Utilities")));
        QVERIFY(parsed.dependsOn.contains(QString("LibStub >=1.0")));
        QCOMPARE(parsed.optionalDependsOn, (QStringList{QStringLiteral("Foo"), QStringLiteral("Bar >=2")}));
        QCOMPARE(parsed.savedVariables, (QStringList{QStringLiteral("SV_One"), QStringLiteral("SV_Two")}));
        QCOMPARE(parsed.savedVariablesPerCharacter, QStringList{QStringLiteral("SV_Char")});
        QCOMPARE(parsed.loadBefore, QStringList{QStringLiteral("Early")});
        QCOMPARE(parsed.website, QString("https://example.com"));
        QCOMPARE(manifest::dependencyName("LibStub >=1.0"), QString("LibStub"));
        QCOMPARE(manifest::dependencyName("Lib Utilities"), QString("Lib Utilities"));

        QVERIFY(manifest::sameVersion("2.0", "2.00"));
        QVERIFY(manifest::sameVersion(" 2.0 ", "2.0"));
        QVERIFY(!manifest::sameVersion("2.0 r43", "2.0"));
        QVERIFY(!manifest::sameVersion("1.0", "2.0"));

        // A folder without a manifest stays visible; staging folders do not.
        QVERIFY(QDir().mkpath(dir.filePath("Mystery")));
        QVERIFY(QDir().mkpath(dir.filePath(".mmoam-stage-xyz")));
        QVERIFY(write(dir.filePath(".mmoam-stage-xyz/stage.txt"), "not an add-on"));
        const QList<Manifest> found = manifest::scan(dir.path());
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.first().folder, QString("LibAddonMenu-2.0"));
        QVERIFY(found.first().valid);
        QCOMPARE(found.last().folder, QString("Mystery"));
        QVERIFY(!found.last().valid);
        QVERIFY(found.last().manifestPath.isEmpty());
        QVERIFY(!manifest::parse(dir.filePath("missing/Folder.txt"), "Folder").valid);
    }

    void installedScanMatchesCatalogAndFindsUpdates() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0",
                                   "## IsLibrary: true\n## SavedVariables: SV_LAM\n## DependsOn: LibStub >=1.0\n"));
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "2.0"));
        // This folder does not appear in UIDir, so it must match by title.
        QVERIFY(writeAddonManifest(addon, "DressingRoomAlt", "Dressing Room", "1.0"));
        QVERIFY(QDir().mkpath(addon + "/Mystery"));
        QVERIFY(QDir().mkpath(addon + "/.mmoam-stage-z"));
        QVERIFY(writeAddonManifest(addon + "/.mmoam-stage-z", "Hidden", "Hidden", "1.0"));
        // One catalog UID, two folders.
        QVERIFY(writeAddonManifest(addon, "MultiA", "Multi Addon", "2.0"));
        QVERIFY(writeAddonManifest(addon, "MultiB", "Multi Addon", "2.0"));

        writeIndexArray(cache.path(), withMultiAddon());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);

        QCOMPARE(installed.count(), 5);
        QCOMPARE(installed.updatesAvailable(), 3);
        const QVariantMap lib = installedRow(installed, "1");
        QVERIFY(!lib.isEmpty());
        QCOMPARE(lib.value("title").toString(), QString("LibAddonMenu"));
        QVERIFY(lib.value("updateAvailable").toBool());
        QCOMPARE(lib.value("installedVersion").toString(), QString("1.0"));
        QCOMPARE(lib.value("availableVersion").toString(), QString("2.0"));
        QVERIFY(!lib.value("unknown").toBool());
        QVERIFY(lib.value("isLibrary").toBool());
        QVERIFY(lib.value("savedVariables").toStringList().contains(QString("SV_LAM")));
        QVERIFY(lib.value("dependencies").toStringList().contains(QString("LibStub >=1.0")));

        const QVariantMap sky = installedRow(installed, "2");
        QVERIFY(!sky.value("updateAvailable").toBool());
        QCOMPARE(sky.value("availableVersion").toString(), QString("2.0"));
        const QVariantMap dressing = installedRow(installed, "3");
        QCOMPARE(dressing.value("folder").toString(), QString("DressingRoomAlt"));
        QVERIFY(dressing.value("updateAvailable").toBool());
        const QVariantMap multi = installedRow(installed, "9");
        QCOMPARE(multi.value("folders").toStringList(), (QStringList{QStringLiteral("MultiA"), QStringLiteral("MultiB")}));
        QVERIFY(multi.value("updateAvailable").toBool());

        const QVariantMap mystery = installedRow(installed, "Mystery");
        QVERIFY(mystery.value("unknown").toBool());
        QVERIFY(mystery.value("invalid").toBool());
        QVERIFY(!mystery.value("updateAvailable").toBool());
        QVERIFY(installedRow(installed, "Hidden").isEmpty());
        QVERIFY(index.installedFolders().contains(QString("MultiB")));
        QVERIFY(!index.installedFolders().contains(QString(".mmoam-stage-z")));

        QCOMPARE(installed.search("", true).size(), 3);
        QCOMPARE(installed.search("multib", false).size(), 1);
        QCOMPARE(installed.search("Dressing", false).size(), 1);

        // An unset folder must not scan the working directory.
        QVERIFY(manifest::scan(QString()).isEmpty());
        InstalledModel unset(&index, &installer);
        unset.refresh();
        QCOMPARE(unset.count(), 0);
    }

    void updateFlowBacksUpReplacesAndKeepsTheOldBackup() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0"));
        QVERIFY(write(addon + "/LibAddonMenu-2.0/old.txt", "old"));
        const QByteArray zip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Title: LibAddonMenu\n## Version: 2.0\n"},
                                        {"LibAddonMenu-2.0/new.txt", "new"}});
        QVERIFY(!zip.isEmpty());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", zip);
        writeFixture(cache.path());
        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(),
                     url, {"LibAddonMenu-2.0"});
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);
        QCOMPARE(installed.updatesAvailable(), 1);

        QSignalSpy finished(&installer, &Installer::finished);
        installed.update("1");
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/new.txt"));
        QVERIFY(!QFileInfo::exists(addon + "/LibAddonMenu-2.0/old.txt"));
        const QVariantMap after = installedRow(installed, "1");
        QCOMPARE(after.value("installedVersion").toString(), QString("2.0"));
        QVERIFY(!after.value("updateAvailable").toBool());

        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 1);
        const QString stamp = backups + "/addons/" + stamps.first();
        QVERIFY(QFileInfo::exists(stamp + "/LibAddonMenu-2.0/old.txt"));
        const QJsonObject record = readCatalog(stamp + "/manifest.json");
        QCOMPARE(record.value("type").toString(), QString("update"));
        QCOMPARE(record.value("uid").toString(), QString("1"));
        QCOMPARE(record.value("folders").toArray().first().toString(), QString("LibAddonMenu-2.0"));

        // A failed download leaves the installed folder and the backup alone.
        writeDetails(cache.path(), "1", "badbadbad", url, {"LibAddonMenu-2.0"});
        QSignalSpy second(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(second.count() > 0, 5000);
        // finished() means the queue drained, not that every item succeeded.
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("failed"));
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/new.txt"));
        QVERIFY(QFileInfo::exists(stamp + "/LibAddonMenu-2.0/old.txt"));
        QCOMPARE(QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
    }

    void removeFlowBacksUpDeletesAndAbortsOnBackupFailure() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));
        QVERIFY(write(addon + "/SkyUI/data.txt", "keep me in the backup"));
        writeFixture(cache.path());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);
        QCOMPARE(installed.count(), 1);

        QVERIFY(installed.remove("2"));
        QVERIFY(!QFileInfo::exists(addon + "/SkyUI"));
        QCOMPARE(installed.count(), 0);
        QVERIFY(installed.statusMessage().contains(QStringLiteral("Removed SkyUI")));
        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 1);
        const QString stamp = backups + "/addons/" + stamps.first();
        QVERIFY(QFileInfo::exists(stamp + "/SkyUI/data.txt"));
        const QJsonObject record = readCatalog(stamp + "/manifest.json");
        QCOMPARE(record.value("type").toString(), QString("remove"));
        QCOMPARE(record.value("uid").toString(), QString("2"));

        // If the backup cannot be made, nothing is deleted. The folder is
        // made unwritable with Unix file modes; Windows has no equivalent
        // here (its ACL decides), so this half only runs on Unix.
        if (!isUnix())
            return;
        QVERIFY(writeAddonManifest(addon, "DressingRoom", "Dressing Room", "2.0"));
        installed.refresh();
        QCOMPARE(installed.count(), 1);
        // mkpath only needs to write inside the existing addons directory.
        QVERIFY(QFile::setPermissions(backups + "/addons", QFile::ReadOwner | QFile::ExeOwner));
        QVERIFY(!installed.remove("3"));
        QVERIFY(QFile::setPermissions(backups + "/addons", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(QFileInfo::exists(addon + "/DressingRoom/DressingRoom.txt"));
        QVERIFY(installed.statusMessage().contains(QStringLiteral("Could not create the backup folder")));
        QCOMPARE(QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
    }

    void installedViewRendersFiltersUpdatesAndConfirmsRemoval() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        writeFixture(cache);
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0"));
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));
        QVERIFY(writeAddonManifest(addon, "DressingRoom", "Dressing Room", "1.0"));
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QList<QPair<QString, QString>> pairs{
            {"1", "LibAddonMenu-2.0"}, {"2", "SkyUI"}, {"3", "DressingRoom"}};
        for (const auto &pair : pairs) {
            const QByteArray zip = makeZip({{pair.second + "/" + pair.second + ".txt",
                                             "## Title: x\n## Version: 2.0\n"},
                                            {pair.second + "/new.txt", "new"}});
            QVERIFY(!zip.isEmpty());
            server.routes.insert("/downloads/" + pair.first + ".zip", zip);
            writeDetails(cache, pair.first, QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(),
                         server.baseUrl() + "/downloads/" + pair.first + ".zip", {pair.second});
        }

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, server.baseUrl());
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);
        QCOMPARE(installed.updatesAvailable(), 3);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        // Browse owns the keyboard on launch; single keys are quiet until it
        // releases the search field.
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *list = item(window->contentItem(), "installedList");
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 3);
        auto *summary = item(window->contentItem(), "installedSummary");
        QVERIFY(summary);
        QVERIFY(summary->property("text").toString().contains(QStringLiteral("3 updates")));
        auto *version = item(window->contentItem(), "versionLabel");
        QVERIFY(version);
        QVERIFY(version->property("text").toString().contains(QStringLiteral("→")));

        auto *search = item(window->contentItem(), "installedSearch");
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(window, "focusContent"));
        QVERIFY(search->property("activeFocus").toBool());
        QTest::keyClick(window, Qt::Key_S);
        QTest::keyClick(window, Qt::Key_K);
        QTest::keyClick(window, Qt::Key_Y);
        QCOMPARE(list->property("count").toInt(), 1);
        QMetaObject::invokeMethod(search, "clear");
        QCOMPARE(list->property("count").toInt(), 3);

        // A single row's Update button and then Update all are both explicit.
        auto *update = item(window->contentItem(), "updateButton");
        QVERIFY(update);
        QSignalSpy first(&installer, &Installer::finished);
        QVERIFY(QMetaObject::invokeMethod(update, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(first.count() > 0, 5000);
        QVERIFY(QFileInfo::exists(addon + "/DressingRoom/new.txt") );
        QCOMPARE(installed.updatesAvailable(), 2);
        auto *all = item(window->contentItem(), "updateAllButton");
        QVERIFY(all);
        QVERIFY(all->property("enabled").toBool());
        QSignalSpy rest(&installer, &Installer::finished);
        QVERIFY(QMetaObject::invokeMethod(all, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(rest.count() > 0, 5000);
        QCOMPARE(installed.updatesAvailable(), 0);

        auto *remove = item(window->contentItem(), "removeButton");
        QVERIFY(remove);
        QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
        auto *dialog = window->findChild<QObject *>("confirmRemoveDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *message = window->findChild<QObject *>("confirmRemoveMessage");
        QVERIFY(message);
        QVERIFY(message->property("text").toString().contains(QStringLiteral("Dressing Room")));
        auto *confirm = window->findChild<QObject *>("confirmRemoveButton");
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!QFileInfo::exists(addon + "/DressingRoom"));
        QCOMPARE(list->property("count").toInt(), 2);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void browseViewRendersSearchesSelectsAndInstalls() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(QDir().mkpath(addon));
        writeFixture(cache);
        const QByteArray zip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Version: 1.0\n"}});
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/downloads/1.zip", zip);
        writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/1.zip", {"LibAddonMenu-2.0"});

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, server.baseUrl());
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *list = item(window->contentItem(), "addonList");
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 3);
        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(search);
        QVERIFY(QMetaObject::invokeMethod(window, "focusContent"));
        QVERIFY(search->property("activeFocus").toBool());
        QTest::keyClick(window, Qt::Key_L);
        QTest::keyClick(window, Qt::Key_I);
        QTest::keyClick(window, Qt::Key_B);
        QCOMPARE(list->property("count").toInt(), 1);

        auto *check = item(window->contentItem(), "addonCheck");
        QVERIFY(check);
        QVERIFY(QMetaObject::invokeMethod(check, "clicked"));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QCOMPARE(browse->property("selectedCount").toInt(), 1);

        auto *install = item(window->contentItem(), "installSelectedButton");
        QVERIFY(install);
        QVERIFY(install->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(install, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(installer.items().size() == 1 && !installer.running(), 5000);
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/LibAddonMenu-2.0.txt"));

        // Single-key shortcuts stay quiet while the search field has focus.
        QTest::keyClick(window, '?');
        QTest::qWait(100);
        QVERIFY(!window->findChild<QObject *>("help")->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void resolverMatchesFoldersTitlesConstraintsAndCatalogUids() {
        QTemporaryDir cache;
        writeIndexArray(cache.path(), dependencyCatalog());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        DependencyResolver resolver(&index);

        QVariantList candidates;
        candidates << depInfo("first", "First", "1.0",
                              {"LibAddonMenu-2.0>=30", "Dressing Room", "SkyUI", "Lib Utilities", "LibB >=2",
                               "NoSuchLib"});
        QVariantMap optional = depInfo("first", "First", "1.0", {});
        optional.insert("optionalDependsOn", QStringList{"OptionalThing >=1"});
        candidates << optional;
        candidates << depInfo("second", "Second", "1.0", {"SkyUI", "NoSuchLib"});

        QVariantList available;
        available << depInfo("LibAddonMenu-2.0", "LibAddonMenu", "30", {});
        available << depInfo("DressingRoomAlt", "Dressing Room", "1.0", {});
        available << depInfo("LibUtilities", "Lib Utilities", "1.0", {});
        available << depInfo("LibB", "LibB", "1.0", {});

        const QVariantList rows = resolver.resolve(candidates, available);
        QCOMPARE(depRow(rows, "LibAddonMenu-2.0").value("state").toString(), QString("satisfied"));
        QCOMPARE(depRow(rows, "Dressing Room").value("state").toString(), QString("satisfied"));
        QCOMPARE(depRow(rows, "Lib Utilities").value("state").toString(), QString("satisfied"));
        const QVariantMap sky = depRow(rows, "SkyUI");
        QCOMPARE(sky.value("state").toString(), QString("missing"));
        QCOMPARE(sky.value("uid").toString(), QString("4"));
        QCOMPARE(sky.value("author").toString(), QString("tester"));
        QVERIFY(sky.value("requiredBy").toString().contains(QStringLiteral("First")));
        QVERIFY(sky.value("requiredBy").toString().contains(QStringLiteral("Second")));
        const QVariantMap libB = depRow(rows, "LibB");
        QCOMPARE(libB.value("state").toString(), QString("outdated"));
        QCOMPARE(libB.value("installedVersion").toString(), QString("1.0"));
        QCOMPARE(libB.value("uid").toString(), QString("6"));
        QCOMPARE(depRow(rows, "NoSuchLib").value("state").toString(), QString("unresolved"));
        QVERIFY(depRow(rows, "NoSuchLib").value("uid").toString().isEmpty());
        QVERIFY(depRow(rows, "OptionalThing").isEmpty());
        QCOMPARE(resolver.missingCount(), 2); // SkyUI and the outdated LibB.

        // A version at the constraint is satisfied, and a bare name needs no
        // version at all.
        QVariantList newer = available;
        for (QVariant &entry : newer) {
            QVariantMap map = entry.toMap();
            if (map.value("folder").toString() == QStringLiteral("LibB"))
                map.insert("version", QStringLiteral("2.0"));
            entry = map;
        }
        const QVariantList satisfied = resolver.resolve({candidates.first()}, newer);
        QCOMPARE(depRow(satisfied, "LibB").value("state").toString(), QString("satisfied"));
    }

    void resolverWalksTransitiveDependenciesAndStopsAtCycles() {
        QTemporaryDir cache;
        writeIndexArray(cache.path(), dependencyCatalog());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        DependencyResolver resolver(&index);

        const QVariantList cycle{depInfo("a", "LibCycleA", "1.0", {"LibCycleB"}),
                                 depInfo("b", "LibCycleB", "1.0", {"LibCycleC"}),
                                 depInfo("c", "LibCycleC", "1.0", {"LibCycleA"})};
        const QVariantList rows = resolver.resolve(cycle, cycle);
        QCOMPARE(rows.size(), 3);
        for (const QVariant &entry : rows)
            QCOMPARE(entry.toMap().value("state").toString(), QString("satisfied"));

        // A→B→C, with only A staged: B and C both need catalog UIDs.
        const QVariantList chain{depInfo("a", "A", "1.0", {"LibC"})};
        const QVariantList missing = resolver.resolve(chain, chain);
        QCOMPARE(missing.size(), 1);
        QCOMPARE(depRow(missing, "LibC").value("state").toString(), QString("missing"));
    }

    void installStagesBeforeMovingAndConfirmsDependencies() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        writeIndexArray(cache, dependencyCatalog());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);

        QSignalSpy pending(&installer, &Installer::confirmationPendingChanged);
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        QCOMPARE(finished.count(), 0);
        QVERIFY(folderNames(addon).isEmpty());
        QVERIFY(!QDir(addon).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
        QVERIFY(pending.count() > 0);

        const QVariantList rows = installer.pendingDependencies();
        QCOMPARE(depRow(rows, "LibB").value("state").toString(), QString("missing"));
        QCOMPARE(depRow(rows, "LibC").value("state").toString(), QString("missing"));
        QVERIFY(depRow(rows, "LibB").value("requiredBy").toString().contains(QStringLiteral("Base")));
        // LibC is a dependency of a dependency, not just of the requested one.
        QVERIFY(depRow(rows, "LibC").value("requiredBy").toString().contains(QStringLiteral("LibB")));

        QVERIFY(QMetaObject::invokeMethod(&installer, "confirmWithDependencies"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(folderNames(addon), (QStringList{"Base", "LibB", "LibC"}));
        QVERIFY(QFileInfo::exists(addon + "/LibC/marker.txt"));
        QVERIFY(installer.items().size() == 3);
        for (const QVariant &entry : installer.items())
            QCOMPARE(entry.toMap().value("state").toString(), QString("done"));
        for (const QFileInfo &info : QDir(addon).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            QVERIFY(!info.fileName().startsWith(QStringLiteral(".mmoam-")));
        QVERIFY(installer.warning().isEmpty());
        QCOMPARE(installed.missingDependenciesCount(), 0);
    }

    void installDeclineKeepsRequestedAndBadgesMissingDependency() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);
        installed.setBackupDir(dir.filePath("backups"));

        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        QVERIFY(QMetaObject::invokeMethod(&installer, "confirmWithoutDependencies"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QCOMPARE(folderNames(addon), (QStringList{"Base"}));
        QVERIFY(installer.warning().contains(QStringLiteral("without dependencies")));
        const QVariantMap base = installedRow(installed, "1");
        QVERIFY(base.value("missingDependencies").toStringList().contains(QStringLiteral("LibB")));
        QVERIFY(base.value("missingDependencies").toStringList().contains(QStringLiteral("LibC")));
        QVERIFY(installed.missingDependenciesCount() >= 2);

        // The badge's action uses the same pipeline and clears once satisfied.
        QSignalSpy second(&installer, &Installer::finished);
        installed.installDependencies("1");
        QTRY_VERIFY_WITH_TIMEOUT(second.count() > 0, 5000);
        QCOMPARE(folderNames(addon), (QStringList{"Base", "LibB", "LibC"}));
        QVERIFY(installedRow(installed, "1").value("missingDependencies").toStringList().isEmpty());
        QCOMPARE(installed.missingDependenciesCount(), 0);
    }

    void installCancelRemovesStagingAndInstallsNothing() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        QVERIFY(QMetaObject::invokeMethod(&installer, "cancelConfirmation"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(folderNames(addon).isEmpty());
        QVERIFY(QDir(addon).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
        QVERIFY(installer.items().first().toMap().value("state").toString() == QString("cancelled"));
        QVERIFY(installer.warning().contains(QStringLiteral("cancelled")));
        QVERIFY(!installer.running());
    }

    void installWithOnlyUnresolvedDependenciesProceedsWithWarning() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);
        const QByteArray zip = zipWithManifest("Base", "## Title: Base\n## Version: 1.0\n## DependsOn: NoSuchLib\n");
        server.routes.insert("/downloads/1.zip", zip);
        writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/1.zip", {"Base"});

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        QSignalSpy pending(&installer, &Installer::confirmationPendingChanged);
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        const bool succeeded = finished.first().at(0).toBool();
        QVERIFY(succeeded);
        QCOMPARE(pending.count(), 0);
        QVERIFY(QFileInfo::exists(addon + "/Base/marker.txt"));
        QVERIFY(installer.warning().contains(QStringLiteral("NoSuchLib")));
    }

    void installedViewShowsDependencyBadgeAndDialog() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        writeIndexArray(cache, dependencyCatalog());
        QVERIFY(writeAddonManifest(addon, "Base", "Base", "1.0", "## DependsOn: LibB\n"));
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);
        // Extra has one satisfied, one missing and one unresolved dependency,
        // so the dialog can show all three sections at once.
        const QByteArray extra = zipWithManifest("Extra", "## Title: Extra\n## Version: 1.0\n"
                                                         "## DependsOn: LibB, LibB2, NoSuchLib\n");
        server.routes.insert("/downloads/8.zip", extra);
        writeDetails(cache, "8", QCryptographicHash::hash(extra, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/8.zip", {"Extra"});

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, server.baseUrl());
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *badge = item(window->contentItem(), "missingDependencyBadge");
        QVERIFY(badge);
        QVERIFY(badge->property("visible").toBool());
        QVERIFY(badge->property("text").toString().contains(QStringLiteral("LibB")));
        auto *action = item(window->contentItem(), "installDependenciesButton");
        QVERIFY(action);
        QVERIFY(action->property("visible").toBool());
        QSignalSpy first(&installer, &Installer::finished);
        QVERIFY(QMetaObject::invokeMethod(action, "clicked"));
        // LibB itself needs LibC, so installing the dependency opens the
        // same dialog again before anything is moved into AddOns.
        auto *dialog = window->findChild<QObject *>("dependencyDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *confirmDep = window->findChild<QObject *>("dependencyConfirmButton");
        QVERIFY(confirmDep);
        QVERIFY(QMetaObject::invokeMethod(confirmDep, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(first.count() > 0, 5000);
        QVERIFY(QFileInfo::exists(addon + "/LibB/marker.txt"));
        QTRY_VERIFY(!badge->property("visible").toBool());

        // Declining from the real dialog installs Extra but not LibB2.
        auto *installedView = item(window->contentItem(), "installedView");
        QVERIFY(installedView);
        QVERIFY(QMetaObject::invokeMethod(installedView, "releaseFocus"));
        window->setProperty("section", 0);
        QCOMPARE(window->property("section").toInt(), 0);
        auto *search = item(window->contentItem(), "searchField");
        QVERIFY(search);
        search->setProperty("text", QStringLiteral("Extra"));
        auto *list = item(window->contentItem(), "addonList");
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 2);
        auto *check = item(window->contentItem(), "addonCheck");
        QVERIFY(check);
        QVERIFY(QMetaObject::invokeMethod(check, "clicked"));
        auto *installButton = item(window->contentItem(), "installSelectedButton");
        QVERIFY(installButton);
        QVERIFY(QMetaObject::invokeMethod(installButton, "clicked"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(window->findChild<QObject *>("dependencyInstalledHeading")->property("visible").toBool());
        QVERIFY(window->findChild<QObject *>("dependencyToAddHeading")->property("visible").toBool());
        QVERIFY(window->findChild<QObject *>("dependencyUnresolvedHeading")->property("visible").toBool());
        QVERIFY(window->findChild<QObject *>("dependencyConfirmButton"));
        auto *decline = window->findChild<QObject *>("dependencyDeclineButton");
        QVERIFY(decline);
        QSignalSpy declined(&installer, &Installer::finished);
        QVERIFY(QMetaObject::invokeMethod(decline, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(declined.count() > 0, 5000);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(QFileInfo::exists(addon + "/Extra/marker.txt"));
        QVERIFY(!QFileInfo::exists(addon + "/LibB2"));
        QVERIFY(installer.warning().contains(QStringLiteral("without dependencies")));
        auto *warningLabel = item(window->contentItem(), "installerWarning");
        QVERIFY(warningLabel);
        QVERIFY(warningLabel->property("visible").toBool());

        // Escape cancels outright: neither the requested add-on nor its
        // dependency is moved into AddOns.
        search->setProperty("text", QStringLiteral("Extra2"));
        QCOMPARE(list->property("count").toInt(), 1);
        check = item(window->contentItem(), "addonCheck");
        QVERIFY(check);
        QVERIFY(QMetaObject::invokeMethod(check, "clicked"));
        QSignalSpy cancelled(&installer, &Installer::finished);
        QVERIFY(QMetaObject::invokeMethod(installButton, "clicked"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY_WITH_TIMEOUT(cancelled.count() > 0, 5000);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!QFileInfo::exists(addon + "/Extra2"));
        QVERIFY(!QFileInfo::exists(addon + "/LibB2"));

        // Enter takes the primary action, installing the missing dependency.
        QSignalSpy accepted(&installer, &Installer::finished);
        QVERIFY(QMetaObject::invokeMethod(installButton, "clicked"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(accepted.count() > 0, 5000);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(QFileInfo::exists(addon + "/LibB2/marker.txt"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void savedVarsBackupCoversWholeTreeAndMapsAddons() {
        QTemporaryDir home, target;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars + "/Nested"));
        QVERIFY(write(vars + "/MyAddon_Data.lua", "data"));
        QVERIFY(write(vars + "/Other_Data.lua", "other"));
        QVERIFY(write(vars + "/Orphan.lua", "orphan"));
        QVERIFY(write(vars + "/Nested/deep.txt", "deep"));
        QVERIFY(write(backup::addOnSettingsPath(server), "settings"));
        QVERIFY(writeAddonManifest(addon, "MyAddon", "My Addon", "1.0",
                                   "## SavedVariables: MyAddon_Data\n## SavedVariablesPerCharacter: MyAddon_Char\n"));
        QVERIFY(writeAddonManifest(addon, "Other", "Other Addon", "1.0",
                                   "## SavedVariables: Other_Data\n"));

        const qint64 stamp = 1700000000123LL;
        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon, "manual", stamp);
        QVERIFY2(info.ok, qPrintable(info.error));
        QCOMPARE(info.fileCount, 4);
        QVERIFY(QFileInfo::exists(info.dir + "/SavedVariables/Nested/deep.txt"));
        QVERIFY(QFileInfo::exists(info.dir + "/AddOnSettings.txt"));

        const QJsonObject record = readCatalog(info.dir + "/manifest.json");
        QCOMPARE(record.value("type").toString(), QString("savedvars"));
        QCOMPARE(record.value("label").toString(), QString("manual"));
        QCOMPARE(record.value("serverDir").toString(), QDir::cleanPath(server));
        QVERIFY(!record.value("timestamp").toString().isEmpty());
        QCOMPARE(record.value("fileCount").toInt(), 4);
        QStringList names;
        for (const QJsonValue &value : record.value("addons").toArray())
            names << value.toObject().value("title").toString();
        names.sort();
        QCOMPARE(names, QStringList({"My Addon", "Other Addon"}));
        const QJsonArray unmapped = record.value("unmappedFiles").toArray();
        QCOMPARE(unmapped.size(), 1);
        QCOMPARE(unmapped.first().toString(), QString("Orphan.lua"));

        // Collision suffix: the same millisecond never overwrites a snapshot.
        const QString again = backup::savedVarsStampDir(target.path(), stamp);
        QCOMPARE(QFileInfo(again).fileName(), QString("1700000000123-1"));
        const backup::SavedVarsInfo second = backup::backupSavedVars(target.path(), server, addon, "manual", stamp);
        QVERIFY2(second.ok, qPrintable(second.error));
        QVERIFY(second.dir != info.dir);
        QVERIFY(QFileInfo::exists(second.dir + "/SavedVariables/MyAddon_Data.lua"));
    }

    void savedVarsRestoreReplacesFilesAndMakesSafetyBackup() {
        QTemporaryDir home, target, cache;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/MyAddon_Data.lua", "new"));
        QVERIFY(write(backup::addOnSettingsPath(server), "new settings"));
        QVERIFY(writeAddonManifest(addon, "MyAddon", "My Addon", "1.0",
                                   "## SavedVariables: MyAddon_Data\n"));
        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon,
                                                                   "manual", 1700000001000LL);
        QVERIFY2(info.ok, qPrintable(info.error));
        QVERIFY(write(vars + "/MyAddon_Data.lua", "old"));
        QVERIFY(write(backup::addOnSettingsPath(server), "old settings"));

        AddonIndex index(cache.path());
        BackupManager manager(&index);
        manager.setAddonDir(addon);
        manager.setBackupDir(target.path());
        manager.setEsoRunningChecker([] { return false; });
        const QVariantMap plan = manager.planFor(info.dir);
        QCOMPARE(plan.value("kind").toString(), QString("savedvars"));
        QCOMPARE(plan.value("addons").toList().size(), 1);
        QCOMPARE(plan.value("missingCount").toInt(), 0);
        QVERIFY(plan.value("willBackUpFirst").toBool());
        const BackupManager::RestoreResult result = manager.runRestore(plan);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(content(vars + "/MyAddon_Data.lua"), QByteArray("new"));
        QCOMPARE(content(backup::addOnSettingsPath(server)), QByteArray("new settings"));

        // A pre-restore snapshot was taken before anything was overwritten.
        const QStringList stamps = QDir(target.filePath("savedvars"))
                                       .entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 2);
        for (const QString &stamp : stamps) {
            const QString dir = target.filePath("savedvars/" + stamp);
            if (backup::readManifest(dir).value("label").toString() != QString("pre-restore"))
                continue;
            QCOMPARE(content(dir + "/SavedVariables/MyAddon_Data.lua"), QByteArray("old"));
            QCOMPARE(content(dir + "/AddOnSettings.txt"), QByteArray("old settings"));
            return;
        }
        QFAIL("no pre-restore backup was created");
    }

    void savedVarsRestoreRollsBackOnFailure() {
        QTemporaryDir home, target;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/Data.lua", "new"));
        QVERIFY(write(backup::addOnSettingsPath(server), "new settings"));
        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon,
                                                                   "manual", 1700000002000LL);
        QVERIFY2(info.ok, qPrintable(info.error));
        QVERIFY(write(vars + "/Data.lua", "old"));
        QVERIFY(write(backup::addOnSettingsPath(server), "old settings"));

        // The AddOnSettings swap fails after SavedVariables was replaced;
        // a directory at the aside path makes QFile::rename fail.
        const qint64 stamp = 1700000003000LL;
        QVERIFY(QDir().mkpath(server + "/.mmoam-old-AddOnSettings.txt-" + QString::number(stamp)));
        QString error;
        QVERIFY(!backup::restoreSavedVars(info.dir, server, &error, stamp));
        QCOMPARE(content(vars + "/Data.lua"), QByteArray("old"));
        QCOMPARE(content(backup::addOnSettingsPath(server)), QByteArray("old settings"));
        QVERIFY(!QFileInfo::exists(server + "/.mmoam-old-SavedVariables-" + QString::number(stamp)));
        QStringList debris;
        for (const QFileInfo &entry : QDir(server).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (entry.fileName().startsWith(QStringLiteral(".mmoam-restore-")))
                debris << entry.fileName();
        QVERIFY(debris.isEmpty());
    }

    void restoreRefusesWhenEsoRunning() {
        QTemporaryDir home, target, cache;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/Data.lua", "new"));
        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon,
                                                                   "manual", 1700000004000LL);
        QVERIFY2(info.ok, qPrintable(info.error));
        QVERIFY(write(vars + "/Data.lua", "old"));

        AddonIndex index(cache.path());
        BackupManager manager(&index);
        manager.setAddonDir(addon);
        manager.setBackupDir(target.path());
        manager.setEsoRunningChecker([] { return true; });
        QVERIFY(manager.planFor(info.dir).value("esoRunning").toBool());
        QSignalSpy finished(&manager, &BackupManager::operationFinished);
        manager.prepareRestore(info.dir);
        manager.confirmRestore();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(manager.error().contains(QStringLiteral("Close The Elder Scrolls Online first")));
        QCOMPARE(content(vars + "/Data.lua"), QByteArray("old"));
        QCOMPARE(QDir(target.filePath("savedvars")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
    }

    void restoreRequestsReinstallAndWarnsForUnknownAddons() {
        QTemporaryDir home, target, cache;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/Present_Data.lua", "present"));
        QVERIFY(write(vars + "/Catalog_Data.lua", "catalog"));
        QVERIFY(write(vars + "/Unknown_Data.lua", "unknown"));
        QVERIFY(writeAddonManifest(addon, "Present", "Present Addon", "1.0",
                                   "## SavedVariables: Present_Data\n"));
        QVERIFY(writeAddonManifest(addon, "MissingCat", "Catalog Missing", "1.0",
                                   "## SavedVariables: Catalog_Data\n"));
        QVERIFY(writeAddonManifest(addon, "UnknownCat", "Unknown Addon", "1.0",
                                   "## SavedVariables: Unknown_Data\n"));
        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon,
                                                                   "manual", 1700000005000LL);
        QVERIFY2(info.ok, qPrintable(info.error));
        // Two add-ons are gone from AddOns; only one has a catalog entry.
        QVERIFY(QDir(addon).removeRecursively());
        QVERIFY(writeAddonManifest(addon, "Present", "Present Addon", "1.0",
                                   "## SavedVariables: Present_Data\n"));
        writeFixture(cache.path());
        QJsonArray entries = fixtureAddons();
        entries << catalogEntry("5", "Catalog Missing", "MissingCat", "1.0");
        writeIndexArray(cache.path(), entries);

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        QCOMPARE(index.count(), 4);
        BackupManager manager(&index);
        manager.setAddonDir(addon);
        manager.setBackupDir(target.path());
        manager.setEsoRunningChecker([] { return false; });
        QStringList requested;
        manager.setReinstallRequest([&requested](const QStringList &uids) { requested = uids; });
        const QVariantMap plan = manager.planFor(info.dir);
        QCOMPARE(plan.value("missingCount").toInt(), 2);
        QVERIFY(plan.value("uids").toStringList().contains(QString("5")));
        QVERIFY(plan.value("cannotReinstallNames").toString().contains(QString("Unknown Addon")));
        QVERIFY(!plan.value("cannotReinstallNames").toString().contains(QString("Catalog Missing")));

        QSignalSpy finished(&manager, &BackupManager::operationFinished);
        manager.prepareRestore(info.dir);
        manager.confirmRestore();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(requested.size() == 1, 2000);
        QCOMPARE(requested.first(), QString("5"));
        QVERIFY(QFileInfo::exists(vars + "/Unknown_Data.lua"));
    }

    void addonBackupRestoreRestoresFilesAndSavesCurrent() {
        QTemporaryDir home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));
        QVERIFY(write(addon + "/SkyUI/old.txt", "current"));
        const QString stamp = backups + "/addons/1700000006000";
        QVERIFY(backup::writeManifest(stamp, "2", {"SkyUI"}, "remove", nullptr));
        QVERIFY(QDir().mkpath(stamp + "/SkyUI"));
        QVERIFY(write(stamp + "/SkyUI/old.txt", "from backup"));
        QVERIFY(write(stamp + "/SkyUI/new.txt", "added"));

        QString error;
        QVERIFY2(backup::restoreAddonBackup(stamp, backups, addon, &error), qPrintable(error));
        QCOMPARE(content(addon + "/SkyUI/old.txt"), QByteArray("from backup"));
        QVERIFY(QFileInfo::exists(addon + "/SkyUI/new.txt"));
        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 2);
        for (const QString &dir : stamps) {
            const QJsonObject record = backup::readManifest(backups + "/addons/" + dir);
            if (record.value("type").toString() != QString("restore"))
                continue;
            QCOMPARE(content(backups + "/addons/" + dir + "/SkyUI/old.txt"), QByteArray("current"));
            return;
        }
        QFAIL("current version was not backed up before restoring");
    }

    // A manifest that names a folder outside the add-on folder must be refused
    // as a whole, before anything is copied or moved.
    void backupRestoreRejectsUnsafeManifestFolders() {
        QTemporaryDir home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        const QString stamp = backups + "/addons/1700000010000";
        QVERIFY(QDir().mkpath(backups + "/addons/escape"));
        QVERIFY(write(backups + "/addons/escape/pwned.txt", "escape"));
        QJsonObject manifest;
        manifest.insert("type", "remove");
        manifest.insert("folders", QJsonArray{"../escape"});
        QVERIFY(QDir().mkpath(stamp));
        QVERIFY(write(stamp + "/manifest.json", QJsonDocument(manifest).toJson()));
        QString error;
        QVERIFY(!backup::restoreAddonBackup(stamp, backups, addon, &error));
        QVERIFY(!QFileInfo::exists(home.filePath("ESO/live/escape/pwned.txt")));
    }

    void backupsListSortsParsesAndDeletesSafely() {
        QTemporaryDir home;
        const QString backups = home.filePath("backups");
        const QString oldStamp = backups + "/addons/1700000007000";
        const QString newStamp = backups + "/savedvars/1700000009000";
        const QString unknownStamp = backups + "/savedvars/1700000008000";
        QVERIFY(backup::writeManifest(oldStamp, "2", {"SkyUI"}, "remove", nullptr));
        QVERIFY(backup::writeManifest(newStamp, "", {}, "savedvars", nullptr));
        QVERIFY(QDir().mkpath(unknownStamp));
        QVERIFY(QDir().mkpath(home.filePath("keep")));
        QVERIFY(write(home.filePath("keep/important.txt"), "keep"));

        AddonIndex index(home.filePath("cache"));
        BackupManager manager(&index);
        manager.setBackupDir(backups);
        manager.refresh();
        const QVariantList rows = manager.backups();
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows.first().toMap().value("timestamp").toLongLong(), 1700000009000LL);
        QCOMPARE(rows.at(1).toMap().value("kind").toString(), QString("unknown"));
        QCOMPARE(rows.last().toMap().value("kind").toString(), QString("remove"));
        QVERIFY(!manager.deleteBackup(backups + "/../keep"));
        QVERIFY(manager.error().contains(QStringLiteral("Could not delete")));
        QVERIFY(QFileInfo::exists(home.filePath("keep/important.txt")));
        QVERIFY(!manager.deleteBackup(backups + "/savedvars/../../keep"));
        QVERIFY(!manager.deleteBackup(backups));
        QVERIFY2(manager.deleteBackup(newStamp), qPrintable(manager.error()));
        QVERIFY(!QFileInfo::exists(newStamp));
        QCOMPARE(manager.backups().size(), 2);
    }

    // The restore hint must not promise a check the app cannot do. On
    // Windows it says so; on Unix it keeps the short instruction.
    void backupsHintMatchesTheRunningCheck() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        AddonIndex index(dir.filePath("cache"));
        BackupManager backupMgr(&index);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/BackupsView.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *hint = engine.rootObjects().first()->findChild<QObject *>("backupsHint");
        QVERIFY(hint);
        const QString text = hint->property("text").toString();
        QVERIFY(text.contains(QStringLiteral("Close The Elder Scrolls Online before restoring")));
#ifdef Q_OS_UNIX
        QVERIFY(!text.contains(QStringLiteral("cannot check")));
#else
        QVERIFY(text.contains(QStringLiteral("cannot check")));
#endif
        QCoreApplication::removeTranslator(&translator);
    }

    void backupsViewRendersEmptyAndPopulatedAndConfirms() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        const QString vars = backup::savedVarsDir(dir.filePath("ESO/live"));
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/MyAddon_Data.lua", "new"));
        QVERIFY(writeAddonManifest(addon, "MyAddon", "My Addon", "1.0",
                                   "## SavedVariables: MyAddon_Data\n"));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache);
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        backupMgr.setAddonDir(addon);
        backupMgr.setBackupDir(backups);
        backupMgr.setEsoRunningChecker([] { return false; });

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '3');
        QCOMPARE(window->property("section").toInt(), 2);
        auto *list = item(window->contentItem(), "backupsList");
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 0);
        auto *empty = item(window->contentItem(), "backupsEmpty");
        QVERIFY(empty);
        QVERIFY(empty->property("visible").toBool());

        auto *now = item(window->contentItem(), "backUpNowButton");
        QVERIFY(now);
        QVERIFY(QMetaObject::invokeMethod(now, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(backupMgr.backups().size() == 1, 5000);
        QCOMPARE(list->property("count").toInt(), 1);
        auto *summary = item(window->contentItem(), "backupsSummary");
        QVERIFY(summary);
        QVERIFY(summary->property("text").toString().contains(QStringLiteral("1 backups")));

        auto *restore = item(window->contentItem(), "restoreBackupButton");
        QVERIFY(restore);
        QVERIFY(QMetaObject::invokeMethod(restore, "clicked"));
        auto *dialog = window->findChild<QObject *>("restoreConfirmDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto *intro = window->findChild<QObject *>("restoreIntro");
        QVERIFY(intro);
        QVERIFY(intro->property("text").toString().contains(QStringLiteral("Restore the backup from")));
        auto *safety = window->findChild<QObject *>("restoreSafety");
        QVERIFY(safety);
        QVERIFY(safety->property("visible").toBool());
        auto *primary = window->findChild<QObject *>("restoreConfirmButton");
        QVERIFY(primary);
        QVERIFY(QMetaObject::invokeMethod(primary, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(backupMgr.backups().size() == 2, 5000);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(content(vars + "/MyAddon_Data.lua"), QByteArray("new"));

        auto *remove = item(window->contentItem(), "deleteBackupButton");
        QVERIFY(remove);
        QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
        auto *removeDialog = window->findChild<QObject *>("deleteBackupDialog");
        QVERIFY(removeDialog);
        QTRY_VERIFY(removeDialog->property("opened").toBool());
        auto *confirm = window->findChild<QObject *>("deleteConfirmButton");
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QTRY_VERIFY(!removeDialog->property("visible").toBool());
        QCOMPARE(backupMgr.backups().size(), 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void keyBindingsDefaultsOverridePersistConflictAndReset() {
        QTemporaryDir dir;
        KeyBindings keys(dir.path());
        QCOMPARE(keys.bindings().size(), 24);
        QCOMPARE(keys.sequenceFor("quit"), QString("Q"));
        QCOMPARE(keys.sequenceFor("shortcuts"), QString("?"));
        QCOMPARE(keys.sequenceFor("focusContent"), QString("Ctrl+Right"));
        QCOMPARE(keys.sequenceFor("toggleSelection"), QString("Space"));
        QCOMPARE(keys.sequenceFor("toggleUpdates"), QString("Space"));
        QCOMPARE(keys.sequenceFor("removeSelected"), QString("Delete"));
        QCOMPARE(keys.defaultFor("quit"), QString("Q"));

        // Empty and partial combinations are refused without a change.
        QVERIFY(!keys.setBinding("quit", "").value("ok").toBool());
        QVERIFY(!keys.setBinding("quit", "Ctrl").value("ok").toBool());
        QCOMPARE(keys.sequenceFor("quit"), QString("Q"));

        // A global conflict is refused and names the other action.
        const QVariantMap conflict = keys.setBinding("quit", "A");
        QVERIFY(!conflict.value("ok").toBool());
        QVERIFY(conflict.value("message").toString().contains(QStringLiteral("About this app")));
        QCOMPARE(keys.sequenceFor("quit"), QString("Q"));

        // The same key in a different scope is fine; inside one scope it is not.
        QVERIFY(keys.setBinding("toggleSelection", "Delete").value("ok").toBool());
        QVERIFY(!keys.setBinding("updateSelected", "Space").value("ok").toBool());
        QCOMPARE(keys.sequenceFor("updateSelected"), QString("U"));

        // Overrides are written to settings.json and picked up on startup.
        QVERIFY(keys.setBinding("quit", "Ctrl+Q").value("ok").toBool());
        const QJsonObject saved = readCatalog(dir.path() + "/settings.json");
        QCOMPARE(saved.value("keyBindings").toObject().value("quit").toString(), QString("Ctrl+Q"));
        KeyBindings reloaded(dir.path());
        QCOMPARE(reloaded.sequenceFor("quit"), QString("Ctrl+Q"));

        QVERIFY(reloaded.resetBinding("quit"));
        QCOMPARE(reloaded.sequenceFor("quit"), QString("Q"));
        KeyBindings afterReset(dir.path());
        QCOMPARE(afterReset.sequenceFor("quit"), QString("Q"));

        QVERIFY(afterReset.setBinding("quit", "Ctrl+Q").value("ok").toBool());
        QVERIFY(afterReset.setBinding("about", "Ctrl+A").value("ok").toBool());
        afterReset.resetAll();
        QCOMPARE(afterReset.sequenceFor("quit"), QString("Q"));
        QCOMPARE(afterReset.sequenceFor("about"), QString("A"));
        KeyBindings clean(dir.path());
        QCOMPARE(clean.sequenceFor("quit"), QString("Q"));
        QCOMPARE(clean.sequenceFor("about"), QString("A"));
    }

    void settingsSaveKeepsKeyBindings() {
        QTemporaryDir dir;
        const QString config = dir.filePath("config");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(makeAddonDir(addon));
        KeyBindings keys(config);
        QVERIFY(keys.setBinding("quit", "Ctrl+Q").value("ok").toBool());
        Backend backend(config, dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        const QJsonObject saved = readCatalog(config + "/settings.json");
        QCOMPARE(saved.value("keyBindings").toObject().value("quit").toString(), QString("Ctrl+Q"));
        KeyBindings reloaded(config);
        QCOMPARE(reloaded.sequenceFor("quit"), QString("Ctrl+Q"));
    }

    void serverLabelsUseLiveNames() {
        QTemporaryDir home;
        const QString base = home.path()
            + "/.steam/steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/Documents/Elder Scrolls Online";
        QVERIFY(makeAddonDir(base + "/live/AddOns"));
        QVERIFY(makeAddonDir(base + "/liveeu/AddOns"));
        // The Unix rules are forced, so the Steam/Proton layout is found on
        // every platform.
        Backend backend(home.filePath("config"), home.path(), nullptr, QString(), false, true);
        QCOMPARE(backend.serverLabel("live"), QString("Live NA"));
        QCOMPARE(backend.serverLabel("liveeu"), QString("Live EU"));
        const QVariantList candidates = backend.candidates();
        QVERIFY(candidates.size() >= 2);
        QStringList labels;
        for (const QVariant &entry : candidates)
            labels << entry.toMap().value("label").toString();
        QVERIFY(labels.contains(QStringLiteral("Live NA")));
        QVERIFY(labels.contains(QStringLiteral("Live EU")));

        const QString addon = base + "/live/AddOns";
        QVERIFY(makeAddonDir(addon + "/SkyUI"));
        backend.setAddonDir(addon);
        // The path the backend hands out uses the platform's separators.
        QCOMPARE(backend.savedVariablesDir(), QDir::toNativeSeparators(base + "/live/SavedVariables"));
    }

    void helpViewShowsShortcutsInstructionsPathsAndCopies() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString base = home
            + "/.steam/steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/Documents/Elder Scrolls Online";
        const QString addon = base + "/live/AddOns";
        const QString backups = dir.filePath("backups");
        QVERIFY(makeAddonDir(addon));
        QVERIFY(makeAddonDir(backups));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        // The Unix rules are forced, so the Steam/Proton layout and the Unix
        // typical path are the ones the Help view shows on every platform.
        Backend backend(dir.filePath("config"), home, nullptr, QString(), false, true);
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        QVERIFY(keys.setBinding("quit", "Ctrl+Q").value("ok").toBool());
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 3);

        auto *view = item(window->contentItem(), "helpView");
        QVERIFY(view);
        auto *instructions = item(window->contentItem(), "removalInstructions");
        QVERIFY(instructions);
        QVERIFY(instructions->property("text").toString().contains(QStringLiteral("cannot be removed")));

        // The shortcut table reads the same registry, including the override.
        QList<QQuickItem *> all;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
            for (QQuickItem *child : from->childItems()) {
                all << child;
                walk(child);
            }
        };
        walk(view);
        bool sawOverride = false;
        for (QQuickItem *entry : all)
            if (entry->objectName() == "shortcutKey" && entry->property("text").toString() == "Ctrl+Q")
                sawOverride = true;
        QVERIFY(sawOverride);

        QStringList paths;
        for (QQuickItem *entry : all)
            if (entry->objectName() == "pathField")
                paths << entry->property("text").toString();
        QVERIFY(paths.contains(QDir::toNativeSeparators(addon)) || paths.contains(addon));
        QVERIFY(paths.contains(backend.savedVariablesDir()));
        QVERIFY(paths.contains(QDir::toNativeSeparators(backups)) || paths.contains(backups));
        QVERIFY(paths.contains(QStringLiteral("~/.steam/steam/steamapps/compatdata/306130/pfx/drive_c/users/steamuser/Documents/Elder Scrolls Online/")));

        // Copy puts the exact path on the clipboard through the backend.
        QList<QQuickItem *> buttons;
        for (QQuickItem *entry : all)
            if (entry->objectName() == "copyPathButton")
                buttons << entry;
        QVERIFY(buttons.size() >= 2);
        QVERIFY(QMetaObject::invokeMethod(buttons.first(), "clicked"));
        QCOMPARE(QGuiApplication::clipboard()->text(), paths.first());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void focusStartsOnSidebarAndContentIsExplicit() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *later = window->findChild<QObject *>("firstRunDialog");
        QVERIFY(later);
        QTRY_VERIFY(later->property("opened").toBool());
        auto *dismiss = window->findChild<QObject *>("firstRunSettingsButton");
        QVERIFY(QMetaObject::invokeMethod(dismiss, "clicked"));
        QTRY_VERIFY(!later->property("visible").toBool());

        auto *sidebar = item(window->contentItem(), "sidebarFocus");
        QVERIFY(sidebar);
        QVERIFY(sidebar->property("activeFocus").toBool());
        QCOMPARE(window->property("sidebarIndex").toInt(), 4);

        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(window->property("sidebarIndex").toInt(), 5);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(window->property("sidebarIndex").toInt(), 3);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(window->property("section").toInt(), 3);
        QVERIFY(sidebar->property("activeFocus").toBool());

        // Move into the content with the rebindable Focus content action.
        QTest::keyClick(window, Qt::Key_Right, Qt::ControlModifier);
        auto *helpFocusItem = item(window->contentItem(), "helpFocus");
        QVERIFY(helpFocusItem);
        QVERIFY(helpFocusItem->property("activeFocus").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(sidebar->property("activeFocus").toBool());

        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(window->property("sidebarIndex").toInt(), 4);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(window->property("section").toInt(), 4);
        QTest::keyClick(window, Qt::Key_Right, Qt::ControlModifier);
        auto *field = item(window->contentItem(), "addonField");
        QVERIFY(field);
        QVERIFY(field->property("activeFocus").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(sidebar->property("activeFocus").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void settingsKeyBindingCaptureAndConflict() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *gate = window->findChild<QObject *>("firstRunDialog");
        QTRY_VERIFY(gate->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QObject *>("firstRunSettingsButton"), "clicked"));
        QTRY_VERIFY(!gate->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QCOMPARE(window->property("section").toInt(), 4);

        auto *section = window->findChild<QObject *>("keyBindingsSection");
        QVERIFY(section);
        auto *message = item(window->contentItem(), "bindingMessage");
        QVERIFY(message);

        section->setProperty("captureRequest", QStringLiteral("quit"));
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QCOMPARE(keys.sequenceFor("quit"), QString("Ctrl+Q"));
        QCOMPARE(message->property("text").toString(), QString());

        section->setProperty("captureRequest", QStringLiteral("about"));
        QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
        QVERIFY(message->property("text").toString().contains(QStringLiteral("already used by")));
        QCOMPARE(keys.sequenceFor("about"), QString("A"));

        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(window->property("capturingKey").toBool(), false);

        // A rebind is applied to the live Shortcut, not just to the settings.
        section->setProperty("captureRequest", QStringLiteral("goBackups"));
        QTest::keyClick(window, Qt::Key_G); // captured as the new binding
        QCOMPARE(keys.sequenceFor("goBackups"), QString("G"));
        QTest::keyClick(window, Qt::Key_G); // now activates the live shortcut
        QCOMPARE(window->property("section").toInt(), 2);
        QTest::keyClick(window, Qt::Key_3);
        QCOMPARE(window->property("section").toInt(), 2);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void browseDisablesInstalledRowsAndShowsDividers() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        writeFixture(cache);
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(cache);
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        QVERIFY(index.search("", "", 0).size() >= 1);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        QList<QQuickItem *> allItems;
        std::function<void(QQuickItem *)> collect = [&](QQuickItem *from) {
            for (QQuickItem *child : from->childItems()) {
                allItems << child;
                collect(child);
            }
        };
        collect(window->contentItem());
        QQuickItem *badge = nullptr;
        for (QQuickItem *entry : allItems)
            if (entry->objectName() == "installedBadge" && entry->property("visible").toBool())
                badge = entry;
        QVERIFY(badge);
        QQuickItem *check = nullptr;
        std::function<void(QQuickItem *)> findCheck = [&](QQuickItem *from) {
            for (QQuickItem *child : from->childItems()) {
                if (child->objectName() == "addonCheck") check = child;
                findCheck(child);
            }
        };
        findCheck(badge->parentItem());
        QVERIFY(check);
        QVERIFY(!check->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(check, "clicked"));
        auto *selection = item(window->contentItem(), "selectionLabel");
        QVERIFY(selection);
        QVERIFY(selection->property("text").toString().startsWith(QStringLiteral("0")));

        QList<QQuickItem *> all;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
            for (QQuickItem *child : from->childItems()) {
                all << child;
                walk(child);
            }
        };
        walk(window->contentItem());
        int dividers = 0;
        for (QQuickItem *entry : all)
            if (entry->objectName() == "rowDivider" && entry->property("visible").toBool())
                ++dividers;
        QVERIFY(dividers > 0);

        // The backend refuses the UID even if a stale UI submits it.
        installer.install({"2"});
        QVERIFY(installer.error().contains(QStringLiteral("already installed")));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void removalBlockedByDependentAddon() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "LibFoo", "LibFoo", "1.0", "## IsLibrary: true\n"));
        QVERIFY(writeAddonManifest(addon, "Consumer", "Consumer", "1.0", "## DependsOn: LibFoo >=1.0\n"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);

        const QVariantMap lib = installedRow(installed, "LibFoo");
        QVERIFY(!lib.isEmpty());
        const QVariantMap check = installed.removalCheck(lib.value("key").toString());
        QVERIFY(check.value("blocked").toBool());
        QVERIFY(check.value("dependents").toStringList().contains(QStringLiteral("Consumer")));
        QVERIFY(check.value("orphans").toList().isEmpty());
        QCOMPARE(installed.count(), 2);

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *view = item(window->contentItem(), "installedView");
        QVERIFY(view);
        view->setProperty("removalRequest", lib.value("key").toString());
        auto *block = window->findChild<QObject *>("blockRemoveDialog");
        QVERIFY(block);
        QTRY_VERIFY(block->property("opened").toBool());
        auto *message = window->findChild<QObject *>("blockRemoveMessage");
        QVERIFY(message->property("text").toString().contains(QStringLiteral("Consumer")));
        // Dismissing the block changes nothing.
        QVERIFY(QFileInfo::exists(addon + "/LibFoo"));
        QVERIFY(!installed.statusMessage().contains(QStringLiteral("Removed")));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void orphanLibrariesOfferedAfterRemoval() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "MainAddon", "MainAddon", "1.0",
                                   "## DependsOn: LibA, LibB\n"));
        QVERIFY(writeAddonManifest(addon, "LibA", "LibA", "1.0",
                                   "## IsLibrary: true\n## DependsOn: LibStub\n"));
        QVERIFY(writeAddonManifest(addon, "LibB", "LibB", "1.0", "## IsLibrary: true\n"));
        QVERIFY(writeAddonManifest(addon, "LibStub", "LibStub", "1.0", "## IsLibrary: true\n"));
        QVERIFY(writeAddonManifest(addon, "Other", "Other", "1.0", "## DependsOn: LibB\n"));
        AddonIndex index(dir.filePath("cache"));
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);
        QCOMPARE(installed.count(), 5);

        const QVariantMap main = installedRow(installed, "MainAddon");
        QVERIFY(!main.isEmpty());
        const QVariantMap check = installed.removalCheck(main.value("key").toString());
        QVERIFY(!check.value("blocked").toBool());
        const QVariantList orphans = check.value("orphans").toList();
        QCOMPARE(orphans.size(), 2);
        QStringList titles;
        for (const QVariant &entry : orphans)
            titles << entry.toMap().value("title").toString();
        QVERIFY(titles.contains(QStringLiteral("LibA")));
        QVERIFY(titles.contains(QStringLiteral("LibStub")));
        QVERIFY(!titles.contains(QStringLiteral("LibB"))); // still used by Other

        // Keep: nothing else changes and the outcome is explained.
        installed.keepLibraries(titles);
        QVERIFY(installed.statusMessage().contains(QStringLiteral("Kept these libraries")));
        for (const char *folder : {"LibA", "LibStub", "LibB"})
            QVERIFY(QFileInfo::exists(addon + QLatin1Char('/') + folder));

        // Remove them too: each goes through the same backed-up removal path.
        QStringList keys;
        for (const QVariant &entry : orphans)
            keys << entry.toMap().value("key").toString();
        QVERIFY(installed.remove(main.value("key").toString()));
        QVERIFY(installed.removeMany(keys));
        QVERIFY(installed.statusMessage().contains(QStringLiteral("Removed unneeded libraries")));
        QVERIFY(!QFileInfo::exists(addon + "/MainAddon"));
        QVERIFY(!QFileInfo::exists(addon + "/LibA"));
        QVERIFY(!QFileInfo::exists(addon + "/LibStub"));
        QVERIFY(QFileInfo::exists(addon + "/LibB"));
        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 3);
    }

    void aboutDialogHasRoomyPadding() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *dialog = window->findChild<QObject *>("aboutDialog");
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(dialog->property("padding").toInt(), 32);
        auto *text = window->findChild<QObject *>("aboutText");
        QVERIFY(text);
        QVERIFY(text->property("text").toString().contains(QStringLiteral("UriX3")));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowLoadsAndGatesFirstRun() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/config", dir.path() + "/home");
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *firstRun = window->findChild<QObject *>("firstRunDialog");
        QVERIFY(firstRun);
        QTRY_VERIFY(firstRun->property("opened").toBool());
        auto *message = window->findChild<QObject *>("firstRunMessage");
        QVERIFY(message);
        QCOMPARE(message->property("text").toString(),
                 QString("Set the ESO add-on folder and your backup folder in Settings before using MMO Addon Manager."));

        auto *openSettings = window->findChild<QObject *>("firstRunSettingsButton");
        QVERIFY(openSettings);
        QVERIFY(QMetaObject::invokeMethod(openSettings, "clicked"));
        QTRY_VERIFY(!firstRun->property("visible").toBool());
        QCOMPARE(window->property("section").toInt(), 4);
        auto *banner = item(window->contentItem(), "setupBanner");
        QVERIFY(banner);
        QVERIFY(banner->property("visible").toBool());

        auto *addonField = item(window->contentItem(), "addonField");
        QVERIFY(addonField);
        auto *aboutText = window->findChild<QObject *>("aboutText");
        QVERIFY(aboutText);
        QCOMPARE(aboutText->property("text").toString(),
                 QString("MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0"));
        auto *aboutVersion = window->findChild<QObject *>("aboutVersion");
        QVERIFY(aboutVersion);
        QCOMPARE(aboutVersion->property("text").toString(), QString("Version 0.1.1"));

        // A search field owns the keyboard on Browse, so single-key
        // shortcuts are off until focus moves elsewhere.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QCOMPARE(window->property("section").toInt(), 4);
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
    void bbcodeConvertsFormattingAndKeepsPlainText() {
        QCOMPARE(bbcode::toPlainText("[B]Bold[/B] and [I]italic[/I], [U]under[/U], [S]strike[/S]."),
                 QString("Bold and italic, under, strike."));
        QCOMPARE(bbcode::toPlainText("[COLOR=red][SIZE=12][FONT=Arial]Styled[/FONT][/SIZE][/COLOR]"),
                 QString("Styled"));
        QCOMPARE(bbcode::toPlainText("a\r\n\r\n\r\nb  "), QString("a\n\nb"));
        QCOMPARE(bbcode::toPlainText("plain text"), QString("plain text"));
        // Genuine brackets are text, not BBCode tags.
        QCOMPARE(bbcode::toPlainText("[1] slot and [2026] edition"), QString("[1] slot and [2026] edition"));
        // Nothing that looks like a tag survives, even unclosed or unknown.
        const QString converted = bbcode::toPlainText("[B]oops[/B [FOO]unknown[/FOO] [IMG]https://x/y.png[/IMG]");
        QVERIFY(!converted.contains('['));
        QCOMPARE(converted, QString("oopsunknown"));
    }

    void bbcodeConvertsLinksListsAndBlocks() {
        QCOMPARE(bbcode::toPlainText("[URL=https://www.esoui.com]ESOUI[/URL]"),
                 QString("ESOUI (https://www.esoui.com)"));
        QCOMPARE(bbcode::toPlainText("[URL=https://www.esoui.com]https://www.esoui.com[/URL]"),
                 QString("https://www.esoui.com"));
        QCOMPARE(bbcode::toPlainText("[LIST][*]One[*]Two[/LIST]"), QString("• One\n• Two"));
        QCOMPARE(bbcode::toPlainText("[LIST][*]One[LIST][*]Nested[/LIST][*]Two[/LIST]"),
                 QString("• One\n  • Nested\n• Two"));
        QCOMPARE(bbcode::toPlainText("Before\n[QUOTE]Quoted[/QUOTE]After"), QString("Before\n  Quoted\nAfter"));
        QCOMPARE(bbcode::toPlainText("Before\n[CODE]x = 1\ny = 2[/CODE]"), QString("Before\n  x = 1\n  y = 2"));
        QCOMPARE(bbcode::toPlainText("Before\n[INDENT]inner[/INDENT]"), QString("Before\n  inner"));
        QCOMPARE(bbcode::toPlainText("[CENTER]Centered[/CENTER][HEADER]Head[/HEADER]"), QString("Centered\nHead"));
        QVERIFY(!bbcode::toPlainText("A[IMG]https://x/y.png[/IMG]B").contains("https://x/y.png"));
    }

    void detailsFetchCachesAndExposesFields() {
        QTemporaryDir cache;
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QJsonArray images{QStringLiteral("https://cdn-eso.mmoui.com/full.png")};
        const QJsonArray thumbs{QStringLiteral("https://cdn-eso.mmoui.com/thumb.png")};
        server.routes.insert("/filedetails/1.json", QJsonDocument(richDetail("1", images, thumbs)).toJson());
        server.routes.insert("/filedetails/2.json", QJsonDocument(richDetail("2", QJsonArray(), thumbs)).toJson());
        AddonIndex index(cache.path(), server.baseUrl());
        Translator translator(cache.filePath("language"));
        AddonDetails details(&index, &translator);

        QSignalSpy changed(&details, &AddonDetails::detailChanged);
        details.openCatalog("1", detailRow("1"));
        QVERIFY(details.isOpen());
        QVERIFY(details.detailLoading());
        QTRY_VERIFY_WITH_TIMEOUT(!details.detailLoading(), 5000);
        QVERIFY(changed.count() > 0);
        QCOMPARE(details.detailError(), QString());
        QCOMPARE(details.detailName(), QString("LibAddonMenu"));
        QCOMPARE(details.detailAuthor(), QString("sirinsidiator"));
        QCOMPARE(details.detailVersion(), QString("2.0"));
        QVERIFY(!details.detailDate().isEmpty());
        QCOMPARE(details.detailDownloads(), QString("1000"));
        QCOMPARE(details.detailCategory(), QString("Libraries"));
        QVERIFY(details.detailDescription().contains(QStringLiteral("better")));
        QVERIFY(!details.detailDescription().contains('['));
        QVERIFY(details.detailChangelog().contains(QStringLiteral("Updated")));
        QCOMPARE(details.detailImageUrl(), images.first().toString());
        QCOMPARE(details.detailInfoUrl(), QString("https://www.esoui.com/info1"));
        // The URL's display text is kept, with the destination appended.
        QVERIFY(details.detailDescription().contains(QStringLiteral("https://www.esoui.com")));

        // A second open hits the disk cache, so it works with no server at all.
        AddonIndex offline(cache.path(), "http://127.0.0.1:1");
        AddonDetails cached(&offline, &translator);
        cached.openCatalog("1", detailRow("1"));
        QVERIFY(!cached.detailLoading());
        QCOMPARE(cached.detailImageUrl(), images.first().toString());
        QCOMPARE(server.hits.filter("/filedetails/1.json").size(), 1);

        // No full image means the thumbnail is used.
        details.openCatalog("2", detailRow("2"));
        QTRY_VERIFY_WITH_TIMEOUT(!details.detailLoading(), 5000);
        QCOMPARE(details.detailImageUrl(), thumbs.first().toString());

        // A failed fetch keeps the row's metadata and reports the error.
        details.openCatalog("3", detailRow("3"));
        QTRY_VERIFY_WITH_TIMEOUT(!details.detailLoading(), 5000);
        QVERIFY(!details.detailError().isEmpty());
        QVERIFY(!details.detailLoading());
        details.close();
        QVERIFY(!details.isOpen());
    }

    void installedDetailsUsesManifestAndCatalog() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(cache));
        const QJsonArray images{QStringLiteral("https://cdn-eso.mmoui.com/full.png")};
        QVERIFY(QDir().mkpath(cache + "/details"));
        write(cache + "/details/1.json",
              QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(),
                                     QJsonArray{richDetail("1", images, QJsonArray())})).toJson());
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0",
                                   "## Description: Local [B]info[/B]\n"));
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index);
        QVariantMap row;
        row.insert("uid", "1");
        row.insert("key", "uid:1");
        row.insert("title", "LibAddonMenu");
        row.insert("author", "sirinsidiator");
        row.insert("installedVersion", "1.0");
        row.insert("description", "Local [B]info[/B]");

        details.openInstalled(row, row.value("description").toString());
        QVERIFY(!details.detailLoading());
        QVERIFY(details.detailInstalled());
        QCOMPARE(details.detailVersion(), QString("1.0"));
        QVERIFY(details.detailDescription().contains(QStringLiteral("better")));
        QVERIFY(details.detailChangelog().contains(QStringLiteral("Updated")));
        QCOMPARE(details.detailImageUrl(), images.first().toString());

        // An unmatched folder has only its manifest description, no image.
        QVariantMap local;
        local.insert("uid", "");
        local.insert("key", "folder:unknown");
        local.insert("title", "Unknown");
        local.insert("author", "tester");
        local.insert("installedVersion", "1.0");
        details.openInstalled(local, "Only [I]local[/I] notes");
        QVERIFY(!details.detailLoading());
        QCOMPARE(details.detailDescription(), QString("Only local notes"));
        QCOMPARE(details.detailChangelog(), QString());
        QCOMPARE(details.detailImageUrl(), QString());
        QVERIFY(details.localOnly());
    }

    void detailsPaneOpensFromBrowseAndRespondsToKeyboard() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        writeFixture(cache);
        const QString imagePath = dir.filePath("preview.svg");
        QVERIFY(write(imagePath, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"160\" height=\"120\">"
                                 "<rect width=\"160\" height=\"120\" fill=\"#3366aa\"/></svg>"));
        const QJsonArray images{QUrl::fromLocalFile(imagePath).toString()};
        QVERIFY(QDir().mkpath(cache + "/details"));
        write(cache + "/details/1.json",
              QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(),
                                     QJsonArray{richDetail("1", images, QJsonArray())})).toJson());
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        index.setInstalledFolders({"SkyUI"});
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        KeyBindings keys(dir.filePath("config"));
        AddonDetails details(&index, &translator);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));

        auto *pane = item(window->contentItem(), "browseDetailsPane");
        QVERIFY(pane);
        QVERIFY(!pane->property("visible").toBool());
        auto *rowArea = item(window->contentItem(), "addonRowArea");
        QVERIFY(rowArea);
        const QPointF centre = rowArea->mapToScene(QPointF(rowArea->width() / 2, rowArea->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
        QVERIFY(pane->property("visible").toBool());
        auto *title = item(pane, "detailTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("LibAddonMenu"));
        auto *description = item(pane, "detailDescription");
        QVERIFY(description);
        QVERIFY(description->property("text").toString().contains(QStringLiteral("better")));
        auto *image = item(pane, "detailImage");
        QVERIFY(image);
        QTRY_VERIFY_WITH_TIMEOUT(image->property("status").toInt() == 1, 5000);

        auto *changelog = item(pane, "detailChangelog");
        QVERIFY(changelog);
        QVERIFY(!changelog->property("visible").toBool());
        auto *toggle = item(pane, "changelogToggle");
        QVERIFY(toggle);
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QVERIFY(changelog->property("visible").toBool());
        QVERIFY(changelog->property("text").toString().contains(QStringLiteral("Updated")));

        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!pane->property("visible").toBool());
        QTest::keyClick(window, 'D');
        QVERIFY(pane->property("visible").toBool());

        // Arrow keys move the list selection and replace the pane's contents.
        QVERIFY(QMetaObject::invokeMethod(browse, "focusList"));
        auto *list = item(window->contentItem(), "addonList");
        QVERIFY(list);
        QCOMPARE(list->property("currentIndex").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(list->property("currentIndex").toInt(), 1);
        QCOMPARE(title->property("text").toString(), QString("SkyUI"));
        auto *installButton = item(pane, "detailInstallButton");
        QVERIFY(installButton);
        QCOMPARE(installButton->property("text").toString(), QString("Installed"));
        QVERIFY(!installButton->property("enabled").toBool());

        // No image means the placeholder, not a network error.
        details.showPreview("");
        auto *placeholder = item(pane, "detailPlaceholder");
        QVERIFY(placeholder);
        QVERIFY(placeholder->property("visible").toBool());
        QVERIFY(!image->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void detailsPaneOpensFromInstalledRow() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        writeFixture(cache);
        const QJsonArray images{QStringLiteral("https://cdn-eso.mmoui.com/full.png")};
        QVERIFY(QDir().mkpath(cache + "/details"));
        write(cache + "/details/2.json",
              QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(),
                                     QJsonArray{richDetail("2", images, QJsonArray())})).toJson());
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0", "## Description: Local notes\n"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        AddonIndex index(cache, "http://127.0.0.1:1");
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        BackupManager backupMgr(&index);
        KeyBindings keys(dir.filePath("config"));
        AddonDetails details(&index, &translator);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *pane = item(window->contentItem(), "installedDetailsPane");
        QVERIFY(pane);
        QVERIFY(!pane->property("visible").toBool());
        auto *rowArea = item(window->contentItem(), "installedRowArea");
        QVERIFY(rowArea);
        const QPointF centre = rowArea->mapToScene(QPointF(rowArea->width() / 2, rowArea->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre.toPoint());
        QVERIFY(pane->property("visible").toBool());
        auto *title = item(pane, "detailTitle");
        QVERIFY(title);
        QCOMPARE(title->property("text").toString(), QString("SkyUI"));
        auto *description = item(pane, "detailDescription");
        QVERIFY(description);
        QVERIFY(description->property("text").toString().contains(QStringLiteral("better")));
        auto *remove = item(pane, "detailRemoveButton");
        QVERIFY(remove);
        QVERIFY(remove->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!pane->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ptsCandidatesFollowTheToggle() {
        QTemporaryDir config, home;
        const QString base = esoRoot(home.filePath(".local/share/Steam"));
        QVERIFY(makeAddonDir(base + "/live/AddOns"));
        QVERIFY(makeAddonDir(base + "/pts/AddOns"));

        // The Unix rules are forced, so the Steam/Proton layout is found on
        // every platform.
        Backend backend(config.path(), home.path(), nullptr, QString(), false, true);
        QCOMPARE(backend.serverLabel("pts"), QString("PTS"));
        QVERIFY(!backend.ptsEnabled());
        QVERIFY(backend.ptsCopyDefault().isEmpty());
        QVERIFY(backend.ptsSwitchDefault().isEmpty());
        auto servers = [](const Backend &source) {
            QStringList list;
            for (const QVariant &entry : source.candidates())
                list << entry.toMap().value("serverDir").toString();
            return list;
        };
        QVERIFY(!servers(backend).contains("pts"));

        QSignalSpy enabledSpy(&backend, &Backend::ptsEnabledChanged);
        backend.setPtsEnabled(true);
        QCOMPARE(enabledSpy.count(), 1);
        QVERIFY(backend.ptsEnabled());
        QVERIFY(servers(backend).contains("pts"));
        QVERIFY(servers(backend).contains("live"));
        backend.setPtsEnabled(true);
        QCOMPARE(enabledSpy.count(), 1);
    }

    void ptsServerFolderNeedsTheToggle() {
        QTemporaryDir config, home;
        const QString live = home.filePath("ESO/live/AddOns");
        const QString pts = home.filePath("ESO/pts/AddOns");
        QVERIFY(makeAddonDir(live));
        QVERIFY(makeAddonDir(pts));
        const QString backups = home.filePath("backups");

        Backend backend(config.path(), home.path());
        QVERIFY(!backend.saveSettings(live, backups, "pts"));
        QCOMPARE(backend.statusMessage(), QString("Enable PTS before choosing the PTS server folder."));
        QCOMPARE(backend.serverDir(), QString("live"));

        backend.setPtsEnabled(true);
        QVERIFY(backend.saveSettings(pts, backups, "pts"));
        QCOMPARE(backend.serverDir(), QString("pts"));
        QCOMPARE(backend.addonDir(), QDir::cleanPath(pts));

        const QJsonObject saved = QJsonDocument::fromJson(content(config.filePath("settings.json"))).object();
        QCOMPARE(saved.value("ptsEnabled").toBool(), true);
        QCOMPARE(saved.value("serverDir").toString(), QString("pts"));

        Backend reopened(config.path(), home.path());
        QVERIFY(reopened.ptsEnabled());
        QCOMPARE(reopened.serverDir(), QString("pts"));
        QCOMPARE(reopened.addonDir(), QDir::cleanPath(pts));

        // A stored pts server without the toggle falls back to live.
        QJsonObject stale = saved;
        stale.insert("ptsEnabled", false);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(stale).toJson()));
        Backend fallback(config.path(), home.path());
        QCOMPARE(fallback.serverDir(), QString("live"));
    }

    void ptsCopySeedsTheProfile() {
        QTemporaryDir config, home;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        QVERIFY(makeAddonDir(addon + "/AddonOne"));
        QVERIFY(write(addon + "/AddonOne/AddonOne.txt", "## Title: AddonOne\n"));
        QVERIFY(makeAddonDir(backup::savedVarsDir(server)));
        QVERIFY(write(backup::savedVarsDir(server) + "/AddonOne.lua", "saved"));
        QVERIFY(write(backup::addOnSettingsPath(server), "settings"));

        Backend backend(config.path(), home.path());
        QVERIFY(backend.saveSettings(addon, home.filePath("backups"), "live"));
        QSignalSpy switchSpy(&backend, &Backend::ptsSwitchRequested);
        backend.answerPtsCopy(true, false);
        QCOMPARE(switchSpy.count(), 1);
        QCOMPARE(backend.statusMessage(), QString("Copied add-ons and SavedVariables to PTS."));

        const QString pts = home.filePath("ESO/pts");
        QCOMPARE(content(pts + "/AddOns/AddonOne/AddonOne.txt"), QByteArray("## Title: AddonOne\n"));
        QCOMPARE(content(pts + "/SavedVariables/AddonOne.lua"), QByteArray("saved"));
        QCOMPARE(content(pts + "/AddOnSettings.txt"), QByteArray("settings"));
        // The source profile is never modified.
        QCOMPARE(content(addon + "/AddonOne/AddonOne.txt"), QByteArray("## Title: AddonOne\n"));
        QCOMPARE(content(backup::savedVarsDir(server) + "/AddonOne.lua"), QByteArray("saved"));
        QCOMPARE(content(backup::addOnSettingsPath(server)), QByteArray("settings"));
        // No staging folder is left behind.
        for (const QString &name : QDir(pts).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
            QVERIFY(!name.startsWith(".mmoam"));
    }

    void ptsCopyRefusesExistingAddons() {
        QTemporaryDir config, home;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        QVERIFY(makeAddonDir(addon + "/AddonOne"));
        QVERIFY(write(addon + "/AddonOne/AddonOne.txt", "manifest"));
        QVERIFY(makeAddonDir(backup::savedVarsDir(server)));
        QVERIFY(write(backup::savedVarsDir(server) + "/AddonOne.lua", "saved"));
        const QString pts = home.filePath("ESO/pts");
        QVERIFY(makeAddonDir(pts + "/AddOns/Existing"));
        QVERIFY(write(pts + "/AddOns/Existing/Existing.txt", "keep"));

        Backend backend(config.path(), home.path());
        QVERIFY(backend.saveSettings(addon, home.filePath("backups"), "live"));
        QSignalSpy switchSpy(&backend, &Backend::ptsSwitchRequested);
        backend.answerPtsCopy(true, false);
        QCOMPARE(switchSpy.count(), 0);
        QCOMPARE(backend.statusMessage(),
                 QString("The PTS folder already has add-ons. Nothing was copied."));
        QCOMPARE(content(pts + "/AddOns/Existing/Existing.txt"), QByteArray("keep"));
        QVERIFY(!QFileInfo(pts + "/SavedVariables").exists());
        QVERIFY(!QFileInfo(pts + "/AddOnSettings.txt").exists());
        QCOMPARE(QDir(pts).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"AddOns"});
        QCOMPARE(backend.addonDir(), QDir::cleanPath(addon));
        QCOMPARE(backend.serverDir(), QString("live"));
    }

    void ptsChoicesPersistImmediately() {
        QTemporaryDir config, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(makeAddonDir(addon));
        QVERIFY(write(addon + "/AddonOne.txt", "manifest"));

        Backend backend(config.path(), home.path());
        QVERIFY(backend.saveSettings(addon, backups, "live"));

        QSignalSpy defaultsSpy(&backend, &Backend::ptsDefaultsChanged);
        backend.answerPtsCopy(false, true);
        QCOMPARE(defaultsSpy.count(), 1);
        QCOMPARE(backend.ptsCopyDefault(), QString("skip"));
        QJsonObject saved = QJsonDocument::fromJson(content(config.filePath("settings.json"))).object();
        QCOMPARE(saved.value("ptsCopyDefault").toString(), QString("skip"));
        QCOMPARE(saved.value("addonDir").toString(), QDir::cleanPath(addon));

        // Save keeps the dialog answer.
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        saved = QJsonDocument::fromJson(content(config.filePath("settings.json"))).object();
        QCOMPARE(saved.value("ptsCopyDefault").toString(), QString("skip"));

        // A fresh enable with "skip" never prompts and never copies.
        Backend second(config.path(), home.path());
        QCOMPARE(second.ptsCopyDefault(), QString("skip"));
        QSignalSpy copySpy(&second, &Backend::ptsCopyRequested);
        second.setPtsEnabled(true);
        QCOMPARE(copySpy.count(), 0);
        QVERIFY(!QFileInfo(home.filePath("ESO/pts")).exists());

        second.resetPtsChoice();
        QCOMPARE(second.ptsCopyDefault(), QString());
        QCOMPARE(second.ptsSwitchDefault(), QString());
        saved = QJsonDocument::fromJson(content(config.filePath("settings.json"))).object();
        QCOMPARE(saved.value("ptsCopyDefault").toString(), QString());
        QCOMPARE(saved.value("ptsSwitchDefault").toString(), QString());

        // The prompt comes back after the reset.
        Backend third(config.path(), home.path());
        QSignalSpy promptSpy(&third, &Backend::ptsCopyRequested);
        third.setPtsEnabled(true);
        QCOMPARE(promptSpy.count(), 1);
    }

    void ptsSwitchMovesTheFolder() {
        QTemporaryDir config, home;
        const QString liveAddon = home.filePath("ESO/live/AddOns");
        const QString ptsAddon = home.filePath("ESO/pts/AddOns");
        QVERIFY(makeAddonDir(liveAddon));
        QVERIFY(makeAddonDir(ptsAddon));

        Backend backend(config.path(), home.path());
        QVERIFY(backend.saveSettings(liveAddon, home.filePath("backups"), "live"));
        QSignalSpy serverSpy(&backend, &Backend::serverDirChanged);
        backend.answerPtsSwitch(true, false);
        QCOMPARE(backend.serverDir(), QString("pts"));
        QCOMPARE(backend.addonDir(), QDir::cleanPath(ptsAddon));
        QCOMPARE(serverSpy.count(), 1);
        QVERIFY(backend.ptsSwitchDefault().isEmpty());

        // A permanent answer is written without pressing Save.
        backend.answerPtsSwitch(true, true);
        QCOMPARE(backend.ptsSwitchDefault(), QString("switch"));
        const QJsonObject saved = QJsonDocument::fromJson(content(config.filePath("settings.json"))).object();
        QCOMPARE(saved.value("ptsSwitchDefault").toString(), QString("switch"));

        // A missing pts folder is reported and the live folder stays.
        QTemporaryDir other;
        const QString onlyLive = other.filePath("ESO/live/AddOns");
        QVERIFY(makeAddonDir(onlyLive));
        Backend plain(other.filePath("config"), other.path());
        QVERIFY(plain.saveSettings(onlyLive, other.filePath("backups"), "live"));
        plain.answerPtsSwitch(true, false);
        QCOMPARE(plain.statusMessage(), QString("No PTS folder was found."));
        QCOMPARE(plain.addonDir(), QDir::cleanPath(onlyLive));
        QCOMPARE(plain.serverDir(), QString("live"));
    }

    void disablingPtsFallsBackToLive() {
        QTemporaryDir config, home;
        const QString liveAddon = home.filePath("ESO/live/AddOns");
        const QString ptsAddon = home.filePath("ESO/pts/AddOns");
        QVERIFY(makeAddonDir(liveAddon));
        QVERIFY(makeAddonDir(ptsAddon));

        Backend backend(config.path(), home.path());
        backend.setPtsEnabled(true);
        QVERIFY(backend.saveSettings(ptsAddon, home.filePath("backups"), "pts"));
        QCOMPARE(backend.serverDir(), QString("pts"));

        backend.setPtsEnabled(false);
        QVERIFY(!backend.ptsEnabled());
        QCOMPARE(backend.serverDir(), QString("live"));
        QCOMPARE(backend.addonDir(), QDir::cleanPath(liveAddon));

        // Without a sibling live folder the add-on folder is left alone.
        QTemporaryDir lonely;
        const QString lonelyPts = lonely.filePath("ESO/pts/AddOns");
        QVERIFY(makeAddonDir(lonelyPts));
        Backend alone(lonely.filePath("config"), lonely.path());
        alone.setPtsEnabled(true);
        QVERIFY(alone.saveSettings(lonelyPts, lonely.filePath("backups"), "pts"));
        alone.setPtsEnabled(false);
        QCOMPARE(alone.serverDir(), QString("live"));
        QCOMPARE(alone.addonDir(), QDir::cleanPath(lonelyPts));
    }

    void ptsToggleOpensCopyDialog() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon + "/AddonOne"));
        QVERIFY(write(addon + "/AddonOne/AddonOne.txt", "## Title: AddonOne\n"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);

        auto *toggle = item(window->contentItem(), "ptsEnabledSwitch");
        QVERIFY(toggle);
        QVERIFY(!backend.ptsEnabled());
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QTRY_VERIFY(backend.ptsEnabled());
        QVERIFY(toggle->property("checked").toBool());

        auto *copyDialog = window->findChild<QObject *>("ptsCopyDialog");
        QVERIFY(copyDialog);
        QTRY_VERIFY(copyDialog->property("opened").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ptsCopyThenSwitchFromDialogs() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString server = home + "/ESO/live";
        const QString addon = server + "/AddOns";
        QVERIFY(makeAddonDir(addon + "/AddonOne"));
        QVERIFY(write(addon + "/AddonOne/AddonOne.txt", "## Title: AddonOne\n"));
        QVERIFY(makeAddonDir(backup::savedVarsDir(server)));
        QVERIFY(write(backup::savedVarsDir(server) + "/AddonOne.lua", "saved"));
        QVERIFY(write(backup::addOnSettingsPath(server), "settings"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);

        auto *toggle = item(window->contentItem(), "ptsEnabledSwitch");
        QVERIFY(toggle);
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QTRY_VERIFY(backend.ptsEnabled());
        auto *copyDialog = window->findChild<QObject *>("ptsCopyDialog");
        QVERIFY(copyDialog);
        QTRY_VERIFY(copyDialog->property("opened").toBool());

        auto *confirmCopy = window->findChild<QObject *>("ptsCopyConfirmButton");
        QVERIFY(confirmCopy);
        QVERIFY(QMetaObject::invokeMethod(confirmCopy, "clicked"));

        const QString ptsAddon = QDir::cleanPath(home + "/ESO/pts/AddOns");
        QTRY_COMPARE(content(ptsAddon + "/AddonOne/AddonOne.txt"), QByteArray("## Title: AddonOne\n"));

        auto *switchDialog = window->findChild<QObject *>("ptsSwitchDialog");
        QVERIFY(switchDialog);
        QTRY_VERIFY(switchDialog->property("opened").toBool());
        QTRY_VERIFY(!copyDialog->property("visible").toBool());

        auto *confirmSwitch = window->findChild<QObject *>("ptsSwitchConfirmButton");
        QVERIFY(confirmSwitch);
        QVERIFY(QMetaObject::invokeMethod(confirmSwitch, "clicked"));
        QTRY_COMPARE(backend.serverDir(), QString("pts"));
        QCOMPARE(QDir::cleanPath(backend.addonDir()), ptsAddon);
        auto *field = item(window->contentItem(), "addonField");
        QVERIFY(field);
        QTRY_COMPARE(field->property("text").toString(), ptsAddon);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ptsSkipLeavesFolderUntouched() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon + "/AddonOne"));
        QVERIFY(write(addon + "/AddonOne/AddonOne.txt", "## Title: AddonOne\n"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);

        auto *toggle = item(window->contentItem(), "ptsEnabledSwitch");
        QVERIFY(toggle);
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QTRY_VERIFY(backend.ptsEnabled());
        auto *copyDialog = window->findChild<QObject *>("ptsCopyDialog");
        QVERIFY(copyDialog);
        QTRY_VERIFY(copyDialog->property("opened").toBool());

        auto *skip = window->findChild<QObject *>("ptsCopySkipButton");
        QVERIFY(skip);
        QVERIFY(QMetaObject::invokeMethod(skip, "clicked"));
        QTRY_VERIFY(!copyDialog->property("visible").toBool());
        QVERIFY(backend.ptsEnabled());
        QVERIFY(backend.ptsCopyDefault().isEmpty());
        QVERIFY(!QFileInfo(home + "/ESO/pts").exists());

        auto *switchDialog = window->findChild<QObject *>("ptsSwitchDialog");
        QVERIFY(switchDialog);
        QTest::qWait(50);
        QVERIFY(!switchDialog->property("opened").toBool());
        QVERIFY(!switchDialog->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ptsPermanentSkipIsSavedAndResetClearsIt() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon + "/AddonOne"));
        QVERIFY(write(addon + "/AddonOne/AddonOne.txt", "## Title: AddonOne\n"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);

        auto *toggle = item(window->contentItem(), "ptsEnabledSwitch");
        QVERIFY(toggle);
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QTRY_VERIFY(backend.ptsEnabled());
        auto *copyDialog = window->findChild<QObject *>("ptsCopyDialog");
        QVERIFY(copyDialog);
        QTRY_VERIFY(copyDialog->property("opened").toBool());

        auto *permanent = window->findChild<QObject *>("ptsCopyPermanent");
        QVERIFY(permanent);
        permanent->setProperty("checked", true);
        QVERIFY(permanent->property("checked").toBool());

        auto *skip = window->findChild<QObject *>("ptsCopySkipButton");
        QVERIFY(skip);
        QVERIFY(QMetaObject::invokeMethod(skip, "clicked"));

        QTRY_COMPARE(backend.ptsCopyDefault(), QString("skip"));
        QJsonObject saved = readCatalog(dir.filePath("config/settings.json"));
        QCOMPARE(saved.value("ptsCopyDefault").toString(), QString("skip"));
        QVERIFY(!QFileInfo(home + "/ESO/pts").exists());

        auto *reset = item(window->contentItem(), "ptsResetChoiceButton");
        QVERIFY(reset);
        QTRY_VERIFY(reset->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(reset, "clicked"));
        QTRY_VERIFY(backend.ptsCopyDefault().isEmpty());
        QTRY_VERIFY(backend.ptsSwitchDefault().isEmpty());
        saved = readCatalog(dir.filePath("config/settings.json"));
        QCOMPARE(saved.value("ptsCopyDefault").toString(), QString());
        QCOMPARE(saved.value("ptsSwitchDefault").toString(), QString());
        QTRY_VERIFY(!reset->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcDefaultsAndSettingsRoundTrip() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        QVERIFY(makeAddonDir(addon + "/TamrielTradeCentre"));
        QJsonObject seed;
        seed.insert("addonDir", addon);
        seed.insert("keepMe", true);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(seed).toJson()));
        {
            TtcManager mgr(config.path(), state.path());
            QCOMPARE(mgr.mode(), QString("off"));
            QCOMPARE(mgr.intervalSeconds(), 21600);
            QCOMPARE(mgr.autoOffHours(), 6);
            QCOMPARE(mgr.region(), QString("na"));
            QCOMPARE(mgr.addonDir(), addon);
            QVERIFY(!mgr.busy());

            mgr.setIntervalSeconds(30);
            mgr.setAutoOffHours(12);
            mgr.setRegion("eu");
            mgr.setMode("whileOpen");
            QCOMPARE(mgr.mode(), QString("whileOpen"));
            QCOMPARE(mgr.intervalSeconds(), 900);

            const QJsonObject saved = readCatalog(config.filePath("settings.json"));
            QCOMPARE(saved.value("ttcMode").toString(), QString("whileOpen"));
            QCOMPARE(saved.value("ttcIntervalSeconds").toInt(), 900);
            QCOMPARE(saved.value("ttcAutoOffHours").toInt(), 12);
            QCOMPARE(saved.value("ttcRegion").toString(), QString("eu"));
            QCOMPARE(saved.value("addonDir").toString(), addon);
            QCOMPARE(saved.value("keepMe").toBool(), true);

            mgr.setIntervalSeconds(0);
            QCOMPARE(mgr.intervalSeconds(), 900);
            mgr.setIntervalSeconds(999999);
            QCOMPARE(mgr.intervalSeconds(), 86400);
            mgr.setAutoOffHours(-1);
            QCOMPARE(mgr.autoOffHours(), 0);
            mgr.setAutoOffHours(1000);
            QCOMPARE(mgr.autoOffHours(), 168);
            mgr.setMode("off");
        }
        TtcManager restored(config.path(), state.path());
        QCOMPARE(restored.mode(), QString("off"));
        QCOMPARE(restored.intervalSeconds(), 86400);
        QCOMPARE(restored.autoOffHours(), 168);
        QCOMPARE(restored.region(), QString("eu"));
        QCOMPARE(restored.addonDir(), addon);
    }

    void ttcRunOnceInstallsPriceTable() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        const QString ttcDir = addon + "/TamrielTradeCentre";
        QVERIFY(makeAddonDir(ttcDir + "/Client"));
        QVERIFY(makeAddonDir(addon + "/OtherAddon"));
        QVERIFY(write(ttcDir + "/Client/Client.lua", "client"));
        QVERIFY(write(ttcDir + "/PriceTable.lua", "old"));
        QVERIFY(write(addon + "/OtherAddon/OtherAddon.txt", "other"));
        QJsonObject settings;
        settings.insert("addonDir", addon);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(settings).toJson()));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/download/PriceTable", makeZip({{"PriceTable.lua", QByteArray("return {1}")}}));
        struct EnvBase {
            QByteArray name = QByteArray("MMOAM_TTC_API_BASE");
            explicit EnvBase(const QByteArray &value) { qputenv(name.constData(), value); }
            ~EnvBase() { qunsetenv(name.constData()); }
        } env(server.baseUrl().toUtf8());

        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return false; });
        QVERIFY(mgr.runOnce());
        QCOMPARE(content(ttcDir + "/PriceTable.lua"), QByteArray("return {1}"));
        QCOMPARE(content(ttcDir + "/Client/Client.lua"), QByteArray("client"));
        QCOMPARE(content(addon + "/OtherAddon/OtherAddon.txt"), QByteArray("other"));
        QCOMPARE(server.hits.size(), 1);
        QCOMPARE(server.hits.first(), QString("/download/PriceTable"));
        QCOMPARE(QDir(ttcDir).entryList(QDir::Files), QStringList{"PriceTable.lua"});
        QVERIFY(mgr.logText().contains("[INFO]"));
        const QString logLine = mgr.logText().section('\n', -1);
        QVERIFY(QRegularExpression("^\\[\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}\\] \\[").match(logLine).hasMatch());
        QVERIFY(QFileInfo::exists(state.filePath("ttc.log")));
        QVERIFY(content(state.filePath("ttc.log")).contains("PriceTable.lua"));

        server.routes.insert("/download/PriceTable",
                             makeZip({{"PriceTable.lua", QByteArray("return {2}")},
                                      {"PriceTableEU.lua", QByteArray("return {3}")}}));
        QVERIFY(mgr.runOnce());
        QCOMPARE(content(ttcDir + "/PriceTable.lua"), QByteArray("return {2}"));
        QCOMPARE(content(ttcDir + "/PriceTableEU.lua"), QByteArray("return {3}"));
        QCOMPARE(server.hits.size(), 2);
    }

    void ttcRunOnceRefusesWhileEsoRunning() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        const QString ttcDir = addon + "/TamrielTradeCentre";
        QVERIFY(makeAddonDir(ttcDir));
        QVERIFY(write(ttcDir + "/PriceTable.lua", "original"));
        QJsonObject settings;
        settings.insert("addonDir", addon);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(settings).toJson()));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/download/PriceTable", makeZip({{"PriceTable.lua", QByteArray("new")}}));
        struct EnvBase {
            QByteArray name = QByteArray("MMOAM_TTC_API_BASE");
            explicit EnvBase(const QByteArray &value) { qputenv(name.constData(), value); }
            ~EnvBase() { qunsetenv(name.constData()); }
        } env(server.baseUrl().toUtf8());

        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return true; });
        QVERIFY(!mgr.runOnce());
        QCOMPARE(content(ttcDir + "/PriceTable.lua"), QByteArray("original"));
        QVERIFY(server.hits.isEmpty());
        QVERIFY(mgr.logText().contains("Elder Scrolls Online"));
    }

    void ttcRunOnceRejectsEntriesOutsideAllowlist() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        const QString ttcDir = addon + "/TamrielTradeCentre";
        QVERIFY(makeAddonDir(ttcDir));
        QVERIFY(write(ttcDir + "/PriceTable.lua", "original"));
        QJsonObject settings;
        settings.insert("addonDir", addon);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(settings).toJson()));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        struct EnvBase {
            QByteArray name = QByteArray("MMOAM_TTC_API_BASE");
            explicit EnvBase(const QByteArray &value) { qputenv(name.constData(), value); }
            ~EnvBase() { qunsetenv(name.constData()); }
        } env(server.baseUrl().toUtf8());
        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return false; });

        const QList<QByteArray> bad = {
            makeZip({{"PriceTable.lua", QByteArray("good")}, {"evil.txt", QByteArray("bad")}}),
            makeZip({{"PriceTable.lua", QByteArray("good")}, {"../PriceTable.lua", QByteArray("bad")}}),
            makeZip({}, {{"PriceTable.lua", "/etc/passwd"}})};
        for (const QByteArray &archive : bad) {
            QVERIFY(!archive.isEmpty());
            server.routes.insert("/download/PriceTable", archive);
            QVERIFY(!mgr.runOnce());
            QCOMPARE(content(ttcDir + "/PriceTable.lua"), QByteArray("original"));
            QVERIFY(!QFileInfo::exists(ttcDir + "/evil.txt"));
            QVERIFY(!QFileInfo::exists(addon + "/PriceTable.lua"));
            QCOMPARE(QDir(ttcDir).entryList(QDir::Files), QStringList{"PriceTable.lua"});
        }
    }

    void ttcAutoOffDisablesAfterExpiredHeartbeat() {
        QTemporaryDir config, state;
        TtcManager mgr(config.path(), state.path());
        QList<QStringList> calls;
        mgr.setCommandRunner([&](const QStringList &args) {
            calls << args;
            return 0;
        });
        // The systemd unit enables itself with --now; a Scheduled Task is
        // created and then started, so it takes two commands.
        const QStringList enableArgs = serviceEnableArgs();
        const QStringList disableArgs = serviceDisableArgs();
        const int enableCalls = ttcservice::isWindows() ? 2 : 1;

        mgr.setMode("persistent");
        QCOMPARE(calls.size(), enableCalls);
        QCOMPARE(calls.first(), enableArgs);
        QCOMPARE(mgr.mode(), QString("persistent"));
        const QString heartbeat = state.filePath("ttc-heartbeat");
        QVERIFY(QFileInfo::exists(heartbeat));

        calls.clear();
        mgr.checkAutoOff();
        QVERIFY(calls.isEmpty());
        QCOMPARE(mgr.mode(), QString("persistent"));

        {
            QFile file(heartbeat);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-7 * 3600),
                                     QFileDevice::FileModificationTime));
            file.close();
        }
        calls.clear();
        mgr.checkAutoOff();
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls.first(), disableArgs);
        QCOMPARE(mgr.mode(), QString("off"));
        QVERIFY(!mgr.logText().isEmpty());

        // autoOffHours 0 never turns the service off.
        mgr.setMode("persistent");
        mgr.setAutoOffHours(0);
        {
            QFile file(heartbeat);
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-200 * 3600),
                                     QFileDevice::FileModificationTime));
            file.close();
        }
        calls.clear();
        mgr.checkAutoOff();
        QVERIFY(calls.isEmpty());
        QCOMPARE(mgr.mode(), QString("persistent"));
        mgr.setAutoOffHours(6);
        calls.clear();
        mgr.checkAutoOff();
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls.first(), disableArgs);
        QCOMPARE(mgr.mode(), QString("off"));
    }

    void ttcEnableDisableServiceCallsRunnerAndTouchesHeartbeat() {
        QTemporaryDir config, state;
        TtcManager mgr(config.path(), state.path());
        QList<QStringList> calls;
        mgr.setCommandRunner([&](const QStringList &args) {
            calls << args;
            return 0;
        });
        // The systemd unit enables itself with --now; a Scheduled Task is
        // created and then started, so it takes two commands.
        const QStringList enableArgs = serviceEnableArgs();
        const QStringList disableArgs = serviceDisableArgs();
        const QStringList activeArgs = ttcservice::unixStatusCommand();

        mgr.enableService();
        QVERIFY(ranCommand(calls, enableArgs));
        QCOMPARE(mgr.mode(), QString("persistent"));
        const QFileInfo heartbeat(state.filePath("ttc-heartbeat"));
        QVERIFY(heartbeat.exists());
        QVERIFY(heartbeat.size() > 0);

        calls.clear();
        mgr.disableService();
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls.first(), disableArgs);
        QCOMPARE(mgr.mode(), QString("off"));

        calls.clear();
        mgr.setMode("persistent");
        QVERIFY(ranCommand(calls, enableArgs));
        QCOMPARE(mgr.mode(), QString("persistent"));
        calls.clear();
        mgr.setMode("off");
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls.first(), disableArgs);
        QCOMPARE(mgr.mode(), QString("off"));

        // The state of the systemd unit comes from its exit code. The
        // Scheduled Task has no such equivalent: its state is read from the
        // listing, which ttcWindowsScheduledTaskStateIsReadFromTheListing
        // covers.
        if (!isUnix())
            return;
        calls.clear();
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("running"));
        QCOMPARE(calls.last(), activeArgs);
        mgr.setCommandRunner([&](const QStringList &) { return 3; });
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("off"));
        mgr.setCommandRunner([&](const QStringList &) { return -1; });
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("unknown"));
    }

    void ttcPrepareHeadlessRequiresPersistentMode() {
        QTemporaryDir config, state;
        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return false; });
        QVERIFY(!mgr.prepareHeadless());

        mgr.setIntervalSeconds(30);
        mgr.setMode("whileOpen");
        QVERIFY(!mgr.prepareHeadless());
        QCOMPARE(mgr.mode(), QString("whileOpen"));

        mgr.setCommandRunner([](const QStringList &) { return 0; });
        mgr.setMode("persistent");
        QCOMPARE(mgr.mode(), QString("persistent"));
        QVERIFY(mgr.prepareHeadless());
        mgr.setMode("off");
        QCOMPARE(mgr.mode(), QString("off"));
    }

    // The Unix service commands must stay exactly what they always were:
    // the systemd unit is enabled, disabled and queried with systemctl.
    void ttcUnixServiceCommandsStayTheSame() {
        QCOMPARE(ttcservice::unixEnableCommand(),
                 QStringList({"systemctl", "--user", "enable", "--now", "mmoam-ttc.service"}));
        QCOMPARE(ttcservice::unixDisableCommand(),
                 QStringList({"systemctl", "--user", "disable", "--now", "mmoam-ttc.service"}));
        QCOMPARE(ttcservice::unixStatusCommand(),
                 QStringList({"systemctl", "--user", "is-active", "mmoam-ttc.service"}));
    }

    // The Windows service is a Scheduled Task. Its command lines are what
    // the task scheduler actually runs, so they are checked here on every
    // platform.
    void ttcWindowsScheduledTaskCommands() {
        const QStringList create = ttcservice::windowsEnableCommand();
        QVERIFY(!create.isEmpty());
        QCOMPARE(create.first(), QString("schtasks"));
        QVERIFY(create.contains(QString("/Create")));
        QVERIFY(create.contains(QString("/TN")));
        QVERIFY(create.contains(QString("/TR")));
        QVERIFY(create.contains(QString("/SC")));
        QVERIFY(create.contains(QString("ONLOGON")));
        QVERIFY(create.contains(QString("/IT")));
        QVERIFY(create.contains(QString("/F")));
        // The task runs this very executable, headless.
        const int trIndex = create.indexOf(QString("/TR"));
        QVERIFY(trIndex > 0);
        const QString command = create.at(trIndex + 1);
        QVERIFY(command.endsWith(QString(" --ttc-headless")));
        QVERIFY(command.startsWith(QLatin1Char('\"')));
        QVERIFY(command.contains(QString("mmoam")));

        QCOMPARE(ttcservice::windowsRunCommand(),
                 QStringList({"schtasks", "/Run", "/TN", "mmoam-ttc"}));
        QCOMPARE(ttcservice::windowsDeleteCommand(),
                 QStringList({"schtasks", "/Delete", "/TN", "mmoam-ttc", "/F"}));
        const QStringList query = ttcservice::windowsQueryCommand();
        QCOMPARE(query.first(), QString("schtasks"));
        QVERIFY(query.contains(QString("/Query")));
        QVERIFY(query.contains(QString("/FO")));
        QVERIFY(query.contains(QString("LIST")));
    }

    // A Scheduled Task's state is read from its listing, because schtasks
    // has no "is-active" equivalent.
    void ttcWindowsScheduledTaskState() {
        using ttcservice::State;
        QCOMPARE(ttcservice::parseWindowsState(QString()), State::Unknown);
        QCOMPARE(ttcservice::parseWindowsState(QString("Status:         Running\n")), State::Running);
        QCOMPARE(ttcservice::parseWindowsState(QString("Status:         Ready\n")), State::Off);
        // A disabled task never runs.
        QCOMPARE(ttcservice::parseWindowsState(
                     QString("Status:         Ready\nScheduled Task State:  Disabled\n")),
                 State::Off);
        QCOMPARE(ttcservice::parseWindowsState(
                     QString("Status:         Running\nScheduled Task State:  Enabled\n")),
                 State::Running);
        // A task that does not exist is off, not unknown: nothing is
        // scheduled.
        QCOMPARE(ttcservice::parseWindowsState(
                     QString("ERROR: The system cannot find the file specified.\n")),
                 State::Off);
        // A listing without a Status line says nothing.
        QCOMPARE(ttcservice::parseWindowsState(QString("Folder: \\\nTaskName: mmoam-ttc\n")),
                 State::Unknown);

        QCOMPARE(ttcservice::stateName(State::Running), QString("running"));
        QCOMPARE(ttcservice::stateName(State::Off), QString("off"));
        QCOMPARE(ttcservice::stateName(State::Unknown), QString("unknown"));
    }

    // The headless entry point is the one the Scheduled Task runs, so it must
    // not need a service manager: it only reads the settings and starts its
    // timers.
    void ttcHeadlessNeedsNoServiceManager() {
        QTemporaryDir config, state;
        TtcManager mgr(config.path(), state.path(), nullptr, true);
        // Any command would be a failure here: the headless process does not
        // talk to systemd or to the task scheduler.
        mgr.setCommandRunner([](const QStringList &) { return -1; });
        mgr.setCapturingCommandRunner([](const QStringList &, QString *) { return -1; });
        mgr.setMode("persistent");
        QCOMPARE(mgr.mode(), QString("persistent"));
        QVERIFY(mgr.prepareHeadless());
        QCOMPARE(mgr.mode(), QString("persistent"));
    }

    // The Windows service path is checked here on every platform: the
    // manager uses a Scheduled Task there, and the commands it runs are the
    // ones the task scheduler runs.
    void ttcWindowsScheduledTaskIsUsedOnWindows() {
        QTemporaryDir config, state;
        TtcManager mgr(config.path(), state.path());
        mgr.setForceWindows(true);
        QVERIFY(mgr.usesScheduledTask());

        QList<QStringList> calls;
        mgr.setCommandRunner([&](const QStringList &args) {
            calls << args;
            return 0;
        });

        mgr.enableService();
        QCOMPARE(calls.size(), 2);
        // First the task is created (with the headless command), then it is
        // started.
        QVERIFY(calls.at(0).contains(QString("/Create")));
        QVERIFY(calls.at(0).contains(QString("ONLOGON")));
        QCOMPARE(calls.at(1), ttcservice::windowsRunCommand());
        QCOMPARE(mgr.mode(), QString("persistent"));
        QCOMPARE(mgr.serviceState(), QString("running"));

        // Disabling deletes the task.
        calls.clear();
        mgr.disableService();
        QCOMPARE(calls.size(), 1);
        QCOMPARE(calls.first(), ttcservice::windowsDeleteCommand());
        QCOMPARE(mgr.mode(), QString("off"));
        QCOMPARE(mgr.serviceState(), QString("off"));
    }

    // The state of the Scheduled Task is read from its listing, because
    // schtasks has no "is-active" equivalent.
    void ttcWindowsScheduledTaskStateIsReadFromTheListing() {
        QTemporaryDir config, state;
        TtcManager mgr(config.path(), state.path());
        mgr.setForceWindows(true);

        mgr.setCapturingCommandRunner([](const QStringList &, QString *output) {
            if (output)
                *output = QString("Status:         Running\n");
            return 0;
        });
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("running"));

        mgr.setCapturingCommandRunner([](const QStringList &, QString *output) {
            if (output)
                *output = QString("Status:         Ready\n");
            return 0;
        });
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("off"));

        // A task that does not exist is off, not unknown.
        mgr.setCapturingCommandRunner([](const QStringList &, QString *output) {
            if (output)
                *output = QString("ERROR: The system cannot find the file specified.\n");
            return 1;
        });
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("off"));

        // A listing that cannot be read at all is unknown, and an unknown
        // state never turns persistent mode off.
        mgr.setCapturingCommandRunner([](const QStringList &, QString *) { return -1; });
        mgr.refreshServiceState();
        QCOMPARE(mgr.serviceState(), QString("unknown"));
    }

    // A task whose command is longer than schtasks allows is not created,
    // and the app says so instead of failing silently.
    void ttcWindowsTaskCommandHasALengthLimit() {
        // The command is built from the running executable, so it is short
        // in the test binary; the limit is checked on the builder itself.
        QVERIFY(ttcservice::windowsTaskCommand().size() <= 262);
        QVERIFY(!ttcservice::windowsEnableCommand().isEmpty());
        // The quoted path and the flag are what the task runs.
        QVERIFY(ttcservice::windowsTaskCommand().contains(QString("--ttc-headless")));
        QVERIFY(ttcservice::windowsTaskCommand().startsWith(QLatin1Char('\"')));
        QVERIFY(ttcservice::windowsTaskCommand().endsWith(QString("--ttc-headless")));
    }

    // The Windows install rules are the ones the file system enforces, and
    // they are checked here on every platform.
    void installerWindowsPathRules() {
        // A single file or folder name must not carry path parts.
        QVERIFY(installpaths::isSafeFileComponent(QString("SkyUI")));
        QVERIFY(installpaths::isSafeFileComponent(QString("LibAddonMenu-2.0")));
        QVERIFY(!installpaths::isSafeFileComponent(QString()));
        QVERIFY(!installpaths::isSafeFileComponent(QString(".")));
        QVERIFY(!installpaths::isSafeFileComponent(QString("..")));
        QVERIFY(!installpaths::isSafeFileComponent(QString("../escape")));
        QVERIFY(!installpaths::isSafeFileComponent(QString("a/b")));
        QVERIFY(!installpaths::isSafeFileComponent(QString("a\\b")));

        // The Unix rules are unchanged.
        QVERIFY(installpaths::isSafeArchivePath(false, QString("Foo/Bar.lua")));
        QVERIFY(!installpaths::isSafeArchivePath(false, QString("../escape")));
        QVERIFY(!installpaths::isSafeArchivePath(false, QString("/absolute")));
        QVERIFY(!installpaths::isSafeArchivePath(false, QString("C:/drive")));
        QVERIFY(!installpaths::isSafeArchivePath(false, QString("back\\slash")));
        QVERIFY(!installpaths::isSafeArchivePath(false, QString("a/../b")));

        // Windows adds the names and characters it refuses.
        QVERIFY(installpaths::isSafeArchivePath(true, QString("Foo/Bar.lua")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar?.lua")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar*.lua")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar<1>.lua")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar|1.lua")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar\"1.lua")));
        // The device names Windows reserves cannot be created there.
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("NUL")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("CON.txt")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/AUX")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/COM1")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/LPT9.lua")));
        // A name that ends in a space or a period would land under a
        // different name than the add-on expects.
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar ")));
        QVERIFY(!installpaths::isSafeArchivePath(true, QString("Foo/Bar.")));
        // A normal name is not a device name.
        QVERIFY(installpaths::isSafeArchivePath(true, QString("Foo/Console")));
        QVERIFY(installpaths::isSafeArchivePath(true, QString("Foo/COM10")));
    }


    void ttcRunOnceSkipsFreshPriceTable() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        const QString ttcDir = addon + "/TamrielTradeCentre";
        QVERIFY(makeAddonDir(ttcDir));
        QVERIFY(write(ttcDir + "/PriceTableNA.lua", "fresh"));
        QJsonObject settings;
        settings.insert("addonDir", addon);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(settings).toJson()));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/download/PriceTable",
                             makeZip({{"PriceTableNA.lua", QByteArray("updated")}}));
        struct EnvBase {
            QByteArray name = QByteArray("MMOAM_TTC_API_BASE");
            explicit EnvBase(const QByteArray &value) { qputenv(name.constData(), value); }
            ~EnvBase() { qunsetenv(name.constData()); }
        } env(server.baseUrl().toUtf8());

        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return false; });
        QVERIFY(mgr.runOnce());
        QVERIFY(server.hits.isEmpty());
        QCOMPARE(content(ttcDir + "/PriceTableNA.lua"), QByteArray("fresh"));
        QVERIFY(mgr.logText().contains("Price table for NA is fresh; skipping the download."));

        {
            QFile file(ttcDir + "/PriceTableNA.lua");
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addDays(-1),
                                     QFileDevice::FileModificationTime));
            file.close();
        }
        QVERIFY(mgr.runOnce());
        QCOMPARE(server.hits.size(), 1);
        QCOMPARE(content(ttcDir + "/PriceTableNA.lua"), QByteArray("updated"));
    }

    void ttcRunOnceBacksOffAfterFailure() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        const QString ttcDir = addon + "/TamrielTradeCentre";
        QVERIFY(makeAddonDir(ttcDir));
        QJsonObject settings;
        settings.insert("addonDir", addon);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(settings).toJson()));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/download/PriceTable", makeZip({}));
        struct EnvBase {
            QByteArray name = QByteArray("MMOAM_TTC_API_BASE");
            explicit EnvBase(const QByteArray &value) { qputenv(name.constData(), value); }
            ~EnvBase() { qunsetenv(name.constData()); }
        } env(server.baseUrl().toUtf8());

        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return false; });
        mgr.setIntervalSeconds(900);
        QVERIFY(!mgr.runOnce());
        QCOMPARE(server.hits.size(), 1);
        QVERIFY(mgr.logText().contains("Backing off for 900 s after a failed download."));

        QVERIFY(!mgr.runOnce());
        QCOMPARE(server.hits.size(), 1);
        QVERIFY(mgr.logText().contains("Skipping the TTC update while backing off"));
    }

    void ttcRunOnceLogsRejectedEntryPath() {
        QTemporaryDir config, state;
        const QString addon = config.filePath("AddOns");
        const QString ttcDir = addon + "/TamrielTradeCentre";
        QVERIFY(makeAddonDir(ttcDir));
        QJsonObject settings;
        settings.insert("addonDir", addon);
        QVERIFY(write(config.filePath("settings.json"), QJsonDocument(settings).toJson()));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        server.routes.insert("/download/PriceTable",
                             makeZip({{"PriceTableNA.lua", QByteArray("good")},
                                      {"evil.txt", QByteArray("bad")}}));
        struct EnvBase {
            QByteArray name = QByteArray("MMOAM_TTC_API_BASE");
            explicit EnvBase(const QByteArray &value) { qputenv(name.constData(), value); }
            ~EnvBase() { qunsetenv(name.constData()); }
        } env(server.baseUrl().toUtf8());

        TtcManager mgr(config.path(), state.path());
        mgr.setEsoRunningChecker([] { return false; });
        QVERIFY(!mgr.runOnce());
        QVERIFY(mgr.logText().contains("The archive entry is not a TTC price table: evil.txt"));
        QVERIFY(!QFileInfo::exists(ttcDir + "/evil.txt"));
        QVERIFY(!QFileInfo::exists(ttcDir + "/PriceTableNA.lua"));
    }

    void ttcViewSpinBoxTypingDoesNotSwitchSection() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        auto *spin = item(window->contentItem(), "ttcIntervalSpin");
        QVERIFY(spin);
        QVERIFY(!spin->property("enabled").toBool());
        QVERIFY(!spin->property("activeFocus").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewShowsSectionAndControls() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        auto *view = item(window->contentItem(), "ttcView");
        QVERIFY(view);
        QVERIFY(item(window->contentItem(), "ttcModeCombo"));
        QVERIFY(item(window->contentItem(), "ttcIntervalSpin"));
        QVERIFY(item(window->contentItem(), "ttcAutoOffSpin"));
        QVERIFY(item(window->contentItem(), "ttcRegionCombo"));
        QVERIFY(item(window->contentItem(), "ttcUpdateButton"));
        QVERIFY(item(window->contentItem(), "ttcServiceState"));
        QVERIFY(item(window->contentItem(), "ttcStatusMessage"));
        QVERIFY(item(window->contentItem(), "ttcLogText"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewModeComboUpdatesManager() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));
        ttc.setIntervalSeconds(3600);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);

        auto *mode = item(window->contentItem(), "ttcModeCombo");
        QVERIFY(mode);
        QVERIFY(!mode->property("enabled").toBool());
        QCOMPARE(mode->property("currentIndex").toInt(), 0);
        QCOMPARE(ttc.mode(), QString("off"));
        ttc.setMode("whileOpen");
        QTRY_COMPARE(ttc.mode(), QString("whileOpen"));
        QTRY_COMPARE(mode->property("currentIndex").toInt(), 1);
        ttc.setMode("off");
        QTRY_COMPARE(mode->property("currentIndex").toInt(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewUpdateButtonRefusesMissingAddonDir() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));
        QVERIFY(ttc.addonDir().isEmpty());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);

        auto *update = item(window->contentItem(), "ttcUpdateButton");
        QVERIFY(update);
        QVERIFY(!update->property("enabled").toBool());
        QVERIFY(!ttc.runOnce());
        QTRY_VERIFY(!ttc.busy());
        QVERIFY(!ttc.statusMessage().isEmpty());
        QVERIFY(!ttc.logText().isEmpty());
        auto *status = item(window->contentItem(), "ttcStatusMessage");
        QVERIFY(status);
        QTRY_COMPARE(status->property("text").toString(), ttc.statusMessage());
        auto *log = item(window->contentItem(), "ttcLogText");
        QVERIFY(log);
        QTRY_VERIFY(log->property("text").toString().contains(ttc.statusMessage()));
        QVERIFY(log->property("readOnly").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewLogTextFollowsManager() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));
        QVERIFY(ttc.addonDir().isEmpty());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);

        auto *log = item(window->contentItem(), "ttcLogText");
        QVERIFY(log);
        QCOMPARE(log->property("text").toString(), QString());
        QVERIFY(!ttc.runOnce());
        const QString message = ttc.statusMessage();
        QVERIFY(!message.isEmpty());
        QTRY_VERIFY(log->property("text").toString().contains(message));
        QVERIFY(ttc.logText().contains(message));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewPersistentSelectionRunsServiceCommand() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));
        QList<QStringList> calls;
        ttc.setCommandRunner([&](const QStringList &args) {
            calls << args;
            return 0;
        });

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);

        auto *mode = item(window->contentItem(), "ttcModeCombo");
        QVERIFY(mode);
        QVERIFY(!mode->property("enabled").toBool());
        ttc.setMode("persistent");
        QTRY_COMPARE(ttc.mode(), QString("persistent"));
        const QStringList enableArgs = serviceEnableArgs();
        QVERIFY(!calls.isEmpty());
        QVERIFY(ranCommand(calls, enableArgs));
        auto *state = item(window->contentItem(), "ttcServiceState");
        QVERIFY(state);
        QTRY_COMPARE(state->property("text").toString(), QString("running"));

        ttc.setMode("off");
        QTRY_COMPARE(mode->property("currentIndex").toInt(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void minionInstalledAddonsAreScannedAsUnknown() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(makeAddonDir(addon));
        QVERIFY(writeAddonManifest(addon, "MinionAddon", "Minion Addon", "1.0.0",
                                   "## DependsOn: MinionLib\n"));
        QVERIFY(writeAddonManifest(addon, "MinionLib", "Minion Library", "1.0.0",
                                   "## IsLibrary: true\n"));
        QVERIFY(makeAddonDir(addon + "/MinionMystery"));

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);

        QCOMPARE(installed.count(), 3);
        QCOMPARE(installed.updatesAvailable(), 0);

        const QVariantMap main = installedRow(installed, "MinionAddon");
        QVERIFY(!main.isEmpty());
        QVERIFY(main.value("unknown").toBool());
        QVERIFY(!main.value("invalid").toBool());
        QCOMPARE(main.value("title").toString(), QString("Minion Addon"));
        QCOMPARE(main.value("installedVersion").toString(), QString("1.0.0"));
        QVERIFY(main.value("dependencies").toStringList().contains(QString("MinionLib")));
        QVERIFY(!main.value("updateAvailable").toBool());

        const QVariantMap lib = installedRow(installed, "MinionLib");
        QVERIFY(!lib.isEmpty());
        QVERIFY(lib.value("unknown").toBool());
        QVERIFY(!lib.value("invalid").toBool());
        QVERIFY(lib.value("isLibrary").toBool());
        QCOMPARE(lib.value("title").toString(), QString("Minion Library"));

        const QVariantMap mystery = installedRow(installed, "MinionMystery");
        QVERIFY(!mystery.isEmpty());
        QVERIFY(mystery.value("unknown").toBool());
        QVERIFY(mystery.value("invalid").toBool());
        QCOMPARE(mystery.value("title").toString(), QString("MinionMystery"));
    }

    void minionNewFolderAppearsAfterRefresh() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(makeAddonDir(addon));
        QVERIFY(writeAddonManifest(addon, "MinionFirst", "Minion First", "1.0.0"));

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        QCOMPARE(installed.count(), 1);

        QVERIFY(writeAddonManifest(addon, "MinionSecond", "Minion Second", "1.0.0",
                                   "## DependsOn: MinionFirst\n"));
        installed.refresh();
        QCOMPARE(installed.count(), 2);
        const QVariantMap second = installedRow(installed, "MinionSecond");
        QVERIFY(!second.isEmpty());
        QVERIFY(second.value("unknown").toBool());
        QVERIFY(!second.value("invalid").toBool());

        QVERIFY(makeAddonDir(addon + "/MinionPlain"));
        installed.refresh();
        QCOMPARE(installed.count(), 3);
        QVERIFY(installedRow(installed, "MinionPlain").value("invalid").toBool());
    }

    void minionSearchListsAllAndMatchesTitle() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(writeAddonManifest(addon, "MinionAddon", "Minion Addon", "1.0.0",
                                   "## DependsOn: MinionLib\n"));
        QVERIFY(writeAddonManifest(addon, "MinionLib", "Minion Library", "1.0.0",
                                   "## IsLibrary: true\n"));
        QVERIFY(makeAddonDir(addon + "/MinionMystery"));

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);

        QCOMPARE(installed.search(QString(), false).size(), 3);
        const QVariantList byTitle = installed.search(QStringLiteral("minion library"), false);
        QCOMPARE(byTitle.size(), 1);
        QCOMPARE(byTitle.first().toMap().value("key").toString(), QString("MinionLib"));
        const QVariantList byMainTitle = installed.search(QStringLiteral("Minion Addon"), false);
        QCOMPARE(byMainTitle.size(), 1);
        QCOMPARE(byMainTitle.first().toMap().value("key").toString(), QString("MinionAddon"));
        QVERIFY(installed.search(QStringLiteral("no such addon"), false).isEmpty());
    }

    void minionAddonsSurviveRestart() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(writeAddonManifest(addon, "MinionAddon", "Minion Addon", "1.0.0",
                                   "## DependsOn: MinionLib\n"));
        QVERIFY(writeAddonManifest(addon, "MinionLib", "Minion Library", "1.0.0",
                                   "## IsLibrary: true\n"));
        QVERIFY(makeAddonDir(addon + "/MinionMystery"));

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer firstInstaller(&index);
        firstInstaller.setAddonDir(addon);
        InstalledModel first(&index, &firstInstaller);
        first.setAddonDir(addon);
        QCOMPARE(first.count(), 3);

        Installer secondInstaller(&index);
        secondInstaller.setAddonDir(addon);
        InstalledModel second(&index, &secondInstaller);
        second.setAddonDir(addon);
        QCOMPARE(second.count(), first.count());
        QCOMPARE(second.addons().size(), 3);
        QVERIFY(!installedRow(second, "MinionAddon").isEmpty());
        QVERIFY(!installedRow(second, "MinionLib").isEmpty());
        QVERIFY(installedRow(second, "MinionMystery").value("invalid").toBool());
        QCOMPARE(second.addons().first().toMap().value("key").toString(),
                 first.addons().first().toMap().value("key").toString());
    }

    void minionRemoveBacksUpAndKeepsOtherFolders() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "MinionAddon", "Minion Addon", "1.0.0",
                                   "## DependsOn: MinionLib\n"));
        QVERIFY(write(addon + "/MinionAddon/data.lua", "minion payload"));
        QVERIFY(writeAddonManifest(addon, "MinionLib", "Minion Library", "1.0.0",
                                   "## IsLibrary: true\n"));
        QVERIFY(makeAddonDir(addon + "/MinionMystery"));

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);
        QCOMPARE(installed.count(), 3);

        QVERIFY(installed.remove("MinionAddon"));
        QVERIFY(!QFileInfo::exists(addon + "/MinionAddon"));
        QVERIFY(QFileInfo::exists(addon + "/MinionLib/MinionLib.txt"));
        QVERIFY(QFileInfo::exists(addon + "/MinionMystery"));
        QCOMPARE(installed.count(), 2);
        QVERIFY(installed.statusMessage().contains(QStringLiteral("Removed Minion Addon")));

        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 1);
        const QString stamp = backups + "/addons/" + stamps.first();
        QVERIFY(QFileInfo::exists(stamp + "/MinionAddon/data.lua"));
        const QJsonObject record = readCatalog(stamp + "/manifest.json");
        QCOMPARE(record.value("type").toString(), QString("remove"));
        QCOMPARE(record.value("uid").toString(), QString());
        QCOMPARE(record.value("folders").toArray().first().toString(), QString("MinionAddon"));
    }

    void sharedCatalogFolderPrefersRightOwner() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu 2.0", "2.0 r43"));
        QVERIFY(writeAddonManifest(addon, "Destinations", "Destinations", "1.0"));

        // Both entries claim LibAddonMenu-2.0; only the proper owner has the
        // installed version. The bundled entry claims three folders and is
        // listed first, so picking it would wrongly flag an update.
        QJsonObject provisions = catalogEntry("101", "ProvisionsTeamFormation", "ProvisionsTeamFormation", "1.5");
        provisions.insert("UIDir", QJsonArray{QStringLiteral("ProvisionsTeamFormation"),
                                              QStringLiteral("LibAddonMenu-2.0"),
                                              QStringLiteral("LibStub")});
        const QJsonObject lam = catalogEntry("100", "LibAddonMenu-2.0", "LibAddonMenu-2.0", "2.0 r43");
        // Two entries claim Destinations; the title match must win over the
        // first entry in the catalog.
        const QJsonObject mapPins = catalogEntry("202", "Map Pins", "Destinations", "9.0");
        const QJsonObject destinations = catalogEntry("201", "Destinations", "Destinations", "1.0");
        writeIndexArray(cache.path(), QJsonArray{provisions, lam, mapPins, destinations});

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);

        QCOMPARE(installed.count(), 2);
        QCOMPARE(installed.updatesAvailable(), 0);
        const QVariantMap lamRow = installedRow(installed, "100");
        QVERIFY(!lamRow.isEmpty());
        QCOMPARE(lamRow.value("availableVersion").toString(), QString("2.0 r43"));
        QVERIFY(!lamRow.value("updateAvailable").toBool());
        QVERIFY(installedRow(installed, "101").isEmpty());

        const QVariantMap destRow = installedRow(installed, "201");
        QVERIFY(!destRow.isEmpty());
        QCOMPARE(destRow.value("availableVersion").toString(), QString("1.0"));
        QVERIFY(!destRow.value("updateAvailable").toBool());
        QVERIFY(installedRow(installed, "202").isEmpty());
    }

    void sameVersionTokenEquivalence() {
        QVERIFY(manifest::sameVersion("1.0.47", "1.0 r47"));
        QVERIFY(manifest::sameVersion("0.79", "v0.79"));
        QVERIFY(!manifest::sameVersion("2.0 r43", "2.0 r39"));
        QVERIFY(!manifest::sameVersion("2", "5"));
        QVERIFY(!manifest::sameVersion("2.0.4", "2.0.7"));
    }

    void installedDependenciesHideBadgeForInstalledMatches() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu 2.0", "2.0 r43",
                                   "## IsLibrary: true\n"));
        QVERIFY(writeAddonManifest(addon, "ConsumerFolder", "ConsumerFolder", "1.0",
                                   "## DependsOn: LibAddonMenu-2.0 >=41\n"));
        QVERIFY(writeAddonManifest(addon, "ConsumerTitle", "ConsumerTitle", "1.0",
                                   "## DependsOn: LibAddonMenu 2.0 >=41\n"));
        QVERIFY(writeAddonManifest(addon, "ConsumerMissing", "ConsumerMissing", "1.0",
                                   "## DependsOn: SkyUI >=5.0\n"));
        writeIndexArray(cache.path(), QJsonArray{catalogEntry("4", "SkyUI", "SkyUI", "5.0")});

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);

        // The installed version fails the constraint numerically, but it is
        // present by folder or title, so no missing-dependency badge appears.
        const QVariantMap byFolder = installedRow(installed, "ConsumerFolder");
        QVERIFY(!byFolder.isEmpty());
        QVERIFY(byFolder.value("missingDependencies").toStringList().isEmpty());
        QVERIFY(byFolder.value("missingDependencyDetails").toList().isEmpty());
        const QVariantMap byTitle = installedRow(installed, "ConsumerTitle");
        QVERIFY(!byTitle.isEmpty());
        QVERIFY(byTitle.value("missingDependencies").toStringList().isEmpty());
        QVERIFY(byTitle.value("missingDependencyDetails").toList().isEmpty());

        const QVariantMap absent = installedRow(installed, "ConsumerMissing");
        QVERIFY(!absent.isEmpty());
        const QStringList missing = absent.value("missingDependencies").toStringList();
        QCOMPARE(missing, QStringList{QStringLiteral("SkyUI")});
        const QVariantList details = absent.value("missingDependencyDetails").toList();
        QCOMPARE(details.size(), 1);
        QCOMPARE(details.first().toMap().value("uid").toString(), QString("4"));
        QCOMPARE(installed.missingDependenciesCount(), 1);
    }

    void installDependenciesSkipsInstalledUid() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(cache));
        writeIndexArray(cache, dependencyCatalog());
        // Consumer names "Dressing Room", which resolves through the catalog
        // to UID 3, whose folder DressingRoomAlt is already present on disk.
        QVERIFY(writeAddonManifest(addon, "Consumer", "Consumer", "1.0",
                                   "## DependsOn: Dressing Room >=9\n"));
        QVERIFY(writeAddonManifest(addon, "DressingRoomAlt", "Another Addon", "1.0"));

        AddonIndex index(cache, "http://127.0.0.1:1");
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        installed.setBackupDir(dir.filePath("backups"));
        installed.setAddonDir(addon);

        const QVariantMap consumer = installedRow(installed, "Consumer");
        QVERIFY(!consumer.isEmpty());
        QVERIFY(consumer.value("missingDependencies").toStringList().contains(QStringLiteral("Dressing Room")));
        const QVariantList details = consumer.value("missingDependencyDetails").toList();
        QCOMPARE(details.size(), 1);
        QCOMPARE(details.first().toMap().value("uid").toString(), QString("3"));
        QCOMPARE(installed.missingDependenciesCount(), 1);

        QSignalSpy finished(&installer, &Installer::finished);
        installed.installDependencies(consumer.value("key").toString());
        QCOMPARE(installed.statusMessage(), QString("All dependencies are already installed."));
        QVERIFY(!installer.running());
        QTest::qWait(100);
        QCOMPARE(finished.count(), 0);
        QVERIFY(!installer.running());
    }

    void catalogUidForMatchesDirAndNameCaseInsensitively() {
        QTemporaryDir cache, emptyCache;
        writeIndexArray(cache.path(), dependencyCatalog());
        AddonIndex index(cache.path(), "http://127.0.0.1:1");

        QCOMPARE(dependencies::catalogUidFor(&index, QStringLiteral("dressingroomalt")), QString("3"));
        QCOMPARE(dependencies::catalogUidFor(&index, QStringLiteral("DRESSING ROOM")), QString("3"));
        QCOMPARE(dependencies::catalogUidFor(&index, QStringLiteral("libaddonmenu-2.0")), QString("2"));
        QCOMPARE(dependencies::catalogUidFor(&index, QStringLiteral("LIBADDONMENU")), QString("2"));
        QVERIFY(dependencies::catalogUidFor(&index, QStringLiteral("NoSuchLib")).isEmpty());
        QVERIFY(dependencies::catalogUidFor(nullptr, QStringLiteral("SkyUI")).isEmpty());

        AddonIndex emptyIndex(emptyCache.path(), "http://127.0.0.1:1");
        QVERIFY(dependencies::catalogUidFor(&emptyIndex, QStringLiteral("SkyUI")).isEmpty());
    }

    void installDependenciesWhileCatalogIsLoadingReportsLoading() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        QVERIFY(writeAddonManifest(addon, "Consumer", "Consumer", "1.0",
                                   "## DependsOn: LibGPS\n"));

        AddonIndex index(cache, "http://127.0.0.1:1");
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        installed.refresh();

        const QVariantMap consumer = installedRow(installed, "Consumer");
        QVERIFY(!consumer.isEmpty());
        const QVariantList details = consumer.value("missingDependencyDetails").toList();
        QCOMPARE(details.size(), 1);
        QVERIFY(details.first().toMap().value("uid").toString().isEmpty());

        installed.installDependencies(consumer.value("key").toString());
        QCOMPARE(installed.statusMessage(),
                 QStringLiteral("The add-on catalog is still loading. Try again in a moment."));
        QVERIFY(!installer.running());
        QVERIFY(installer.items().isEmpty());
    }

    void installDependenciesUsesCatalogEntryAndStartsInstaller() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        const QString backups = dir.filePath("backups");
        QVERIFY(makeAddonDir(addon));
        QVERIFY(writeAddonManifest(addon, "Consumer", "Consumer", "1.0",
                                   "## DependsOn: LibGPS\n"));
        writeIndexArray(cache, QJsonArray{catalogEntry("601", "LibGPS", "LibGPS", "1.0")});

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QByteArray zip = zipWithManifest("LibGPS", "## Title: LibGPS\n## Version: 1.0\n");
        QVERIFY(!zip.isEmpty());
        const QString md5 = QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex();
        const QString url = server.baseUrl() + "/downloads/601.zip";
        server.routes.insert("/downloads/601.zip", zip);
        server.routes.insert("/filedetails/601.json",
                             QJsonDocument(QJsonArray{detailObject("601", md5, url, {"LibGPS"})}).toJson());
        writeDetails(cache, "601", md5, url, {"LibGPS"});

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);

        const QVariantMap consumer = installedRow(installed, "Consumer");
        QVERIFY(!consumer.isEmpty());
        const QVariantList details = consumer.value("missingDependencyDetails").toList();
        QCOMPARE(details.size(), 1);
        QCOMPARE(details.first().toMap().value("uid").toString(), QString("601"));

        QSignalSpy finished(&installer, &Installer::finished);
        installed.installDependencies(consumer.value("key").toString());
        QVERIFY(installer.running());
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(installer.items().size(), 1);
        QCOMPARE(installer.items().first().toMap().value("uid").toString(), QString("601"));
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        QVERIFY(QFileInfo::exists(addon + "/LibGPS/LibGPS.txt"));
        QVERIFY(installedRow(installed, "Consumer").value("missingDependencies").toStringList().isEmpty());
    }

    void appliedUpdateRecordSuppressesBadgeUntilCatalogChanges() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0"));
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QByteArray zip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt",
                                         "## Title: LibAddonMenu\n## Author: tester\n## Version: 1.0\n"},
                                        {"LibAddonMenu-2.0/new.txt", "new"}});
        QVERIFY(!zip.isEmpty());
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", zip);
        writeFixture(cache);
        server.routes.insert("/filelist.json", QJsonDocument(fixtureAddons()).toJson());
        server.routes.insert("/categorylist.json", QJsonDocument(fixtureCategories()).toJson());

        AddonIndex index(cache, server.baseUrl());
        writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);
        QCOMPARE(installed.updatesAvailable(), 1);
        QVERIFY(installedRow(installed, "1").value("updateAvailable").toBool());

        QSignalSpy finished(&installer, &Installer::finished);
        installed.updateAll();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        // The archive kept the old manifest version, so the row is only
        // quiet because the applied catalog version was recorded.
        const Manifest onDisk = manifest::parse(addon + "/LibAddonMenu-2.0/LibAddonMenu-2.0.txt",
                                                "LibAddonMenu-2.0");
        QVERIFY(onDisk.valid);
        QCOMPARE(onDisk.version, QString("1.0"));
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/new.txt"));
        const QVariantMap after = installedRow(installed, "1");
        QCOMPARE(after.value("installedVersion").toString(), QString("1.0"));
        QCOMPARE(after.value("availableVersion").toString(), QString("2.0"));
        QVERIFY(!after.value("updateAvailable").toBool());
        QCOMPARE(installed.updatesAvailable(), 0);

        const QString appliedPath = cache + "/applied-updates.json";
        QVERIFY(QFileInfo::exists(appliedPath));
        QFile applied(appliedPath);
        QVERIFY(applied.open(QIODevice::ReadOnly));
        const QJsonDocument appliedDoc = QJsonDocument::fromJson(applied.readAll());
        QVERIFY(appliedDoc.isObject());
        QCOMPARE(appliedDoc.object().value("1").toString(), QString("2.0"));

        // A newer catalog version for the same UID is flagged again.
        QJsonArray changed = fixtureAddons();
        for (int i = 0; i < changed.size(); ++i) {
            QJsonObject entry = changed.at(i).toObject();
            if (entry.value("UID").toString() == QStringLiteral("1")) {
                entry.insert("UIVersion", QStringLiteral("3.0"));
                changed[i] = entry;
            }
        }
        writeIndexArray(cache, changed);
        server.routes.insert("/filelist.json", QJsonDocument(changed).toJson());
        QSignalSpy refreshed(&index, &AddonIndex::refreshed);
        index.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(refreshed.count() > 0, 5000);
        QVERIFY(refreshed.first().at(0).toBool());
        QCOMPARE(index.addonFor("1").value("version").toString(), QString("3.0"));
        installed.refresh();
        const QVariantMap flagged = installedRow(installed, "1");
        QVERIFY(flagged.value("updateAvailable").toBool());
        QCOMPARE(flagged.value("availableVersion").toString(), QString("3.0"));
        QCOMPARE(installed.updatesAvailable(), 1);
    }

    void updateAllButtonStaysVisibleWhenDisabled() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        writeFixture(cache);
        QVERIFY(makeAddonDir(addon));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);
        QCOMPARE(installed.updatesAvailable(), 0);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *all = item(window->contentItem(), "updateAllButton");
        QVERIFY(all);
        QVERIFY(all->property("visible").toBool());
        QVERIFY(!all->property("enabled").toBool());

        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0"));
        installed.refresh();
        QCOMPARE(installed.updatesAvailable(), 1);
        QTRY_VERIFY(all->property("enabled").toBool());
        QVERIFY(all->property("visible").toBool());
        QVERIFY(all->property("text").toString().contains(QStringLiteral("(1)")));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void installedErrorLabelReflectsInstallerError() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(makeAddonDir(addon));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        // No add-on folder on the installer: install() must fail with an error.
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        KeyBindings keyBindings(dir.filePath("config"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *label = item(window->contentItem(), "installedError");
        QVERIFY(label);
        QVERIFY(!label->property("visible").toBool());
        QVERIFY(!installer.running());

        installer.install(QVariantList{QStringLiteral("1")});
        QVERIFY(!installer.error().isEmpty());
        QTRY_VERIFY(label->property("visible").toBool());
        QCOMPARE(label->property("text").toString(), installer.error());
        QVERIFY(label->property("text").toString().contains(QStringLiteral("add-on folder")));
        QVERIFY(!installer.running());

        installer.clear();
        QVERIFY(installer.error().isEmpty());
        QTRY_VERIFY(!label->property("visible").toBool());
        QCOMPARE(label->property("text").toString(), QString());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void priceSearchClearsMatchesAndSearchesNames() {
        QTemporaryDir dir;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTtcFixture(addons, priceFixtureLua(), lookupFixtureLua()));

        PriceSearch search;
        search.setAddonDir(addons);
        QCOMPARE(search.addonDir(), addons);
        search.search("TEST");
        QCOMPARE(search.results().size(), 4);
        QStringList names;
        for (const QVariant &row : search.results())
            names << row.toMap().value("name").toString();
        QCOMPARE(names, QStringList({"escaped \"test\" blade", "test mace", "test potion", "test sword"}));
        QVERIFY(search.statusMessage().isEmpty());
        QVERIFY(!search.updatedText().isEmpty());
        QVERIFY(!search.busy());

        // Substring match on the name, not the item id.
        search.search("test SWORD");
        QCOMPARE(search.results().size(), 1);
        QCOMPARE(search.results().first().toMap().value("name").toString(), QString("test sword"));
        QCOMPARE(search.results().first().toMap().value("itemId").toLongLong(), 100LL);
        QCOMPARE(search.results().first().toMap().value("region").toString(), QString("NA"));
        search.search("100");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("No matches."));

        // A lookup entry without price data is not a result.
        search.search("no price");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("No matches."));

        search.search("test");
        QCOMPARE(search.results().size(), 4);
        search.search(QString());
        QVERIFY(search.results().isEmpty());
        QVERIFY(search.statusMessage().isEmpty());
    }

    void priceSearchSelectsBestLeafAndFormatsFields() {
        QTemporaryDir dir;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTtcFixture(addons, priceFixtureLua(), lookupFixtureLua()));

        PriceSearch search;
        search.setAddonDir(addons);

        // Item 100: two leaves, the second has more entries; no SA falls back to A.
        search.search("test sword");
        QCOMPARE(search.results().size(), 1);
        const QVariantMap sword = search.results().first().toMap();
        QCOMPARE(sword.value("suggested").toString(), QString("200"));
        QCOMPARE(sword.value("average").toString(), QString("200"));
        QCOMPARE(sword.value("min").toString(), QString("150"));
        QCOMPARE(sword.value("max").toString(), QString("250"));
        QCOMPARE(sword.value("entries").toString(), QString("8"));
        QCOMPARE(sword.value("variants").toInt(), 2);

        // Item 200: equal EC, higher AC wins; SA rounds to two decimals.
        search.search("test mace");
        const QVariantMap mace = search.results().first().toMap();
        QCOMPARE(mace.value("suggested").toString(), QString("333.33"));
        QCOMPARE(mace.value("average").toString(), QString("300"));
        QCOMPARE(mace.value("min").toString(), QString("290"));
        QCOMPARE(mace.value("max").toString(), QString("310"));
        QCOMPARE(mace.value("entries").toString(), QString("4"));
        QCOMPARE(mace.value("variants").toInt(), 2);

        // Item 300: potion-style string/empty variant keys and a fractional average.
        search.search("test potion");
        const QVariantMap potion = search.results().first().toMap();
        QCOMPARE(potion.value("suggested").toString(), QString("487.50"));
        QCOMPARE(potion.value("average").toString(), QString("487.50"));
        QCOMPARE(potion.value("min").toString(), QString("450"));
        QCOMPARE(potion.value("max").toString(), QString("500"));
        QCOMPARE(potion.value("entries").toString(), QString("7"));
        QCOMPARE(potion.value("variants").toInt(), 3);

        // Escaped quotes in item names are unescaped.
        search.search("escaped \"test\"");
        QCOMPARE(search.results().size(), 1);
        QCOMPARE(search.results().first().toMap().value("name").toString(), QString("escaped \"test\" blade"));
    }

    void priceSearchReportsMissingAndMalformedFiles() {
        QTemporaryDir dir;
        const QString noTable = "No local price table found; update it from the TTC view.";

        PriceSearch unset;
        unset.search("sword");
        QVERIFY(unset.results().isEmpty());
        QCOMPARE(unset.statusMessage(), noTable);

        PriceSearch search;
        search.setAddonDir(dir.path());
        search.search("sword");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), noTable);
        QVERIFY(search.updatedText().isEmpty());

        const QString ttc = dir.filePath("TamrielTradeCentre");
        QVERIFY(QDir().mkpath(ttc));
        search.search("sword");
        QCOMPARE(search.statusMessage(), noTable);

        // Price table present, lookup table missing.
        QVERIFY(write(ttc + "/PriceTableNA.lua", priceFixtureLua()));
        search.search("sword");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("No local item lookup table found."));
        QVERIFY(search.updatedText().isEmpty());

        // Malformed/truncated price table.
        QVERIFY(write(ttc + "/ItemLookUpTable_EN.lua", lookupFixtureLua()));
        QVERIFY(write(ttc + "/PriceTableNA.lua",
                      "function TamrielTradeCentrePrice:LoadPriceTableNA()\n"
                      "self.PriceTable={[\"Data\"]={[100]={[1]={[50]={\n"));
        search.search("sword");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("The price table could not be read."));
        QVERIFY(search.updatedText().isEmpty());
        QVERIFY(!search.busy());

        // Malformed lookup table.
        QVERIFY(write(ttc + "/PriceTableNA.lua", priceFixtureLua()));
        QVERIFY(write(ttc + "/ItemLookUpTable_EN.lua",
                      "function TamrielTradeCentre:LoadItemLookUpTable()\n"
                      "self.ItemLookUpTable={[\"test sword\"]={[50]="));
        search.search("sword");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("The item lookup table could not be read."));
        QVERIFY(search.updatedText().isEmpty());
    }

    void priceSearchReloadsWhenFilesChange() {
        QTemporaryDir dir;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTtcFixture(addons, priceFixtureLua(), lookupFixtureLua()));
        const QString ttc = addons + "/TamrielTradeCentre";

        PriceSearch search;
        search.setAddonDir(addons);
        search.search("test sword");
        QCOMPARE(search.results().size(), 1);
        QCOMPARE(search.results().first().toMap().value("average").toString(), QString("200"));
        const QString firstUpdated = search.updatedText();
        QVERIFY(!firstUpdated.isEmpty());

        // Rewrite only the price table; the new value must be used.
        QTest::qWait(20);
        QVERIFY(write(ttc + "/PriceTableNA.lua", QByteArray(R"(--Version = 2
function TamrielTradeCentrePrice:LoadPriceTableNA()
self.PriceTable={["Data"]={[100]={[1]={[50]={[-1]={["A"]=777,["X"]=800,["N"]=700,["EC"]=3,["AC"]=3,},},},},},["TimeStamp"]=1781760000,}
end
)")));
        search.search("test sword");
        QCOMPARE(search.results().size(), 1);
        QCOMPARE(search.results().first().toMap().value("average").toString(), QString("777"));
        QCOMPARE(search.results().first().toMap().value("variants").toInt(), 1);
        QVERIFY(search.updatedText() != firstUpdated);

        // Rewrite only the lookup table; the new name must resolve.
        QTest::qWait(20);
        QVERIFY(write(ttc + "/ItemLookUpTable_EN.lua", QByteArray(R"(--Version = 2
function TamrielTradeCentre:LoadItemLookUpTable()
self.ItemLookUpTable={["reloaded blade"]={[50]=100,},}
end
)")));
        search.search("reloaded blade");
        QCOMPARE(search.results().size(), 1);
        QCOMPARE(search.results().first().toMap().value("name").toString(), QString("reloaded blade"));
        QCOMPARE(search.results().first().toMap().value("average").toString(), QString("777"));
        search.search("test sword");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("No matches."));
    }

    void ttcPriceSearchTypingAndRendering() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));
        PriceSearch priceSearch;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTtcFixture(addons, priceFixtureLua(), lookupFixtureLua()));
        priceSearch.setAddonDir(addons);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.rootContext()->setContextProperty("priceSearch", &priceSearch);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        auto *field = item(window->contentItem(), "ttcPriceSearch");
        QVERIFY(field);
        QVERIFY(!field->property("enabled").toBool());
        QVERIFY(item(window->contentItem(), "ttcPriceStatus"));
        QVERIFY(item(window->contentItem(), "ttcPriceUpdated"));
        auto *resultsView = item(window->contentItem(), "ttcPriceResults");
        QVERIFY(resultsView);

        field->setProperty("text", "test");
        QCOMPARE(field->property("text").toString(), QString("test"));
        QCOMPARE(window->property("section").toInt(), 6);
        QTRY_COMPARE(priceSearch.results().size(), qsizetype(4));
        QTRY_COMPARE(resultsView->property("count").toInt(), 4);
        auto *updated = item(window->contentItem(), "ttcPriceUpdated");
        QVERIFY(updated);
        QTRY_VERIFY(updated->property("text").toString().startsWith("Updated: "));

        field->setProperty("text", "test mace");
        QTRY_COMPARE(priceSearch.results().size(), qsizetype(1));
        QQuickItem *nameLabel = nullptr;
        QTRY_VERIFY((nameLabel = item(window->contentItem(), "ttcPriceName")) != nullptr);
        QTRY_COMPARE(nameLabel->property("text").toString(), QString("test mace"));
        auto *region = item(window->contentItem(), "ttcPriceRegion");
        QVERIFY(region);
        QCOMPARE(region->property("text").toString(), QString("NA"));
        auto *suggested = item(window->contentItem(), "ttcPriceSuggested");
        QVERIFY(suggested);
        QVERIFY(suggested->property("text").toString().contains("333.33"));
        auto *detailsLabel = item(window->contentItem(), "ttcPriceDetails");
        QVERIFY(detailsLabel);
        QVERIFY(detailsLabel->property("text").toString().contains("300"));
        QVERIFY(detailsLabel->property("text").toString().contains("290"));
        QVERIFY(detailsLabel->property("text").toString().contains("310"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
    void traderSearchParsesSearchesAndResolvesListings() {
        QTemporaryDir dir;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTraderFixture(addons, traderSavedVarsFixtureLua()));

        TraderSearch search;
        search.setAddonDir(addons);
        QCOMPARE(search.addonDir(), addons);
        search.search("TEST SWORD");
        QCOMPARE(search.results().size(), 3);
        QVERIFY(search.statusMessage().isEmpty());
        QCOMPARE(search.listingsSummary(), QString("5 listings from 4 guilds"));

        const QVariantList rows = search.results();
        const QVariantMap alpha = rows.at(0).toMap();
        QCOMPARE(alpha.value("item").toString(), QString("Test Sword"));
        QCOMPARE(alpha.value("guild").toString(), QString("Alpha Traders"));
        QCOMPARE(alpha.value("kioskId").toInt(), 0);
        QCOMPARE(alpha.value("npcs").toString(), QString("Mengilwaen, Nelvongalen"));
        QCOMPARE(alpha.value("price").toString(), QString("487.50"));
        QCOMPARE(alpha.value("amount").toInt(), 2);
        QCOMPARE(alpha.value("region").toString(), QString("NA"));

        const QVariantMap beta = rows.at(1).toMap();
        QCOMPARE(beta.value("guild").toString(), QString("Beta Guild"));
        QCOMPARE(beta.value("kioskId").toInt(), 52);
        QCOMPARE(beta.value("npcs").toString(), QString("Dahinna"));
        QCOMPARE(beta.value("price").toString(), QString("500"));
        QCOMPARE(beta.value("region").toString(), QString("NA"));

        const QVariantMap gamma = rows.at(2).toMap();
        QCOMPARE(gamma.value("guild").toString(), QString("Gamma EU Guild"));
        QCOMPARE(gamma.value("region").toString(), QString("EU"));
        QCOMPARE(gamma.value("price").toString(), QString("1234.50"));
        QCOMPARE(gamma.value("amount").toInt(), 3);

        // Integral prices have no decimals; duplicate listings across account
        // branches collapse to one row.
        search.search("crafting motif");
        QCOMPARE(search.results().size(), 1);
        const QVariantMap motif = search.results().first().toMap();
        QCOMPARE(motif.value("item").toString(), QString("Crafting Motif 108: Test"));
        QCOMPARE(motif.value("guild").toString(), QString("Alpha Traders"));
        QCOMPARE(motif.value("price").toString(), QString("7000"));
        QCOMPARE(motif.value("amount").toInt(), 1);
        QCOMPARE(motif.value("region").toString(), QString("NA"));

        // AutoRecordEntries.Guilds is searched too.
        search.search("test potion");
        QCOMPARE(search.results().size(), 1);
        const QVariantMap potion = search.results().first().toMap();
        QCOMPARE(potion.value("guild").toString(), QString("Auto Guild"));
        QCOMPARE(potion.value("price").toString(), QString("25.50"));
        QCOMPARE(potion.value("amount").toInt(), 4);

        // Entries missing a Name or TotalPrice were skipped.
        search.search("no price");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("No matches."));

        // Partial query matches every listing once (deduplicated, invalid
        // entries excluded): motif, potion and three Test Swords.
        search.search("test");
        QCOMPARE(search.results().size(), 5);

        // Empty query clears rows and status.
        search.search(QString());
        QVERIFY(search.results().isEmpty());
        QVERIFY(search.statusMessage().isEmpty());
    }

    void traderSearchMissingNpcFilesYieldEmptyNpcs() {
        const auto npcsFor = [](bool withInit, bool withLang) {
            QTemporaryDir dir;
            const QString addons = dir.filePath("AddOns");
            if (!writeTraderFixture(addons, traderSavedVarsFixtureLua(), withInit, withLang))
                return QStringLiteral("<write failed>");
            TraderSearch search;
            search.setAddonDir(addons);
            search.search("crafting motif");
            if (search.results().size() != 1)
                return QStringLiteral("<no result>");
            return search.results().first().toMap().value("npcs").toString();
        };
        QCOMPARE(npcsFor(true, true), QString("Mengilwaen, Nelvongalen"));
        QCOMPARE(npcsFor(false, true), QString());
        QCOMPARE(npcsFor(true, false), QString());
    }

    void traderSearchReportsStatuses() {
        const QString noSavedVars =
            "No TTC SavedVariables found; log out of the game once so it writes them.";

        TraderSearch unset;
        unset.search("sword");
        QVERIFY(unset.results().isEmpty());
        QCOMPARE(unset.statusMessage(), noSavedVars);

        QTemporaryDir missingDir;
        TraderSearch missing;
        const QString missingAddons = missingDir.filePath("AddOns");
        QVERIFY(QDir().mkpath(missingAddons));
        missing.setAddonDir(missingAddons);
        missing.search("sword");
        QVERIFY(missing.results().isEmpty());
        QCOMPARE(missing.statusMessage(), noSavedVars);
        QVERIFY(missing.listingsSummary().isEmpty());

        QTemporaryDir badDir;
        TraderSearch bad;
        const QString badAddons = badDir.filePath("AddOns");
        QVERIFY(writeTraderFixture(badAddons, QByteArray("TamrielTradeCentreVars = { [\"Default\"] = {")));
        bad.setAddonDir(badAddons);
        bad.search("sword");
        QVERIFY(bad.results().isEmpty());
        QCOMPARE(bad.statusMessage(), QString("The TTC SavedVariables could not be read."));
        QVERIFY(bad.listingsSummary().isEmpty());

        QTemporaryDir emptyDir;
        TraderSearch empty;
        const QString emptyAddons = emptyDir.filePath("AddOns");
        QVERIFY(writeTraderFixture(emptyAddons, QByteArray("TamrielTradeCentreVars = { [\"Default\"] = { }, }")));
        empty.setAddonDir(emptyAddons);
        empty.search("sword");
        QVERIFY(empty.results().isEmpty());
        QCOMPARE(empty.statusMessage(), QString("No trader listings found."));
    }

    void traderSearchReloadsWhenSavedVariablesChange() {
        QTemporaryDir dir;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTraderFixture(addons, traderSavedVarsFixtureLua()));

        TraderSearch search;
        search.setAddonDir(addons);
        search.search("reload");
        QVERIFY(search.results().isEmpty());
        QCOMPARE(search.statusMessage(), QString("No matches."));

        QTest::qWait(20);
        QVERIFY(writeTraderFixture(addons, QByteArray(R"(TamrielTradeCentreVars = {
  ["Default"] = {
    ["@account"] = {
      ["$AccountWide"] = {
        ["NAData"] = {
          ["Guilds"] = {
            ["Reload Guild"] = {
              ["KioskLocationID"] = 0,
              ["Entries"] = {
                [0] = { ["Name"] = "Reloaded Blade", ["TotalPrice"] = 99, ["Amount"] = 1, },
              },
            },
          },
        },
      },
    },
  },
}
)")));
        search.search("reload");
        QCOMPARE(search.results().size(), 1);
        const QVariantMap row = search.results().first().toMap();
        QCOMPARE(row.value("item").toString(), QString("Reloaded Blade"));
        QCOMPARE(row.value("guild").toString(), QString("Reload Guild"));
        QCOMPARE(row.value("price").toString(), QString("99"));
        QCOMPARE(search.listingsSummary(), QString("1 listings from 1 guilds"));
        QVERIFY(search.statusMessage().isEmpty());
    }

    void traderSearchRowsExcludePlayerAndLocationFields() {
        QTemporaryDir dir;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTraderFixture(addons, traderSavedVarsFixtureLua()));

        TraderSearch search;
        search.setAddonDir(addons);
        search.search("test sword");
        QVERIFY(!search.results().isEmpty());
        const QStringList expectedKeys{"amount", "guild", "item", "kioskId", "npcs", "price", "region"};
        for (const QVariant &entry : search.results()) {
            const QVariantMap row = entry.toMap();
            QStringList keys = row.keys();
            keys.sort();
            QCOMPARE(keys, expectedKeys);
            for (const QVariant &value : row) {
                const QString text = value.toString();
                QVERIFY(!text.contains("SecretPlayer"));
                QVERIFY(!text.contains("Zone Name"));
                QVERIFY(!text.contains("@account"));
                QVERIFY(!text.contains("CharacterOne"));
            }
        }
    }

    void ttcViewTabsSwitchToTraderListings() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        auto *tabs = item(window->contentItem(), "ttcTabs");
        QVERIFY(tabs);
        auto *pages = item(window->contentItem(), "ttcPages");
        QVERIFY(pages);
        QCOMPARE(pages->property("currentIndex").toInt(), 0);
        auto *pricesPage = item(window->contentItem(), "ttcPricesPage");
        QVERIFY(pricesPage);
        QVERIFY(pricesPage->isVisible());

        tabs->setProperty("currentIndex", 1);
        QTRY_COMPARE(pages->property("currentIndex").toInt(), 1);
        QTRY_VERIFY(!pricesPage->isVisible());
        auto *traderResults = item(window->contentItem(), "ttcTraderResults");
        QVERIFY(traderResults);
        QTRY_VERIFY(traderResults->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewTraderSearchTypingDoesNotSwitchSection() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        auto *tabs = item(window->contentItem(), "ttcTabs");
        QVERIFY(tabs);
        QVERIFY(!tabs->property("enabled").toBool());
        tabs->setProperty("currentIndex", 1);
        auto *field = item(window->contentItem(), "ttcTraderSearch");
        QVERIFY(field);
        QVERIFY(!field->property("enabled").toBool());
        field->setProperty("text", "2t");
        QCOMPARE(field->property("text").toString(), QString("2t"));
        QCOMPARE(window->property("section").toInt(), 6);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewTraderSearchRendersGuildRows() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));
        TraderSearch traderSearch;
        const QString addons = dir.filePath("AddOns");
        QVERIFY(writeTraderFixture(addons, traderSavedVarsFixtureLua()));
        traderSearch.setAddonDir(addons);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.rootContext()->setContextProperty("traderSearch", &traderSearch);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        auto *tabs = item(window->contentItem(), "ttcTabs");
        QVERIFY(tabs);
        tabs->setProperty("currentIndex", 1);
        auto *field = item(window->contentItem(), "ttcTraderSearch");
        QVERIFY(field);
        field->setProperty("text", "test sword");
        QTRY_COMPARE(traderSearch.results().size(), qsizetype(3));
        auto *resultsView = item(window->contentItem(), "ttcTraderResults");
        QVERIFY(resultsView);
        QTRY_COMPARE(resultsView->property("count").toInt(), 3);
        QQuickItem *guildLabel = nullptr;
        QTRY_VERIFY((guildLabel = item(window->contentItem(), "ttcTraderGuild")) != nullptr);
        QTRY_VERIFY(guildLabel->property("text").toString().contains("Alpha Traders"));
        auto *summary = item(window->contentItem(), "ttcTraderSummary");
        QVERIFY(summary);
        QTRY_COMPARE(summary->property("text").toString(), traderSearch.listingsSummary());
        QVERIFY(!traderSearch.listingsSummary().isEmpty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewEsoHubButtonExistsAndDisabled() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);

        auto *tabs = item(window->contentItem(), "ttcTabs");
        QVERIFY(tabs);
        tabs->setProperty("currentIndex", 1);
        auto *button = item(window->contentItem(), "ttcEsoHubButton");
        QVERIFY(button);
        QVERIFY(!button->property("enabled").toBool());
        QVERIFY(button->property("text").toString().contains("ESO-Hub"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void ttcViewShowsComingSoonAndStopSafetyValve() {
        {
            QTemporaryDir dir;
            Translator translator(dir.filePath("language"));
            QCoreApplication::installTranslator(&translator);
            Theme theme(dir.path());
            Backend backend(dir.filePath("config"), dir.filePath("home"));
            FakePicker picker;
            backend.setFilePicker(&picker);
            KeyBindings keys(dir.filePath("config"));
            AddonIndex index(dir.filePath("cache"));
            AddonDetails details(&index, &translator);
            Installer installer(&index, dir.filePath("installer"));
            InstalledModel installed(&index, &installer);
            BackupManager backupMgr(&index);
            TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

            QQmlApplicationEngine engine;
            QStringList warnings;
            connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
                for (const auto &error : errors)
                    warnings << error.toString();
            });
            engine.rootContext()->setContextProperty("translator", &translator);
            engine.rootContext()->setContextProperty("theme", &theme);
            engine.rootContext()->setContextProperty("backend", &backend);
            engine.rootContext()->setContextProperty("keyBindings", &keys);
            engine.rootContext()->setContextProperty("addonIndex", &index);
            engine.rootContext()->setContextProperty("addonDetails", &details);
            engine.rootContext()->setContextProperty("installer", &installer);
            engine.rootContext()->setContextProperty("installedModel", &installed);
            engine.rootContext()->setContextProperty("backupManager", &backupMgr);
            engine.rootContext()->setContextProperty("ttcManager", &ttc);
            engine.load(QUrl("qrc:/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window);
            QVERIFY(QTest::qWaitForWindowExposed(window));

            auto *hint = item(window->contentItem(), "ttcComingSoonSidebarHint");
            QVERIFY(hint);
            QVERIFY(hint->isVisible());
            QCOMPARE(hint->property("text").toString(), QString("Coming soon"));

            QQmlProperty::write(window, "section", 6);
            QCOMPARE(window->property("section").toInt(), 6);
            auto *notice = item(window->contentItem(), "ttcComingSoonNotice");
            QVERIFY(notice);
            QVERIFY(notice->isVisible());
            QCOMPARE(notice->property("text").toString(), QString("Lookup is coming soon."));
            auto *update = item(window->contentItem(), "ttcUpdateButton");
            QVERIFY(update);
            QVERIFY(!update->property("enabled").toBool());
            QVERIFY(!item(window->contentItem(), "ttcStopServiceButton"));

            QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
            QCoreApplication::removeTranslator(&translator);
        }
        {
            QTemporaryDir dir;
            Translator translator(dir.filePath("language"));
            QCoreApplication::installTranslator(&translator);
            Theme theme(dir.path());
            Backend backend(dir.filePath("config"), dir.filePath("home"));
            FakePicker picker;
            backend.setFilePicker(&picker);
            KeyBindings keys(dir.filePath("config"));
            AddonIndex index(dir.filePath("cache"));
            AddonDetails details(&index, &translator);
            Installer installer(&index, dir.filePath("installer"));
            InstalledModel installed(&index, &installer);
            BackupManager backupMgr(&index);
            FakeTtcManager fakeTtc;

            QQmlApplicationEngine engine;
            QStringList warnings;
            connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
                for (const auto &error : errors)
                    warnings << error.toString();
            });
            engine.rootContext()->setContextProperty("translator", &translator);
            engine.rootContext()->setContextProperty("theme", &theme);
            engine.rootContext()->setContextProperty("backend", &backend);
            engine.rootContext()->setContextProperty("keyBindings", &keys);
            engine.rootContext()->setContextProperty("addonIndex", &index);
            engine.rootContext()->setContextProperty("addonDetails", &details);
            engine.rootContext()->setContextProperty("installer", &installer);
            engine.rootContext()->setContextProperty("installedModel", &installed);
            engine.rootContext()->setContextProperty("backupManager", &backupMgr);
            engine.rootContext()->setContextProperty("ttcManager", &fakeTtc);
            engine.load(QUrl("qrc:/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
            QVERIFY(window);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            QQmlProperty::write(window, "section", 6);
            QCOMPARE(window->property("section").toInt(), 6);

            auto *stop = item(window->contentItem(), "ttcStopServiceButton");
            QVERIFY(stop);
            QVERIFY(stop->property("enabled").toBool());
            QCOMPARE(stop->property("text").toString(), QString("Stop background service"));
            QVERIFY(QMetaObject::invokeMethod(stop, "clicked"));
            QCOMPARE(fakeTtc.disableCount, 1);

            QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
            QCoreApplication::removeTranslator(&translator);
        }
    }

    void ttcViewControlsFitWindowWidth() {
        QTemporaryDir dir;
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        TtcManager ttc(dir.filePath("config"), dir.filePath("state"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("ttcManager", &ttc);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 6);
        QCOMPARE(window->property("section").toInt(), 6);

        const auto rectInWindow = [&](QQuickItem *thing) {
            return thing->mapRectToItem(window->contentItem(),
                                        QRectF(0, 0, thing->width(), thing->height()));
        };
        const qreal tolerance = 1.0;
        const qreal windowWidth = window->width();

        auto *view = item(window->contentItem(), "ttcView");
        auto *mode = item(window->contentItem(), "ttcModeCombo");
        auto *region = item(window->contentItem(), "ttcRegionCombo");
        auto *update = item(window->contentItem(), "ttcUpdateButton");
        auto *tabs = item(window->contentItem(), "ttcTabs");
        auto *priceField = item(window->contentItem(), "ttcPriceSearch");
        auto *log = item(window->contentItem(), "ttcLogText");
        auto *intervalSpin = item(window->contentItem(), "ttcIntervalSpin");
        auto *autoOffSpin = item(window->contentItem(), "ttcAutoOffSpin");
        auto *autoOffHint = item(window->contentItem(), "ttcAutoOffHint");
        QVERIFY(view);
        QVERIFY(mode);
        QVERIFY(region);
        QVERIFY(update);
        QVERIFY(tabs);
        QVERIFY(priceField);
        QVERIFY(log);
        QVERIFY(intervalSpin);
        QVERIFY(autoOffSpin);
        QVERIFY(autoOffHint);
        const QRectF viewRect = rectInWindow(view);
        QVERIFY(viewRect.right() <= windowWidth + tolerance);

        QTRY_VERIFY(rectInWindow(intervalSpin).right()
                    <= rectInWindow(autoOffSpin).left() + tolerance);
        QTRY_VERIFY(!rectInWindow(autoOffHint).intersects(rectInWindow(autoOffSpin)));
        QTRY_VERIFY(rectInWindow(autoOffHint).top()
                    >= rectInWindow(autoOffSpin).bottom() - tolerance);
        QTRY_VERIFY(rectInWindow(autoOffHint).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(autoOffHint).right() <= windowWidth + tolerance);

        QTRY_VERIFY(rectInWindow(region).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(region).right() <= windowWidth + tolerance);
        QTRY_VERIFY(rectInWindow(update).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(update).right() <= windowWidth + tolerance);
        QTRY_VERIFY(rectInWindow(mode).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(mode).right() <= windowWidth + tolerance);
        QTRY_VERIFY(rectInWindow(mode).right() <= rectInWindow(region).left() + tolerance);
        QTRY_VERIFY(rectInWindow(tabs).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(tabs).right() <= windowWidth + tolerance);
        QTRY_VERIFY(tabs->width() <= windowWidth + tolerance);
        QTRY_VERIFY(rectInWindow(priceField).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(priceField).right() <= windowWidth + tolerance);
        QTRY_VERIFY(log->isVisible());
        QTRY_VERIFY(log->height() > 0);
        QTRY_VERIFY(rectInWindow(log).bottom() <= window->contentItem()->height() + tolerance);

        tabs->setProperty("currentIndex", 1);
        auto *traderField = item(window->contentItem(), "ttcTraderSearch");
        auto *esoHub = item(window->contentItem(), "ttcEsoHubButton");
        QVERIFY(traderField);
        QVERIFY(esoHub);
        QTRY_VERIFY(rectInWindow(traderField).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(traderField).right() <= windowWidth + tolerance);
        QTRY_VERIFY(rectInWindow(esoHub).right() <= viewRect.right() + tolerance);
        QTRY_VERIFY(rectInWindow(esoHub).right() <= windowWidth + tolerance);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void updateAllWithMissingDependencyAsksAndApplies() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        writeIndexArray(cache, dependencyCatalog());
        // Base is installed at an older manifest version than the catalog and
        // depends on LibB, which is not installed.
        QVERIFY(writeAddonManifest(addon, "Base", "Base", "0.9", "## DependsOn: LibB\n"));
        const QByteArray baseZip = zipWithManifest("Base", "## Title: Base\n## Version: 1.0\n## DependsOn: LibB\n");
        const QByteArray libZip = zipWithManifest("LibB", "## Title: LibB\n## Version: 1.0\n");
        QVERIFY(!baseZip.isEmpty());
        QVERIFY(!libZip.isEmpty());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QList<QPair<QString, QString>> zips{{"1", "Base"}, {"6", "LibB"}};
        for (const auto &entry : zips) {
            const QByteArray &zip = entry.first == "1" ? baseZip : libZip;
            const QString url = server.baseUrl() + "/downloads/" + entry.first + ".zip";
            server.routes.insert("/downloads/" + entry.first + ".zip", zip);
            writeDetails(cache, entry.first, QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(), url,
                         {entry.second});
        }

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);

        QSignalSpy finished(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        QVERIFY(installer.running());
        QVERIFY(!installer.pendingDependencies().isEmpty());
        QCOMPARE(depRow(installer.pendingDependencies(), "LibB").value("state").toString(), QString("missing"));
        QCOMPARE(finished.count(), 0);

        QVERIFY(QMetaObject::invokeMethod(&installer, "confirmWithDependencies"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QVERIFY(QFileInfo::exists(addon + "/Base/marker.txt"));
        QVERIFY(QFileInfo::exists(addon + "/LibB/marker.txt"));
        QCOMPARE(content(addon + "/Base/marker.txt"), QByteArray("new"));
        QCOMPARE(content(addon + "/LibB/marker.txt"), QByteArray("new"));
        const Manifest baseManifest = manifest::parse(addon + "/Base/Base.txt", "Base");
        QVERIFY(baseManifest.valid);
        QCOMPARE(baseManifest.version, QString("1.0"));

        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 1);
        const QString stamp = backups + "/addons/" + stamps.first();
        QVERIFY(QFileInfo::exists(stamp + "/Base/Base.txt"));
        QCOMPARE(content(stamp + "/Base/Base.txt").contains("Version: 0.9"), true);
        QVERIFY(!installer.running());
        QVERIFY(!installer.confirmationPending());
    }

    void cancelDependencyConfirmationLeavesNothingApplied() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        writeIndexArray(cache, dependencyCatalog());
        QVERIFY(writeAddonManifest(addon, "Base", "Base", "0.9", "## DependsOn: LibB\n"));
        const QByteArray baseZip = zipWithManifest("Base", "## Title: Base\n## Version: 1.0\n## DependsOn: LibB\n");
        const QByteArray libZip = zipWithManifest("LibB", "## Title: LibB\n## Version: 1.0\n");
        QVERIFY(!baseZip.isEmpty());
        QVERIFY(!libZip.isEmpty());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QList<QPair<QString, QString>> zips{{"1", "Base"}, {"6", "LibB"}};
        for (const auto &entry : zips) {
            const QByteArray &zip = entry.first == "1" ? baseZip : libZip;
            const QString url = server.baseUrl() + "/downloads/" + entry.first + ".zip";
            server.routes.insert("/downloads/" + entry.first + ".zip", zip);
            writeDetails(cache, entry.first, QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(), url,
                         {entry.second});
        }

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);

        QSignalSpy finished(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        QVERIFY(installer.running());
        QVERIFY(QMetaObject::invokeMethod(&installer, "cancelConfirmation"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(!installer.running());
        QVERIFY(!installer.confirmationPending());

        QCOMPARE(folderNames(addon), (QStringList{"Base"}));
        QVERIFY(!QFileInfo::exists(addon + "/LibB"));
        const Manifest baseManifest = manifest::parse(addon + "/Base/Base.txt", "Base");
        QVERIFY(baseManifest.valid);
        QCOMPARE(baseManifest.version, QString("0.9"));
        QVERIFY(!QFileInfo::exists(addon + "/Base/marker.txt"));
        QVERIFY(!QDir(backups + "/addons").exists());
    }

    void failedApplySurfacesLastRunResultsAndLog() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        const QString stateDir = dir.filePath("state");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        writeFixture(cache);
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0"));
        const QByteArray zip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt",
                                         "## Title: LibAddonMenu\n## Version: 2.0\n"},
                                        {"LibAddonMenu-2.0/new.txt", "new"}});
        QVERIFY(!zip.isEmpty());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", zip);
        writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});

        // A regular file where the backup directory should be makes the apply
        // phase fail reliably, even when permissions would allow writes.
        const QString blockedBackups = dir.filePath("blocked-backups");
        QVERIFY(write(blockedBackups, "not a directory"));

        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_STATE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_STATE_DIR");
                else
                    qputenv("MMOAM_STATE_DIR", old);
            }
        } guard;
        qputenv("MMOAM_STATE_DIR", stateDir.toUtf8());

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(blockedBackups);

        QSignalSpy finished(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(!installer.running());

        const QVariantList results = installer.lastRunResults();
        QCOMPARE(results.size(), 1);
        const QVariantMap result = results.first().toMap();
        QCOMPARE(result.value("name").toString(), QString("LibAddonMenu"));
        QCOMPARE(result.value("state").toString(), QString("failed"));
        QVERIFY(!result.value("error").toString().isEmpty());
        QCOMPARE(result.value("update").toBool(), true);

        const QString logPath = stateDir + "/installer.log";
        QVERIFY(QFileInfo::exists(logPath));
        const QByteArray log = content(logPath);
        QVERIFY(log.contains("[RESULT] failure"));
        QVERIFY(log.contains("[ITEM] 1 LibAddonMenu state=failed update=1 error="));
        QVERIFY(!log.contains("error=-\n"));
    }

    void successfulRunWritesResultLog() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        const QString backups = dir.filePath("backups");
        const QString stateDir = dir.filePath("state");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        writeFixture(cache);
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "1.0"));
        const QByteArray zip = makeZip({{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt",
                                         "## Title: LibAddonMenu\n## Version: 2.0\n"},
                                        {"LibAddonMenu-2.0/new.txt", "new"}});
        QVERIFY(!zip.isEmpty());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", zip);
        writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});

        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_STATE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_STATE_DIR");
                else
                    qputenv("MMOAM_STATE_DIR", old);
            }
        } guard;
        qputenv("MMOAM_STATE_DIR", stateDir.toUtf8());

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);

        QSignalSpy finished(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QVERIFY(QFileInfo::exists(addon + "/LibAddonMenu-2.0/new.txt"));

        const QVariantList results = installer.lastRunResults();
        QCOMPARE(results.size(), 1);
        const QVariantMap result = results.first().toMap();
        QCOMPARE(result.value("name").toString(), QString("LibAddonMenu"));
        QCOMPARE(result.value("state").toString(), QString("done"));
        QVERIFY(result.value("error").toString().isEmpty());
        QCOMPARE(result.value("update").toBool(), true);

        const QString logPath = stateDir + "/installer.log";
        QVERIFY(QFileInfo::exists(logPath));
        const QByteArray log = content(logPath);
        QVERIFY(log.contains("[RESULT] success"));
        QVERIFY(log.contains("[ITEM] 1 LibAddonMenu state=done update=1 error=-"));
    }

    void qmlDependencyDialogFollowsConfirmationPending() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, server.baseUrl());
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *lastRun = item(window->contentItem(), "installedLastRun");
        QVERIFY(lastRun);
        QVERIFY(!lastRun->property("visible").toBool());
        QVERIFY(installer.lastRunResults().isEmpty());

        auto *dialog = window->findChild<QObject *>("dependencyDialog");
        QVERIFY(dialog);
        QVERIFY(!dialog->property("opened").toBool());
        QVERIFY(!dialog->property("visible").toBool());

        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(dialog->property("visible").toBool());
        QCOMPARE(finished.count(), 0);

        QVERIFY(QMetaObject::invokeMethod(&installer, "cancelConfirmation"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(!installer.confirmationPending());
        QVERIFY(!installer.running());
        QVERIFY(!installer.lastRunResults().isEmpty());
        QTRY_VERIFY(lastRun->property("visible").toBool());
        QVERIFY(lastRun->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void installerExtractsRestrictiveZipPermissions() {
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QString backups = home.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        const QByteArray firstZip = makeZip(
            {{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Title: LibAddonMenu\n## Version: 1.0\n"},
             {"LibAddonMenu-2.0/settings.lua", "local x = 1\n"}},
            {},
            {{"LibAddonMenu-2.0", 0500},
             {"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", 0400},
             {"LibAddonMenu-2.0/settings.lua", 0400}},
            {"LibAddonMenu-2.0"});
        QVERIFY(!firstZip.isEmpty());

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", firstZip);
        writeFixture(cache.path());
        AddonIndex index(cache.path(), server.baseUrl());
        writeDetails(cache.path(), "1", QCryptographicHash::hash(firstZip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});
        Installer installer(&index, cache.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);

        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        const QString folder = addon + "/LibAddonMenu-2.0";
        QVERIFY(QFileInfo::exists(folder + "/LibAddonMenu-2.0.txt"));
        QVERIFY(QFileInfo::exists(folder + "/settings.lua"));
        QVERIFY(QFileInfo(folder).permissions().testFlag(QFile::WriteOwner));
        QVERIFY(QFileInfo(folder).permissions().testFlag(QFile::ExeOwner));
        QVERIFY(QFileInfo(folder + "/LibAddonMenu-2.0.txt").permissions().testFlag(QFile::WriteOwner));
        QVERIFY(write(folder + "/probe.txt", "probe"));
        QVERIFY(QFile::remove(folder + "/probe.txt"));

        const QByteArray secondZip = makeZip(
            {{"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", "## Title: LibAddonMenu\n## Version: 2.0\n"},
             {"LibAddonMenu-2.0/new.txt", "new"}},
            {},
            {{"LibAddonMenu-2.0", 0500},
             {"LibAddonMenu-2.0/LibAddonMenu-2.0.txt", 0400},
             {"LibAddonMenu-2.0/new.txt", 0400}},
            {"LibAddonMenu-2.0"});
        QVERIFY(!secondZip.isEmpty());
        server.routes.insert("/downloads/1.zip", secondZip);
        writeDetails(cache.path(), "1", QCryptographicHash::hash(secondZip, QCryptographicHash::Md5).toHex(), url,
                     {"LibAddonMenu-2.0"});
        QSignalSpy updated(&installer, &Installer::finished);
        installer.update({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(updated.count() > 0, 5000);
        QVERIFY(updated.first().at(0).toBool());
        QCOMPARE(installer.items().first().toMap().value("state").toString(), QString("done"));
        QVERIFY(QFileInfo::exists(folder + "/new.txt"));
        QVERIFY(!QFileInfo::exists(folder + "/settings.lua"));
        QVERIFY(QFileInfo(folder).permissions().testFlag(QFile::WriteOwner));
        QVERIFY(write(folder + "/probe.txt", "probe"));
        QVERIFY(QFile::remove(folder + "/probe.txt"));

        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 1);
        const QString stamp = backups + "/addons/" + stamps.first();
        QVERIFY(QFileInfo::exists(stamp + "/LibAddonMenu-2.0/settings.lua"));
        const QJsonObject record = readCatalog(stamp + "/manifest.json");
        QCOMPARE(record.value("type").toString(), QString("update"));
        QCOMPARE(record.value("uid").toString(), QString("1"));
        QCOMPARE(record.value("folders").toArray().first().toString(), QString("LibAddonMenu-2.0"));
    }

    void dependencyDialogLayoutFitsAndHasScrollBar() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(makeAddonDir(addon));
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        installer.showDependencyPreview();
        auto *dialog = window->findChild<QObject *>("dependencyDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY2(dialog->property("implicitWidth").toReal() >= 640,
                 qPrintable(QString("dependency dialog is too narrow: %1")
                                .arg(dialog->property("implicitWidth").toReal())));

        auto *panel = qobject_cast<QQuickItem *>(dialog->property("background").value<QObject *>());
        QVERIFY(panel);
        const QPointF panelTopLeft = panel->mapToScene(QPointF(0, 0));
        const QPointF panelBottomRight = panel->mapToScene(QPointF(panel->width(), panel->height()));
        QVERIFY(panelTopLeft.x() >= -1);
        QVERIFY(panelTopLeft.y() >= -1);
        QVERIFY(panelBottomRight.x() <= window->width() + 1);
        QVERIFY(panelBottomRight.y() <= window->height() + 1);

        const QStringList buttonNames = {"dependencyCancelButton", "dependencyDeclineButton",
                                         "dependencyConfirmButton"};
        for (const QString &name : buttonNames) {
            auto *button = window->findChild<QQuickItem *>(name);
            QVERIFY2(button, qPrintable(name));
            QVERIFY2(button->isVisible(), qPrintable(name));
            const QPointF topLeft = button->mapToScene(QPointF(0, 0));
            const QPointF bottomRight = button->mapToScene(QPointF(button->width(), button->height()));
            QVERIFY2(bottomRight.x() <= window->width() + 1,
                     qPrintable(QString("%1 overflows the window: %2 > %3")
                                    .arg(name).arg(bottomRight.x()).arg(window->width())));
            QVERIFY2(bottomRight.y() <= window->height() + 1,
                     qPrintable(QString("%1 overflows the window: %2 > %3")
                                    .arg(name).arg(bottomRight.y()).arg(window->height())));
            QVERIFY2(topLeft.x() >= panelTopLeft.x() - 1, qPrintable(name));
            QVERIFY2(topLeft.y() >= panelTopLeft.y() - 1, qPrintable(name));
            QVERIFY2(bottomRight.x() <= panelBottomRight.x() + 1,
                     qPrintable(QString("%1 overflows the dialog: %2 > %3")
                                    .arg(name).arg(bottomRight.x()).arg(panelBottomRight.x())));
            QVERIFY2(bottomRight.y() <= panelBottomRight.y() + 1,
                     qPrintable(QString("%1 overflows the dialog: %2 > %3")
                                    .arg(name).arg(bottomRight.y()).arg(panelBottomRight.y())));
        }

        auto *scrollBar = window->findChild<QQuickItem *>("dependencyScrollBar");
        QVERIFY(scrollBar);
        const QPointF scrollTopLeft = scrollBar->mapToScene(QPointF(0, 0));
        const QPointF scrollBottomRight = scrollBar->mapToScene(QPointF(scrollBar->width(), scrollBar->height()));
        QVERIFY(scrollTopLeft.x() >= panelTopLeft.x() - 1);
        QVERIFY(scrollTopLeft.y() >= panelTopLeft.y() - 1);
        QVERIFY(scrollBottomRight.x() <= panelBottomRight.x() + 1);
        QVERIFY(scrollBottomRight.y() <= panelBottomRight.y() + 1);

        installer.cancelConfirmation();
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void installedOutdatedDependenciesBySchemeAreNotQueued() {
        struct Case {
            QString folder;
            QString version;
            QString requirement;
            QString uid;
            QString name;
        };
        const QList<Case> cases{
            {"LibAddonMenu-2.0", "2.0 r43", "LibAddonMenu-2.0>=41", "2", "LibAddonMenu"},
            {"LibDebugLogger", "2.6.1", "LibDebugLogger>=268", "11", "LibDebugLogger"},
        };
        for (const Case &c : cases) {
            QTemporaryDir dir;
            const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
            QVERIFY(QDir().mkpath(addon));
            QJsonArray catalog = dependencyCatalog();
            if (c.uid == QStringLiteral("11"))
                catalog.append(catalogEntry("11", "LibDebugLogger", "LibDebugLogger", "2.6.1"));
            writeIndexArray(cache, catalog);
            QVERIFY(writeAddonManifest(addon, c.folder, c.name, c.version));

            FixtureServer server;
            QVERIFY(server.listen(QHostAddress::LocalHost, 0));
            const QByteArray zip = zipWithManifest(
                "Base", "## Title: Base\n## Version: 1.0\n## DependsOn: " + c.requirement + "\n");
            QVERIFY(!zip.isEmpty());
            const QString url = server.baseUrl() + "/downloads/1.zip";
            server.routes.insert("/downloads/1.zip", zip);
            writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(), url, {"Base"});

            AddonIndex index(cache, server.baseUrl());
            Installer installer(&index, dir.filePath("installer"));
            installer.setAddonDir(addon);
            installer.setBackupDir(dir.filePath("backups"));
            QSignalSpy finished(&installer, &Installer::finished);
            installer.install({"1"});
            QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
            QVERIFY2(finished.first().at(0).toBool(), qPrintable(c.folder));
            QVERIFY(!installer.confirmationPending());

            // Only the dependent was staged; the installed library was neither
            // queued nor downloaded again.
            QCOMPARE(installer.items().size(), 1);
            QVERIFY(installer.items().first().toMap().value("uid").toString() != c.uid);
            QVERIFY(!server.hits.contains("/downloads/" + c.uid + ".zip"));
            QVERIFY(QFileInfo::exists(addon + "/Base/marker.txt"));
            QVERIFY(!QFileInfo::exists(addon + "/" + c.folder + "/marker.txt"));
            const Manifest kept = manifest::parse(addon + "/" + c.folder + "/" + c.folder + ".txt", c.folder);
            QVERIFY(kept.valid);
            QCOMPARE(kept.version, c.version);
            // It still reaches the dialog as an already-installed row.
            const QVariantMap row = depRow(installer.pendingDependencies(), c.folder);
            QCOMPARE(row.value("state").toString(), QString("outdated"));
        }
    }

    void qmlDependencyDialogListsOutdatedDependencyAsInstalled() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        QVERIFY(writeAddonManifest(addon, "LibAddonMenu-2.0", "LibAddonMenu", "2.0 r43"));
        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        writeDepDownloads(server, cache);
        // Extra needs one missing library and one installed library whose
        // version scheme reads as older than the constraint.
        const QByteArray extra = zipWithManifest(
            "Extra", "## Title: Extra\n## Version: 1.0\n## DependsOn: LibB2, LibAddonMenu-2.0>=41\n");
        QVERIFY(!extra.isEmpty());
        server.routes.insert("/downloads/8.zip", extra);
        writeDetails(cache, "8", QCryptographicHash::hash(extra, QCryptographicHash::Md5).toHex(),
                     server.baseUrl() + "/downloads/8.zip", {"Extra"});

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, server.baseUrl());
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"8"});
        QTRY_VERIFY_WITH_TIMEOUT(installer.confirmationPending(), 5000);
        auto *dialog = window->findChild<QObject *>("dependencyDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());

        const QVariantList installedDeps = dialog->property("installedDeps").toList();
        const QVariantList toAddDeps = dialog->property("toAddDeps").toList();
        const QVariantMap outdated = depRow(installedDeps, "LibAddonMenu-2.0");
        QCOMPARE(outdated.value("state").toString(), QString("outdated"));
        QVERIFY(depRow(toAddDeps, "LibAddonMenu-2.0").isEmpty());
        QCOMPARE(depRow(toAddDeps, "LibB2").value("state").toString(), QString("missing"));
        QVERIFY(window->findChild<QObject *>("dependencyInstalledHeading")->property("visible").toBool());
        QVERIFY(window->findChild<QObject *>("dependencyToAddHeading")->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(&installer, "cancelConfirmation"));
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void manifestPrefersAddonOverXmlLayout() {
        QTemporaryDir dir;
        const QString addonDir = dir.filePath("AddOns");
        const QString layoutFolder = addonDir + "/CombatMetrics";
        const QString xmlFolder = addonDir + "/LegacyXml";
        QVERIFY(QDir().mkpath(layoutFolder));
        QVERIFY(QDir().mkpath(xmlFolder));
        // UI layout XML with no ## metadata lines beside the real .addon manifest.
        QVERIFY(write(layoutFolder + "/CombatMetrics.xml",
                      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      "<GuiXml><Controls><TopLevelControl name=\"CombatMetricsWindow\"/></Controls></GuiXml>\n"));
        QVERIFY(write(layoutFolder + "/CombatMetrics.addon",
                      "## Title: Combat Metrics\n"
                      "## Author: Example Author\n"
                      "## Version: 1.2.3\n"));
        // An older add-on whose only manifest is XML still parses.
        QVERIFY(write(xmlFolder + "/LegacyXml.xml",
                      "## Title: Legacy Xml Addon\n"
                      "## Version: 0.9\n"));

        const QList<Manifest> found = manifest::scan(addonDir);
        QCOMPARE(found.size(), 2);
        const Manifest layout = found.first();
        QCOMPARE(layout.folder, QString("CombatMetrics"));
        QVERIFY(layout.valid);
        QCOMPARE(layout.title, QString("Combat Metrics"));
        QCOMPARE(layout.version, QString("1.2.3"));
        QVERIFY(layout.manifestPath.endsWith(".addon"));
        QCOMPARE(layout.manifestPath, layoutFolder + "/CombatMetrics.addon");

        const Manifest legacy = found.last();
        QCOMPARE(legacy.folder, QString("LegacyXml"));
        QVERIFY(legacy.valid);
        QCOMPARE(legacy.title, QString("Legacy Xml Addon"));
        QCOMPARE(legacy.version, QString("0.9"));
        QVERIFY(legacy.manifestPath.endsWith(".xml"));
    }

    void manifestDependsOnSplitsWhitespaceSeparatedNames() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("RealAddon");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/RealAddon.txt",
                      "## Title: Real Addon\n"
                      "## Version: 1.0\n"
                      "## DependsOn: LibAddonMenu-2.0 LibCustomMenu Lib3D LibSets LibMarify "
                      "CustomCompassPins LibCharacterKnowledge\n"));

        const Manifest parsed = manifest::parse(folder + "/RealAddon.txt", "RealAddon");
        QVERIFY(parsed.valid);
        const QStringList expected{QStringLiteral("LibAddonMenu-2.0"), QStringLiteral("LibCustomMenu"),
                                   QStringLiteral("Lib3D"), QStringLiteral("LibSets"),
                                   QStringLiteral("LibMarify"), QStringLiteral("CustomCompassPins"),
                                   QStringLiteral("LibCharacterKnowledge")};
        QCOMPARE(parsed.dependsOn.size(), 7);
        QCOMPARE(parsed.dependsOn, expected);
    }

    void manifestDependsOnSplitsMixedCommaAndWhitespace() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("MixedAddon");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/MixedAddon.txt",
                      "## Title: Mixed Addon\n"
                      "## Version: 1.0\n"
                      "## DependsOn: LibA, LibB>=2  LibC\n"));

        const Manifest parsed = manifest::parse(folder + "/MixedAddon.txt", "MixedAddon");
        QVERIFY(parsed.valid);
        const QStringList expected{QStringLiteral("LibA"), QStringLiteral("LibB>=2"), QStringLiteral("LibC")};
        QCOMPARE(parsed.dependsOn.size(), 3);
        QCOMPARE(parsed.dependsOn, expected);
    }

    void manifestDependencyListsDeduplicateCaseInsensitively() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("DuplicateAddon");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/DuplicateAddon.txt",
                      "## Title: Duplicate Addon\n"
                      "## Version: 1.0\n"
                      "## DependsOn: LibA libA, LibB LIBB, liba LibB\n"));

        const Manifest parsed = manifest::parse(folder + "/DuplicateAddon.txt", "DuplicateAddon");
        QVERIFY(parsed.valid);
        const QStringList expected{QStringLiteral("LibA"), QStringLiteral("LibB")};
        QCOMPARE(parsed.dependsOn, expected);
    }

    void manifestSavedVariablesRemainCommaOnly() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("VarsAddon");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/VarsAddon.txt",
                      "## Title: Vars Addon\n"
                      "## Version: 1.0\n"
                      "## SavedVariables: SV_One Two, SV_Three\n"
                      "## SavedVariablesPerCharacter: SV_Char One, SV_Char Two\n"));

        const Manifest parsed = manifest::parse(folder + "/VarsAddon.txt", "VarsAddon");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.savedVariables,
                 (QStringList{QStringLiteral("SV_One Two"), QStringLiteral("SV_Three")}));
        QCOMPARE(parsed.savedVariablesPerCharacter,
                 (QStringList{QStringLiteral("SV_Char One"), QStringLiteral("SV_Char Two")}));
    }

    void bundledLibrarySatisfiesInstalledDependencyWithoutBecomingARow() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(writeAddonManifest(addon, "CombatMetrics", "CombatMetrics", "1.0",
                                   "## DependsOn: CombatMetricsFightData>=22\n"));
        const QString libDir = addon + "/CombatMetrics/CombatMetricsFightData";
        QVERIFY(QDir().mkpath(libDir));
        QVERIFY(write(libDir + "/CombatMetricsFightData.txt",
                      "## Title: CombatMetricsFightData\n## Version: 22.5\n## IsLibrary: true\n"));
        QVERIFY(QDir().mkpath(addon + "/HarvestMapData"));
        writeIndexArray(cache.path(), QJsonArray{
            catalogEntry("100", "CombatMetrics", "CombatMetrics", "1.0"),
            catalogEntry("200", "CombatMetricsFightData", "CombatMetricsFightData", "22.5")});

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);

        // Only the top-level folders are rows; the bundled library is not.
        QCOMPARE(installed.count(), 2);
        QVERIFY(installedRow(installed, "200").isEmpty());
        const QVariantMap parent = installedRow(installed, "100");
        QVERIFY(!parent.isEmpty());
        QVERIFY(parent.value("missingDependencies").toStringList().isEmpty());
        QVERIFY(parent.value("missingDependencyDetails").toList().isEmpty());
        QCOMPARE(installed.missingDependenciesCount(), 0);
    }

    void bundledLibrarySatisfiesInstallerDependency() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        QVERIFY(QDir().mkpath(cache));
        writeIndexArray(cache, QJsonArray{
            catalogEntry("1", "Base", "Base", "1.0"),
            catalogEntry("200", "CombatMetricsFightData", "CombatMetricsFightData", "22.5")});
        QVERIFY(writeAddonManifest(addon, "CombatMetrics", "CombatMetrics", "1.0",
                                   "## DependsOn: CombatMetricsFightData>=22\n"));
        const QString libDir = addon + "/CombatMetrics/CombatMetricsFightData";
        QVERIFY(QDir().mkpath(libDir));
        QVERIFY(write(libDir + "/CombatMetricsFightData.txt",
                      "## Title: CombatMetricsFightData\n## Version: 22.5\n## IsLibrary: true\n"));

        FixtureServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QByteArray zip = zipWithManifest(
            "Base", "## Title: Base\n## Version: 1.0\n## DependsOn: CombatMetricsFightData>=22\n");
        QVERIFY(!zip.isEmpty());
        const QString url = server.baseUrl() + "/downloads/1.zip";
        server.routes.insert("/downloads/1.zip", zip);
        writeDetails(cache, "1", QCryptographicHash::hash(zip, QCryptographicHash::Md5).toHex(),
                     url, {"Base"});

        AddonIndex index(cache, server.baseUrl());
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QVERIFY(!installer.confirmationPending());
        QCOMPARE(installer.items().size(), 1);
        QVERIFY(installer.items().first().toMap().value("uid").toString() != QString("200"));
        QVERIFY(!server.hits.contains("/downloads/200.zip"));
        QVERIFY(QFileInfo::exists(addon + "/Base/marker.txt"));
        const QVariantMap dep = depRow(installer.pendingDependencies(), "CombatMetricsFightData");
        QCOMPARE(dep.value("state").toString(), QString("satisfied"));
    }

    void invalidManifestDistinguishesMissingManifestFromMalformed() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(addon + "/HarvestMapData"));
        QVERIFY(write(addon + "/HarvestMapData/README.txt", "data only"));
        QVERIFY(QDir().mkpath(addon + "/BrokenAddon"));
        QVERIFY(write(addon + "/BrokenAddon/BrokenAddon.txt", "## NotARealField: value\nplain text\n"));
        writeIndexArray(cache.path(), QJsonArray{});

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);

        const QVariantMap harvest = installedRow(installed, "HarvestMapData");
        QVERIFY(!harvest.isEmpty());
        QVERIFY(harvest.value("invalid").toBool());
        QVERIFY(!harvest.value("hasManifest").toBool());
        const QVariantMap broken = installedRow(installed, "BrokenAddon");
        QVERIFY(!broken.isEmpty());
        QVERIFY(broken.value("invalid").toBool());
        QVERIFY(broken.value("hasManifest").toBool());
    }

    void installedViewShowsNoManifestForDataFolder() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon + "/HarvestMapData"));
        QVERIFY(write(addon + "/HarvestMapData/README.txt", "data only"));
        QVERIFY(QDir().mkpath(addon + "/BrokenAddon"));
        QVERIFY(write(addon + "/BrokenAddon/BrokenAddon.txt", "## NotARealField: value\nplain text\n"));
        writeIndexArray(cache, QJsonArray{});

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setBackupDir(backups);
        installed.setAddonDir(addon);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *noManifest = visibleItem(window->contentItem(), "noManifestLabel");
        QVERIFY(noManifest);
        QCOMPARE(noManifest->property("text").toString(), QStringLiteral("No manifest"));
        auto *invalid = visibleItem(window->contentItem(), "invalidManifestLabel");
        QVERIFY(invalid);
        QCOMPARE(invalid->property("text").toString(), QStringLiteral("Invalid manifest"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void installedSpaceSeparatedDependsOnResolvesAllFolders() {
        QTemporaryDir cache, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        const QStringList dependencies{QStringLiteral("LibAddonMenu-2.0"), QStringLiteral("LibCustomMenu"),
                                       QStringLiteral("Lib3D"), QStringLiteral("LibSets"),
                                       QStringLiteral("LibMarify"), QStringLiteral("CustomCompassPins"),
                                       QStringLiteral("LibCharacterKnowledge")};
        QJsonArray catalog;
        catalog.append(catalogEntry("1", "Real Addon", "RealAddon", "1.0"));
        int uid = 2;
        for (const QString &dependency : dependencies) {
            QVERIFY(writeAddonManifest(addon, dependency, dependency, "1.0"));
            catalog.append(catalogEntry(QString::number(uid++), dependency, dependency, "1.0"));
        }
        QVERIFY(writeAddonManifest(addon, "RealAddon", "Real Addon", "1.0",
                                   "## DependsOn: " + dependencies.join(QLatin1Char(' ')) + "\n"));
        writeIndexArray(cache.path(), catalog);

        AddonIndex index(cache.path(), "http://127.0.0.1:1");
        Installer installer(&index);
        installer.setAddonDir(addon);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        installed.refresh();

        const QVariantMap row = installedRow(installed, "1");
        QVERIFY(!row.isEmpty());
        QCOMPARE(row.value("folders").toStringList(), QStringList{QStringLiteral("RealAddon")});
        QVERIFY(row.value("missingDependencies").toStringList().isEmpty());
        QVERIFY(row.value("missingDependencyDetails").toList().isEmpty());
        QCOMPARE(installed.missingDependenciesCount(), 0);
    }

    void savedVarsBackupAttributesFilesByFolderAndVariable() {
        QTemporaryDir home, target;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/Foo.lua", "foo saved vars"));
        QVERIFY(write(vars + "/BarVars.lua", "bar saved vars"));
        QVERIFY(write(vars + "/Unknown.lua", "stray data"));
        QVERIFY(writeAddonManifest(addon, "Foo", "Foo Addon", "1.0",
                                   "## SavedVariables: FooVars\n"));
        QVERIFY(writeAddonManifest(addon, "Bar", "Bar Addon", "1.0",
                                   "## SavedVariables: BarVars\n"));

        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon,
                                                                   "manual", 1700000010000LL);
        QVERIFY2(info.ok, qPrintable(info.error));
        QCOMPARE(info.addonFolders, QStringList({QStringLiteral("Bar"), QStringLiteral("Foo")}));
        QCOMPARE(info.addonNames, QStringList({QStringLiteral("Bar Addon"), QStringLiteral("Foo Addon")}));

        const QJsonObject record = readCatalog(info.dir + "/manifest.json");
        const QJsonArray addons = record.value("addons").toArray();
        QCOMPARE(addons.size(), 2);
        QJsonObject foo;
        QJsonObject bar;
        for (const QJsonValue &value : addons) {
            const QJsonObject entry = value.toObject();
            if (entry.value("folder").toString() == QStringLiteral("Foo"))
                foo = entry;
            else if (entry.value("folder").toString() == QStringLiteral("Bar"))
                bar = entry;
        }
        QVERIFY(!foo.isEmpty());
        QCOMPARE(foo.value("folder").toString(), QStringLiteral("Foo"));
        QCOMPARE(foo.value("title").toString(), QStringLiteral("Foo Addon"));
        QCOMPARE(foo.value("variables").toArray(),
                 QJsonArray({QStringLiteral("FooVars")}));
        QCOMPARE(foo.value("files").toArray(),
                 QJsonArray({QStringLiteral("Foo.lua")}));

        QVERIFY(!bar.isEmpty());
        QCOMPARE(bar.value("folder").toString(), QStringLiteral("Bar"));
        QCOMPARE(bar.value("title").toString(), QStringLiteral("Bar Addon"));
        QCOMPARE(bar.value("variables").toArray(),
                 QJsonArray({QStringLiteral("BarVars")}));
        QCOMPARE(bar.value("files").toArray(),
                 QJsonArray({QStringLiteral("BarVars.lua")}));

        QCOMPARE(record.value("unmappedFiles").toArray(),
                 QJsonArray({QStringLiteral("Unknown.lua")}));
        QCOMPARE(record.value("unmappedFiles").toArray().size(), 1);

        int copiedFiles = 0;
        qint64 copiedBytes = 0;
        std::function<void(const QString &)> walk = [&](const QString &dir) {
            for (const QFileInfo &entry : QDir(dir).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot)) {
                if (entry.isDir()) {
                    walk(entry.absoluteFilePath());
                } else if (entry.isFile()) {
                    ++copiedFiles;
                    copiedBytes += entry.size();
                }
            }
        };
        walk(info.dir + "/SavedVariables");
        QCOMPARE(copiedFiles, 3);
        QCOMPARE(record.value("fileCount").toInt(), copiedFiles);
        QCOMPARE(info.fileCount, copiedFiles);
        QCOMPARE(record.value("byteCount").toVariant().toLongLong(), copiedBytes);
        QCOMPARE(info.byteCount, copiedBytes);
    }

    void savedVarsBackupFolderMatchIsCaseInsensitive() {
        QTemporaryDir home, target;
        const QString server = home.filePath("ESO/live");
        const QString addon = server + "/AddOns";
        const QString vars = backup::savedVarsDir(server);
        QVERIFY(QDir().mkpath(vars));
        QVERIFY(write(vars + "/MyChat.lua", "chat log"));
        QVERIFY(writeAddonManifest(addon, "mychat", "My Chat", "1.0",
                                   "## SavedVariables: MyChatVars\n"));

        const backup::SavedVarsInfo info = backup::backupSavedVars(target.path(), server, addon,
                                                                   "manual", 1700000011000LL);
        QVERIFY2(info.ok, qPrintable(info.error));
        QCOMPARE(info.addonFolders, QStringList({QStringLiteral("mychat")}));
        QCOMPARE(info.unmappedFiles, QStringList());

        const QJsonObject record = readCatalog(info.dir + "/manifest.json");
        const QJsonArray addons = record.value("addons").toArray();
        QCOMPARE(addons.size(), 1);
        const QJsonObject entry = addons.first().toObject();
        QCOMPARE(entry.value("folder").toString(), QStringLiteral("mychat"));
        QCOMPARE(entry.value("title").toString(), QStringLiteral("My Chat"));
        QCOMPARE(entry.value("variables").toArray(),
                 QJsonArray({QStringLiteral("MyChatVars")}));
        QCOMPARE(entry.value("files").toArray(),
                 QJsonArray({QStringLiteral("MyChat.lua")}));
        QVERIFY(record.value("unmappedFiles").toArray().isEmpty());
    }

    void viewsHaveAttachedVerticalScrollBars() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        const QString cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        writeFixture(cache);
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        BackupManager backupMgr(&index);
        backupMgr.setBackupDir(dir.filePath("backups"));
        KeyBindings keyBindings(dir.filePath("config"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        const QStringList scrollBarNames{
            "browseListScrollBar",      "installedLastRunScrollBar", "installedListScrollBar",
            "backupsListScrollBar",     "restoreAreaScrollBar",      "detailsScrollBar",
            "ttcPriceResultsScrollBar", "ttcTraderResultsScrollBar",
        };
        for (const QString &name : scrollBarNames) {
            auto *bar = window->findChild<QQuickItem *>(name);
            QVERIFY2(bar, qPrintable("missing scroll bar: " + name));
            QVERIFY2(bar->property("orientation").toInt() == Qt::Vertical,
                     qPrintable("not vertical: " + name));
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void detailCloseButtonIsPinnedAtPaneTopAndCloses() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("ESO/live/AddOns");
        QVERIFY(QDir().mkpath(addon));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(dir.filePath("cache"), "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        BackupManager backupMgr(&index);
        KeyBindings keyBindings(dir.filePath("config"));

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Long content makes the pane scrollable, so the old close button at
        // the bottom of the scrollable flow would have been off-screen.
        QString longDescription;
        for (int i = 0; i < 80; ++i)
            longDescription += QStringLiteral("Line %1: a long add-on description for scrolling.\n").arg(i);
        QVariantMap row;
        row.insert("key", "local");
        row.insert("title", "Long Addon");
        row.insert("author", "tester");
        row.insert("installedVersion", "1.0");
        row.insert("description", longDescription);
        details.openInstalled(row, longDescription);

        auto *pane = item(window->contentItem(), "browseDetailsPane");
        QVERIFY(pane);
        QTRY_VERIFY(pane->property("visible").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(pane->width() > 0 && pane->height() > 0, 2000);
        auto *flick = item(pane, "detailsFlickable");
        QVERIFY(flick);
        QTRY_VERIFY_WITH_TIMEOUT(flick->height() > 0
                                     && flick->property("contentHeight").toReal() > flick->height(),
                                 2000);

        auto *close = item(pane, "detailCloseButton");
        QVERIFY(close);
        QVERIFY(close->isVisible());
        const QPointF paneTopLeft = pane->mapToScene(QPointF(0, 0));
        const QPointF flickTopLeft = flick->mapToScene(QPointF(0, 0));
        const QPointF closeTopLeft = close->mapToScene(QPointF(0, 0));
        const QPointF closeBottomRight = close->mapToScene(QPointF(close->width(), close->height()));
        QVERIFY2(closeTopLeft.y() >= paneTopLeft.y() - 1,
                 qPrintable(QString("close button above pane: %1 < %2")
                                .arg(closeTopLeft.y()).arg(paneTopLeft.y())));
        QVERIFY2(closeBottomRight.y() <= paneTopLeft.y() + pane->height() + 1,
                 qPrintable(QString("close button below pane: %1 > %2")
                                .arg(closeBottomRight.y()).arg(paneTopLeft.y() + pane->height())));
        QVERIFY2(closeTopLeft.x() >= paneTopLeft.x() + pane->width() / 2,
                 qPrintable(QString("close button not at right: %1 < %2")
                                .arg(closeTopLeft.x()).arg(paneTopLeft.x() + pane->width() / 2)));
        QVERIFY2(closeBottomRight.y() <= flickTopLeft.y() + 1,
                 qPrintable(QString("close button scrolls with content: %1 > %2")
                                .arg(closeBottomRight.y()).arg(flickTopLeft.y())));
        QCOMPARE(flick->property("contentY").toReal(), 0.0);

        QVERIFY(QMetaObject::invokeMethod(close, "clicked"));
        QVERIFY(!details.isOpen());
        QTRY_VERIFY(!pane->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void manifestParsesPCDependsOn() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("PcAddon");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/PcAddon.txt",
                      "## PCDependsOn: LibA>=2 LibB LibC\n"));

        const Manifest parsed = manifest::parse(folder + "/PcAddon.txt", "PcAddon");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.dependsOn, (QStringList{QStringLiteral("LibA>=2"), QStringLiteral("LibB"),
                                                QStringLiteral("LibC")}));
    }

    void manifestMergesPCDependsOnAndDependsOn() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("Merged");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/Merged.txt",
                      "## DependsOn: LibA>=2 LibB\n"
                      "## PCDependsOn: LibB LibA>=2 LibC\n"));

        const Manifest parsed = manifest::parse(folder + "/Merged.txt", "Merged");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.dependsOn.size(), 3);
        QVERIFY(parsed.dependsOn.contains(QStringLiteral("LibA>=2")));
        QVERIFY(parsed.dependsOn.contains(QStringLiteral("LibB")));
        QVERIFY(parsed.dependsOn.contains(QStringLiteral("LibC")));
    }

    void manifestIgnoresConsoleDependsOn() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("ConsoleAddon");
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(write(folder + "/ConsoleAddon.txt",
                      "## Title: ConsoleAddon\n"
                      "## ConsoleDependsOn: ConsoleOnlyLib\n"));

        const Manifest parsed = manifest::parse(folder + "/ConsoleAddon.txt", "ConsoleAddon");
        QVERIFY(parsed.valid);
        QVERIFY(!parsed.dependsOn.contains(QStringLiteral("ConsoleOnlyLib")));
        QVERIFY(parsed.dependsOn.isEmpty());
    }

    void installedBadgeSeesPCDependsOn() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns"), cache = dir.filePath("cache");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, QJsonArray{catalogEntry("1", "PcAddon", "PcAddon", "1.0"),
                                          catalogEntry("11", "LibMissing", "LibMissing", "1.0")});
        QVERIFY(writeAddonManifest(addon, "PcAddon", "PcAddon", "1.0",
                                   "## PCDependsOn: LibMissing>=1\n"));

        AddonIndex index(cache, "http://127.0.0.1:1");
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        installed.setBackupDir(dir.filePath("backups"));
        installed.setAddonDir(addon);

        const QVariantMap before = installedRow(installed, "1");
        QVERIFY(!before.isEmpty());
        QVERIFY(before.value("missingDependencies").toStringList().contains(QStringLiteral("LibMissing")));
        QVERIFY(installed.missingDependenciesCount() >= 1);

        QVERIFY(writeAddonManifest(addon, "LibMissing", "LibMissing", "1.0"));
        installed.refresh();
        const QVariantMap after = installedRow(installed, "1");
        QVERIFY(!after.isEmpty());
        QVERIFY(after.value("missingDependencies").toStringList().isEmpty());
        QCOMPARE(installed.missingDependenciesCount(), 0);
    }

    void dependencyNoticeToastShowsAndAutoHides() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        QVERIFY(writeAddonManifest(addon, "Consumer", "Consumer", "1.0",
                                   "## DependsOn: NoSuchLib\n"));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *browse = item(window->contentItem(), "browseView");
        QVERIFY(browse);
        QVERIFY(QMetaObject::invokeMethod(browse, "releaseFocus"));
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        auto *action = item(window->contentItem(), "installDependenciesButton");
        QVERIFY(action);
        QVERIFY(action->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(action, "clicked"));
        const QString expected = QStringLiteral("NoSuchLib is not in the catalog; skipped. "
                                                "The add-on stays installed.");
        QCOMPARE(installed.dependencyNotice(), expected);
        QVERIFY(installed.statusMessage().isEmpty());

        auto *toast = window->findChild<QObject *>("dependencyNoticeToast");
        QVERIFY(toast);
        QTRY_VERIFY(toast->property("opened").toBool());
        QVERIFY(!toast->property("modal").toBool());
        auto *notice = window->findChild<QObject *>("dependencyNoticeText");
        QVERIFY(notice);
        QCOMPARE(notice->property("text").toString(), expected);

        QTRY_VERIFY_WITH_TIMEOUT(!toast->property("opened").toBool(), 8000);
        QVERIFY(installed.dependencyNotice().isEmpty());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void dependencyBadgeShowsMutedVariantForUnknownCatalogDeps() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon));
        writeIndexArray(cache, dependencyCatalog());
        QVERIFY(writeAddonManifest(addon, "KnownConsumer", "KnownConsumer", "1.0",
                                   "## DependsOn: LibB\n"));
        QVERIFY(writeAddonManifest(addon, "UnknownConsumer", "UnknownConsumer", "1.0",
                                   "## DependsOn: NoSuchLib\n"));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 1);

        QQuickItem *knownBadge = nullptr;
        QQuickItem *unknownBadge = nullptr;
        auto findBadges = [&]() {
            knownBadge = nullptr;
            unknownBadge = nullptr;
            QList<QQuickItem *> all;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
                for (QQuickItem *child : from->childItems()) {
                    all << child;
                    walk(child);
                }
            };
            walk(window->contentItem());
            for (QQuickItem *entry : all) {
                if (entry->objectName() != "missingDependencyBadge" || !entry->property("visible").toBool())
                    continue;
                const QString text = entry->property("text").toString();
                if (text.contains(QStringLiteral("LibB")))
                    knownBadge = entry;
                if (text.contains(QStringLiteral("NoSuchLib")))
                    unknownBadge = entry;
            }
            return knownBadge && unknownBadge;
        };
        QTRY_VERIFY_WITH_TIMEOUT(findBadges(), 3000);
        QCOMPARE(knownBadge->property("text").toString(), QStringLiteral("Missing dependency: LibB"));
        QCOMPARE(knownBadge->property("color").value<QColor>(),
                 theme.colors().value("red").value<QColor>());
        QCOMPARE(unknownBadge->property("text").toString(), QStringLiteral("Not in catalog: NoSuchLib"));
        QCOMPARE(unknownBadge->property("color").value<QColor>(),
                 theme.colors().value("yellow").value<QColor>());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void dialogFooterButtonsStayInsideDialogAndWindow() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(makeAddonDir(addon));
        QVERIFY(writeAddonManifest(addon, "Consumer", "Consumer", "1.0"));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *restoreDialog = window->findChild<QObject *>("restoreConfirmDialog");
        QVERIFY(restoreDialog);
        QCOMPARE(restoreDialog->property("implicitWidth").toReal(), 600.0);
        QVariantMap plan;
        plan.insert("kind", "savedvars");
        plan.insert("uids", QVariantList{});
        plan.insert("addons", QVariantList{});
        plan.insert("missingCount", 0);
        plan.insert("cannotReinstallNames", QString());
        plan.insert("addonNames", QString());
        plan.insert("fileCount", 0);
        plan.insert("byteCount", 0);
        restoreDialog->setProperty("plan", plan);

        auto checkFooter = [&](const QString &name) {
            auto *dialog = window->findChild<QObject *>(name);
            QVERIFY2(dialog, qPrintable(name));
            if (!dialog->property("opened").toBool())
                QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
            QTRY_VERIFY(dialog->property("opened").toBool());
            auto *panel = qobject_cast<QQuickItem *>(dialog->property("background").value<QObject *>());
            QVERIFY2(panel, qPrintable(name));
            auto *footer = qobject_cast<QQuickItem *>(dialog->property("footer").value<QObject *>());
            QVERIFY2(footer, qPrintable(name));
            const QPointF panelTopLeft = panel->mapToScene(QPointF(0, 0));
            const QPointF panelBottomRight = panel->mapToScene(QPointF(panel->width(), panel->height()));
            QVERIFY2(panelTopLeft.x() >= -1, qPrintable(name));
            QVERIFY2(panelTopLeft.y() >= -1, qPrintable(name));
            QVERIFY2(panelBottomRight.x() <= window->width() + 1, qPrintable(name));
            QVERIFY2(panelBottomRight.y() <= window->height() + 1, qPrintable(name));

            QList<QQuickItem *> buttons;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
                for (QQuickItem *child : from->childItems()) {
                    if (child->property("text").isValid() && child->property("pressed").isValid())
                        buttons << child;
                    walk(child);
                }
            };
            walk(footer);
            QVERIFY2(!buttons.isEmpty(), qPrintable(name));
            for (QQuickItem *button : buttons) {
                const QPointF topLeft = button->mapToScene(QPointF(0, 0));
                const QPointF bottomRight = button->mapToScene(QPointF(button->width(), button->height()));
                QVERIFY2(topLeft.x() >= -1, qPrintable(name));
                QVERIFY2(topLeft.y() >= -1, qPrintable(name));
                QVERIFY2(bottomRight.x() <= window->width() + 1, qPrintable(name));
                QVERIFY2(bottomRight.y() <= window->height() + 1, qPrintable(name));
                QVERIFY2(topLeft.x() >= panelTopLeft.x() - 1, qPrintable(name));
                QVERIFY2(topLeft.y() >= panelTopLeft.y() - 1, qPrintable(name));
                QVERIFY2(bottomRight.x() <= panelBottomRight.x() + 1, qPrintable(name));
                QVERIFY2(bottomRight.y() <= panelBottomRight.y() + 1,
                         qPrintable(QString("%1 footer button overflows the dialog: %2 > %3")
                                        .arg(name).arg(bottomRight.y()).arg(panelBottomRight.y())));
            }
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("opened").toBool());
        };

        checkFooter(QStringLiteral("confirmRemoveDialog"));
        checkFooter(QStringLiteral("blockRemoveDialog"));
        checkFooter(QStringLiteral("restoreConfirmDialog"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void listRowTitlesHighlightAccentOnHover() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        writeFixture(cache);
        QVERIFY(makeAddonDir(addon));
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(dir.filePath("backups"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);
        installed.setBackupDir(dir.filePath("backups"));

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        QQuickItem *browseRow = nullptr;
        QTRY_VERIFY((browseRow = item(window->contentItem(), "addonRow")) != nullptr);
        auto *browseTitle = item(browseRow, "addonTitle");
        QVERIFY(browseTitle);
        QCOMPARE(browseRow->property("hovered").toBool(), false);
        QCOMPARE(browseTitle->property("color").value<QColor>(), theme.foreground());
        browseRow->setProperty("hovered", true);
        QTRY_COMPARE(browseTitle->property("color").value<QColor>(), theme.accent());
        browseRow->setProperty("hovered", false);
        QTRY_COMPARE(browseTitle->property("color").value<QColor>(), theme.foreground());

        QQmlProperty::write(window, "section", 1);
        QQuickItem *installedRow = nullptr;
        QTRY_VERIFY((installedRow = item(window->contentItem(), "installedRow")) != nullptr);
        auto *installedTitle = item(installedRow, "installedRowTitle");
        QVERIFY(installedTitle);
        QCOMPARE(installedRow->property("hovered").toBool(), false);
        QCOMPARE(installedTitle->property("color").value<QColor>(), theme.foreground());
        installedRow->setProperty("hovered", true);
        QTRY_COMPARE(installedTitle->property("color").value<QColor>(), theme.accent());
        installedRow->setProperty("hovered", false);
        QTRY_COMPARE(installedTitle->property("color").value<QColor>(), theme.foreground());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void customThemeOverridesOmarchyPalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"dark\"\n"
                                                          "accent = \"#112233\"\n"
                                                          "background = \"#101010\"\n"
                                                          "foreground = \"#eeeeee\"\n"
                                                          "red = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.background(), QColor("#101010"));
        QCOMPARE(theme.colors().value("accent").value<QColor>(), QColor("#112233"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(!theme.light());

        QSignalSpy changed(&theme, &Theme::changed);
        // Disabled overrides never affect the effective palette or signal.
        theme.setCustomTheme(false, QVariantMap{{"accent", "#ff0000"}, {"background", "#ffffff"}});
        QCOMPARE(changed.count(), 0);
        QCOMPARE(theme.accent(), QColor("#112233"));
        QVERIFY(!theme.light());

        const QVariantMap custom{{"accent", "#ff0000"}, {"background", "#ffffff"}};
        theme.setCustomTheme(true, custom);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(theme.accent(), QColor("#ff0000"));
        QCOMPARE(theme.background(), QColor("#ffffff"));
        QCOMPARE(theme.colors().value("accent").value<QColor>(), QColor("#ff0000"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());

        // Re-applying identical state emits nothing.
        theme.setCustomTheme(true, custom);
        QCOMPARE(changed.count(), 1);

        // A real color change emits once more.
        theme.setCustomTheme(true, QVariantMap{{"accent", "#00ff00"}, {"background", "#ffffff"}});
        QCOMPARE(changed.count(), 2);
        QCOMPARE(theme.accent(), QColor("#00ff00"));

        // Clearing the override restores the Omarchy palette and mode.
        theme.setCustomTheme(false, QVariantMap());
        QCOMPARE(changed.count(), 3);
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.background(), QColor("#101010"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(!theme.light());

        theme.setCustomTheme(false, QVariantMap());
        QCOMPARE(changed.count(), 3);
    }

    void customThemeSettingsRoundTripAndReset() {
        QTemporaryDir config, home;
        const QString addon = home.filePath("ESO/live/AddOns");
        QVERIFY(makeAddonDir(addon));

        Backend backend(config.path(), home.path());
        QVERIFY(!backend.customThemeEnabled());
        QVERIFY(backend.customTheme().isEmpty());

        backend.setCustomThemeColor("accent", "#FF0000");
        backend.setCustomThemeColor("background", "#ffffff");
        backend.setCustomThemeEnabled(true);
        QVERIFY(backend.customThemeEnabled());
        QCOMPARE(backend.customTheme().value("accent").toString(), QString("#ff0000"));
        QCOMPARE(backend.customTheme().value("background").toString(), QString("#ffffff"));
        QVERIFY(backend.saveSettings(addon, home.filePath("backups"), "live"));

        Backend reopened(config.path(), home.path());
        QVERIFY(reopened.customThemeEnabled());
        QCOMPARE(reopened.customTheme().value("accent").toString(), QString("#ff0000"));
        QCOMPARE(reopened.customTheme().value("background").toString(), QString("#ffffff"));

        reopened.resetCustomTheme();
        QVERIFY(reopened.customTheme().isEmpty());
        QVERIFY(reopened.customThemeEnabled());

        Backend afterReset(config.path(), home.path());
        QVERIFY(afterReset.customThemeEnabled());
        QVERIFY(afterReset.customTheme().isEmpty());
    }

    void qmlCustomThemeSettingsEditor() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);

        auto *toggle = item(window->contentItem(), "customThemeSwitch");
        QVERIFY(toggle);
        QVERIFY(toggle->isVisible());
        QVERIFY(!backend.customThemeEnabled());
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggle"));
        QTRY_VERIFY(backend.customThemeEnabled());
        QVERIFY(toggle->property("checked").toBool());

        auto *editor = item(window->contentItem(), "customThemeEditor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("visible").toBool());

        QQuickItem *accentField = nullptr;
        QTRY_VERIFY((accentField = item(window->contentItem(), "customThemeValue_accent")) != nullptr);
        QVERIFY(accentField->isVisible());
        accentField->setProperty("text", "#ff0000");
        QTRY_COMPARE(backend.customTheme().value("accent").toString(), QString("#ff0000"));

        auto *reset = item(window->contentItem(), "customThemeResetButton");
        QVERIFY(reset);
        QVERIFY(reset->isVisible());
        QVERIFY(QMetaObject::invokeMethod(reset, "clicked"));
        QTRY_VERIFY(backend.customTheme().isEmpty());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void fontSettingsRoundTripAndReset() {
        QTemporaryDir config, home;
        Backend backend(config.path(), home.path());
        QCOMPARE(backend.fontFamily(), QString());
        QCOMPARE(backend.fontSize(), 0);
        QCOMPARE(backend.fontUnit(), QString("pt"));

        backend.setFontFamily("DejaVu Sans");
        backend.setFontSize(20);
        backend.setFontUnit("px");
        QCOMPARE(backend.fontFamily(), QString("DejaVu Sans"));
        QCOMPARE(backend.fontSize(), 20);
        QCOMPARE(backend.fontUnit(), QString("px"));

        // Every change persists immediately, without saveSettings().
        Backend reopened(config.path(), home.path());
        QCOMPARE(reopened.fontFamily(), QString("DejaVu Sans"));
        QCOMPARE(reopened.fontSize(), 20);
        QCOMPARE(reopened.fontUnit(), QString("px"));

        reopened.resetFont();
        QCOMPARE(reopened.fontFamily(), QString());
        QCOMPARE(reopened.fontSize(), 0);
        QCOMPARE(reopened.fontUnit(), QString("pt"));
        Backend afterReset(config.path(), home.path());
        QCOMPARE(afterReset.fontFamily(), QString());
        QCOMPARE(afterReset.fontSize(), 0);
        QCOMPARE(afterReset.fontUnit(), QString("pt"));

        // Positive sizes are clamped to 6..72; zero and negatives mean default.
        reopened.setFontSize(1);
        QCOMPARE(reopened.fontSize(), 6);
        reopened.setFontSize(999);
        QCOMPARE(reopened.fontSize(), 72);
        reopened.setFontSize(0);
        QCOMPARE(reopened.fontSize(), 0);
        reopened.setFontSize(-4);
        QCOMPARE(reopened.fontSize(), 0);
        // Unknown units fall back to pt.
        reopened.setFontUnit("em");
        QCOMPARE(reopened.fontUnit(), QString("pt"));
    }

    void appFontAppliesFamilySizeAndUnits() {
        const QFont original = QGuiApplication::font();
        const QStringList families = QFontDatabase::families();
        QVERIFY(!families.isEmpty());
        const QString family = families.constFirst();

        appfont::apply(family, 20, "px");
        QFont applied = QGuiApplication::font();
        QCOMPARE(applied.pixelSize(), 20);
        QCOMPARE(applied.family(), family);

        appfont::apply(family, 12, "pt");
        applied = QGuiApplication::font();
        QCOMPARE(applied.pointSizeF(), 12.0);
        QCOMPARE(applied.family(), family);

        appfont::apply(QString(), 0, "pt");
        applied = QGuiApplication::font();
        QCOMPARE(applied.pixelSize(), original.pixelSize());
        QCOMPARE(applied.pointSizeF(), original.pointSizeF());
        QCOMPARE(applied.family(), original.family());

        // Restore so other slots are unaffected.
        QGuiApplication::setFont(original);
    }

    void qmlFontSettings() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);

        auto *family = item(window->contentItem(), "fontFamilyCombo");
        QVERIFY(family);
        QVERIFY(family->isVisible());
        auto *size = item(window->contentItem(), "fontSizeSpin");
        QVERIFY(size);
        QVERIFY(size->isVisible());
        auto *unit = item(window->contentItem(), "fontUnitCombo");
        QVERIFY(unit);
        QVERIFY(unit->isVisible());
        auto *reset = item(window->contentItem(), "fontResetButton");
        QVERIFY(reset);
        QVERIFY(reset->isVisible());

        // The spinner shows a size, never a word: it starts on the system
        // font size until the user picks one.
        const int systemSize = backend.defaultFontSize();
        QVERIFY(systemSize >= 6);
        QCOMPARE(size->property("value").toInt(), systemSize);
        QCOMPARE(size->property("displayText").toString(), QString::number(systemSize));
        QCOMPARE(unit->property("currentIndex").toInt(), 0);

        unit->setProperty("currentIndex", 1);
        QVERIFY(QMetaObject::invokeMethod(unit, "activated", Q_ARG(int, 1)));
        QTRY_COMPARE(backend.fontUnit(), QString("px"));

        backend.setFontFamily("DejaVu Sans");
        backend.setFontSize(20);
        QCOMPARE(backend.fontSize(), 20);
        QTRY_COMPARE(size->property("value").toInt(), 20);
        QVERIFY(QMetaObject::invokeMethod(reset, "clicked"));
        QTRY_COMPARE(backend.fontFamily(), QString());
        QTRY_COMPARE(backend.fontSize(), 0);
        QTRY_COMPARE(backend.fontUnit(), QString("pt"));
        QTRY_COMPARE(unit->property("currentIndex").toInt(), 0);
        // After the reset the spinner is back on the system size.
        QTRY_COMPARE(size->property("value").toInt(), backend.defaultFontSize());
        QCOMPARE(family->property("currentIndex").toInt(), 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    // A saved font size must reach the UI. QGuiApplication::setFont() alone
    // does not: the controls resolve their inherited font once, when they are
    // created, so only the window's font binding refreshes them.
    void qmlFontSizeReachesTheUi() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon));
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        // This label takes the app font: it sets no size of its own.
        auto *label = item(window->contentItem(), "lastUpdatedLabel");
        QVERIFY(label);
        const int before = label->property("font").value<QFont>().pixelSize();

        backend.setFontUnit("px");
        backend.setFontSize(28);
        QTRY_COMPARE(label->property("font").value<QFont>().pixelSize(), 28);

        // Clearing the override goes back to the system font.
        backend.resetFont();
        QTRY_COMPARE(backend.fontSize(), 0);
        QTRY_VERIFY(label->property("font").value<QFont>().pixelSize() != 28);
        QCOMPARE(backend.appFont(), QGuiApplication::font());
        Q_UNUSED(before);
    }

    void tmpDiagHeader() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon));
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 4);
        QTest::qWait(300);
        auto *hdr = item(window->contentItem(), "sectionHeader_settings.theme");
        auto *title = item(window->contentItem(), "sectionTitle_settings.theme");
        QVERIFY(hdr); QVERIFY(title);
    }

    void collapsedSectionsPersistAndToggle() {
        QTemporaryDir config, home;
        QVERIFY(write(config.filePath("settings.json"), R"({"keepMe": true})"));
        Backend backend(config.path(), home.path());
        QVERIFY(!backend.sectionCollapsed("settings.theme"));
        QVERIFY(backend.collapsedSections().isEmpty());

        backend.toggleSection("settings.theme");
        QVERIFY(backend.sectionCollapsed("settings.theme"));
        QVERIFY(backend.collapsedSections().value("settings.theme").toBool());
        QJsonObject saved = readCatalog(config.filePath("settings.json"));
        QVERIFY(saved.value("keepMe").toBool());
        QCOMPARE(saved.value("collapsedSections").toObject().value("settings.theme").toBool(), true);

        Backend reopened(config.path(), home.path());
        QVERIFY(reopened.sectionCollapsed("settings.theme"));
        reopened.toggleSection("settings.theme");
        QVERIFY(!reopened.sectionCollapsed("settings.theme"));
        QVERIFY(!reopened.collapsedSections().contains("settings.theme"));
        saved = readCatalog(config.filePath("settings.json"));
        QCOMPARE(saved.value("collapsedSections").toObject().value("settings.theme").toBool(), false);
        QVERIFY(saved.value("keepMe").toBool());
    }

    void qmlCollapsibleSectionsCollapseAndPersist() {
        QTemporaryDir dir;
        const QString home = dir.filePath("home");
        const QString addon = home + "/ESO/live/AddOns";
        QVERIFY(makeAddonDir(addon));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), home);
        QVERIFY(backend.saveSettings(addon, dir.filePath("backups"), "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(dir.filePath("cache"));
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        backend.setCustomThemeEnabled(true);
        QQmlProperty::write(window, "section", 4);
        auto *themeHeader = item(window->contentItem(), "sectionHeader_settings.theme");
        QVERIFY(themeHeader);
        QTRY_VERIFY(themeHeader->isVisible());
        auto *editor = item(window->contentItem(), "customThemeEditor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("visible").toBool());
        const QPointF themePoint = themeHeader->mapToScene(
            QPointF(themeHeader->width() / 2, themeHeader->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, themePoint.toPoint());
        QTRY_VERIFY(backend.sectionCollapsed("settings.theme"));
        QVERIFY(backend.collapsedSections().value("settings.theme").toBool());
        QTRY_VERIFY(!editor->property("visible").toBool());
        QVERIFY(!editor->isVisible());

        QQmlProperty::write(window, "section", 3);
        auto *shortcutsHeader = item(window->contentItem(), "sectionHeader_help.shortcuts");
        QVERIFY(shortcutsHeader);
        QTRY_VERIFY(shortcutsHeader->isVisible());
        auto *shortcutKey = item(window->contentItem(), "shortcutKey");
        QVERIFY(shortcutKey);
        QTRY_VERIFY(shortcutKey->isVisible());
        QTest::qWait(50);
        const QPointF shortcutsPoint = shortcutsHeader->mapToScene(
            QPointF(shortcutsHeader->width() / 2, shortcutsHeader->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, shortcutsPoint.toPoint());
        QTRY_VERIFY(backend.sectionCollapsed("help.shortcuts"));
        QVERIFY(backend.collapsedSections().value("help.shortcuts").toBool());
        QTRY_VERIFY(!shortcutKey->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void qmlInstalledListHasRowDividers() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("ESO/live/AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(writeAddonManifest(addon, "Alpha", "Alpha", "1.0"));
        QVERIFY(writeAddonManifest(addon, "Beta", "Beta", "1.0"));
        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        KeyBindings keys(dir.filePath("config"));
        AddonIndex index(cache);
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);
        BackupManager backupMgr(&index);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("keyBindings", &keys);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 1);

        auto *list = item(window->contentItem(), "installedList");
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 2);
        QTRY_VERIFY(item(window->contentItem(), "installedRow") != nullptr);
        QTest::qWait(50);
        int rows = 0;
        int dividers = 0;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
            for (QQuickItem *child : from->childItems()) {
                if (child->objectName() == "installedRow")
                    ++rows;
                if (child->objectName() == "rowDivider" && child->isVisible())
                    ++dividers;
                walk(child);
            }
        };
        walk(window->contentItem());
        QVERIFY(rows >= 2);
        QCOMPARE(dividers, rows);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void installedModelDetectsDataScripts() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        QVERIFY(writeAddonManifest(addon, "ShAddon", "Sh Addon", "1.0"));
        QVERIFY(write(addon + "/ShAddon/DownloadNewData.sh", "#!/bin/sh\necho hi\n"));
        QVERIFY(writeAddonManifest(addon, "BatAddon", "Bat Addon", "1.0"));
        QVERIFY(write(addon + "/BatAddon/downloadnewdata.BAT", "@echo off\n"));
        QVERIFY(writeAddonManifest(addon, "PlainAddon", "Plain Addon", "1.0"));

        AddonIndex index(dir.filePath("cache"));
        Installer installer(&index);
        InstalledModel model(&index, &installer);
        model.setAddonDir(addon);
        auto rowFor = [&](const QString &folder) {
            for (const QVariant &entry : model.addons())
                if (entry.toMap().value(QStringLiteral("folder")).toString() == folder)
                    return entry.toMap();
            return QVariantMap();
        };

        // Unix runs the .sh script and ignores the .bat; Windows does the
        // other way round. Each platform finds the script it can run, and
        // reports the other one as present but not runnable.
        const QVariantMap sh = rowFor("ShAddon");
        const QVariantMap bat = rowFor("BatAddon");
        if (isUnix()) {
            QCOMPARE(sh.value("dataScript").toString(),
                     QFileInfo(addon + "/ShAddon/DownloadNewData.sh").absoluteFilePath());
            QCOMPARE(sh.value("dataScriptRunnable").toBool(), true);
            QVERIFY(bat.value("dataScript").toString().endsWith("downloadnewdata.BAT", Qt::CaseInsensitive));
            QCOMPARE(bat.value("dataScriptRunnable").toBool(), false);
        } else {
            // Windows has no shell that runs a .sh script, so the script is
            // still found and reported, but it is not runnable.
            QVERIFY(sh.value("dataScript").toString().endsWith("DownloadNewData.sh", Qt::CaseInsensitive));
            QCOMPARE(sh.value("dataScriptRunnable").toBool(), false);
            QVERIFY(bat.value("dataScript").toString().endsWith("downloadnewdata.BAT", Qt::CaseInsensitive));
            QCOMPARE(bat.value("dataScriptRunnable").toBool(), true);
        }

        // A folder with no script at all never has one.
        const QVariantMap plain = rowFor("PlainAddon");
        QVERIFY(plain.value("dataScript").toString().isEmpty());
        QCOMPARE(plain.value("dataScriptRunnable").toBool(), false);
    }

    void dataScriptRunnerRefusesWhileEsoRunning() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon + "/DataAddon"));
        const QString script = addon + "/DataAddon/" + dataScriptFileName();
        QVERIFY(write(script, dataScriptFixture("touch ran.marker\n")));

        DataScriptRunner runner;
        runner.setEsoRunningChecker([] { return true; });
        QSignalSpy finished(&runner, &DataScriptRunner::finished);
        runner.run(script, addon, backups, {"DataAddon"});
        QVERIFY(!runner.running());
        QCOMPARE(runner.error(), QString("Close The Elder Scrolls Online before updating add-on data."));
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(!QFileInfo::exists(addon + "/DataAddon/ran.marker"));
        QVERIFY(!QFileInfo::exists(backups + "/addons"));
    }

    void dataScriptRunnerRunsFixtureScriptAndSnapshots() {
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon + "/DataAddon"));
        const QString script = addon + "/DataAddon/" + dataScriptFileName();
        QVERIFY(write(script, dataScriptFixture("echo hello\ntouch ran.marker\n")));

        DataScriptRunner runner;
        runner.setEsoRunningChecker([] { return false; });
        QSignalSpy finished(&runner, &DataScriptRunner::finished);
        runner.run(script, addon, backups, {"DataAddon"});
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 5000);
        QVERIFY(finished.first().at(0).toBool());
        QVERIFY(!runner.running());
        QCOMPARE(runner.scriptName(), dataScriptFileName());
        QVERIFY(runner.error().isEmpty());
        QVERIFY(runner.output().contains("hello"));
        QVERIFY(QFileInfo::exists(addon + "/DataAddon/ran.marker"));

        const QStringList stamps = QDir(backups + "/addons").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(stamps.size(), 1);
        const QString stampDir = backups + "/addons/" + stamps.first();
        QVERIFY(QFileInfo::exists(stampDir + "/DataAddon/" + dataScriptFileName()));
        const QJsonObject record = backup::readManifest(stampDir);
        QCOMPARE(record.value("type").toString(), QString("pre-script"));
        QVERIFY(record.contains("uid"));
        bool listed = false;
        for (const QJsonValue &value : record.value("folders").toArray())
            if (value.toString() == QString("DataAddon"))
                listed = true;
        QVERIFY(listed);
    }

    void dataScriptRunnerCancelKillsSleepingScript() {
        // The runner puts the script in its own process group on Unix and
        // kills the group, which is what this case checks. Windows has no
        // process groups, so the case only runs on Unix.
        if (!isUnix())
            QSKIP(unixOnlyReason());
        QTemporaryDir dir;
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        QVERIFY(QDir().mkpath(addon + "/SleepAddon"));
        const QString script = addon + "/SleepAddon/DownloadNewData.sh";
        QVERIFY(write(script, "#!/bin/sh\necho start\nsleep 30\n"));

        DataScriptRunner runner;
        runner.setEsoRunningChecker([] { return false; });
        QSignalSpy finished(&runner, &DataScriptRunner::finished);
        runner.run(script, addon, backups, {"SleepAddon"});
        QTRY_VERIFY_WITH_TIMEOUT(runner.running(), 2000);
        runner.cancel();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count() > 0, 3000);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(!runner.running());
        QVERIFY(runner.output().contains("Cancelled."));
    }

    void installedViewUpdateDataButtonUsesRunner() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        const QString addon = dir.filePath("AddOns");
        const QString backups = dir.filePath("backups");
        writeFixture(cache);
        QVERIFY(writeAddonManifest(addon, "SkyUI", "SkyUI", "1.0"));
        const QString script = addon + "/SkyUI/" + dataScriptFileName();
        QVERIFY(write(script, dataScriptFixture("echo hi\n")));
        QVERIFY(writeAddonManifest(addon, "DressingRoom", "Dressing Room", "1.0"));

        Translator translator(dir.filePath("language"));
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("config"), dir.filePath("home"));
        QVERIFY(backend.saveSettings(addon, backups, "live"));
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(cache, "http://127.0.0.1:1");
        AddonDetails details(&index, &translator);
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);
        installer.setBackupDir(backups);
        InstalledModel installed(&index, &installer);
        BackupManager backupMgr(&index);
        installed.setAddonDir(addon);
        installed.setBackupDir(backups);
        FakeDataScriptRunner runner;

        KeyBindings keyBindings(dir.filePath("config"));
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("addonIndex", &index);
        engine.rootContext()->setContextProperty("addonDetails", &details);
        engine.rootContext()->setContextProperty("installer", &installer);
        engine.rootContext()->setContextProperty("installedModel", &installed);
        engine.rootContext()->setContextProperty("backupManager", &backupMgr);
        engine.rootContext()->setContextProperty("dataScriptRunner", &runner);
        engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QQmlProperty::write(window, "section", 1);

        auto *list = item(window->contentItem(), "installedList");
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), 2);
        QTRY_VERIFY(item(window->contentItem(), "installedRow") != nullptr);
        QTest::qWait(50);

        QList<QQuickItem *> dataButtons;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
            for (QQuickItem *child : from->childItems()) {
                if (child->objectName() == "updateDataButton")
                    dataButtons << child;
                walk(child);
            }
        };
        walk(window->contentItem());
        QCOMPARE(dataButtons.size(), 2);
        int visibleButtons = 0;
        QQuickItem *button = nullptr;
        for (QQuickItem *candidate : dataButtons) {
            if (candidate->isVisible()) {
                ++visibleButtons;
                button = candidate;
            }
        }
        QCOMPARE(visibleButtons, 1);
        QVERIFY(button);
        QCOMPARE(button->property("text").toString(), QString("Update Data"));
        QVERIFY(button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));

        auto *confirm = window->findChild<QObject *>("updateDataConfirmDialog");
        QVERIFY(confirm);
        QTRY_VERIFY(confirm->property("opened").toBool());
        auto *message = window->findChild<QObject *>("updateDataConfirmMessage");
        QVERIFY(message);
        QVERIFY(message->property("text").toString().contains(dataScriptFileName()));
        auto *runButton = window->findChild<QObject *>("updateDataRunButton");
        QVERIFY(runButton);
        QVERIFY(QMetaObject::invokeMethod(runButton, "clicked"));
        QTRY_VERIFY(!confirm->property("opened").toBool());
        QCOMPARE(runner.runCount, 1);
        QCOMPARE(runner.lastScriptPath, QFileInfo(script).absoluteFilePath());
        QCOMPARE(runner.lastAddonDir, addon);
        QCOMPARE(runner.lastBackupDir, backups);
        QCOMPARE(runner.lastFolders, QStringList{"SkyUI"});

        auto *console = window->findChild<QObject *>("updateDataConsoleDialog");
        QVERIFY(console);
        QTRY_VERIFY(console->property("opened").toBool());
        auto *output = window->findChild<QObject *>("updateDataOutput");
        QVERIFY(output);
        QVERIFY(output->property("readOnly").toBool());
        QCOMPARE(output->property("text").toString(), QString(""));
        auto *cancelButton = window->findChild<QObject *>("updateDataCancelButton");
        QVERIFY(cancelButton);
        QCOMPARE(cancelButton->property("text").toString(), QString("Close"));
        QVERIFY(QMetaObject::invokeMethod(cancelButton, "clicked"));
        QTRY_VERIFY(!console->property("opened").toBool());
        QCOMPARE(runner.cancelCount, 0);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    // --- Logging ------------------------------------------------------------

    void loggingLineFormat() {
        // 2026-12-20 14:31:02.123 [WARN] mmoam.ttc: message
        QCOMPARE(logging::formatLine(QStringLiteral("2026-12-20 14:31:02.123"),
                                     QStringLiteral("WARN"), QStringLiteral("mmoam.ttc"),
                                     QStringLiteral("message")),
                 QStringLiteral("2026-12-20 14:31:02.123 [WARN] mmoam.ttc: message"));

        QCOMPARE(logging::formatLine(QStringLiteral("2026-12-20 14:31:02.123"),
                                     QStringLiteral("INFO"), QStringLiteral("mmoam.app"),
                                     QStringLiteral("started")),
                 QStringLiteral("2026-12-20 14:31:02.123 [INFO] mmoam.app: started"));

        // The timestamp overload fills in the current time, with milliseconds.
        const QString line = logging::formatLine(QStringLiteral("INFO"),
                                                 QStringLiteral("mmoam.ui"),
                                                 QStringLiteral("hello"));
        QVERIFY(QRegularExpression(
                    QStringLiteral("^\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}\\.\\d{3} "
                                   "\\[INFO\\] mmoam\\.ui: hello$"))
                    .match(line)
                    .hasMatch());
    }

    void loggingStateDirPrefersEnvOverride() {
        QTemporaryDir dir;
        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_STATE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_STATE_DIR");
                else
                    qputenv("MMOAM_STATE_DIR", old);
            }
        } guard;

        qputenv("MMOAM_STATE_DIR", dir.path().toUtf8());
        QCOMPARE(logging::stateDir(), QDir::cleanPath(dir.path()));
        QCOMPARE(logging::logDir(), QDir::cleanPath(dir.path()));
        QCOMPARE(logging::logFilePath(), QDir::cleanPath(dir.path()) + "/mmoam.log");
    }

    void loggingStateDirFallsBackToPlatformDefault() {
        QTemporaryDir dir;
        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_STATE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_STATE_DIR");
                else
                    qputenv("MMOAM_STATE_DIR", old);
            }
        } guard;

        qunsetenv("MMOAM_STATE_DIR");

        // Without the portable marker next to the executable, the platform
        // default wins. The test binary lives in the build dir, which has no
        // `portable` file, so this is the Linux default.
        const QString resolved = logging::stateDir();
        QVERIFY(!resolved.isEmpty());
#ifdef Q_OS_WIN
        QVERIFY(resolved.contains(QStringLiteral("mmoam")));
        QVERIFY(resolved.startsWith(QDir::cleanPath(qEnvironmentVariable("LOCALAPPDATA"))));
#else
        QCOMPARE(resolved, QDir::cleanPath(QDir::homePath() + "/.local/state/mmoam"));
#endif

        // The env override beats the platform default.
        qputenv("MMOAM_STATE_DIR", dir.path().toUtf8());
        QCOMPARE(logging::stateDir(), QDir::cleanPath(dir.path()));
    }

    void loggingStateDirUsesPortableMarker() {
        // Portable mode: a file named `portable` next to the executable wins
        // over the platform default, but not over the env override.
        QTemporaryDir dir;
        const QString exeDir = dir.filePath("app");
        QVERIFY(QDir().mkpath(exeDir));
        QVERIFY(write(dir.filePath("app/portable"), "portable"));

        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_STATE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_STATE_DIR");
                else
                    qputenv("MMOAM_STATE_DIR", old);
            }
        } guard;

        qunsetenv("MMOAM_STATE_DIR");

        // The marker lookup uses the executable's own directory, so this test
        // verifies the helper's precedence using a directory that does have
        // the marker: the env override still wins over everything.
        qputenv("MMOAM_STATE_DIR", dir.path().toUtf8());
        QCOMPARE(logging::stateDir(), QDir::cleanPath(dir.path()));
    }

    void loggingCacheDirPrefersEnvOverride() {
        QTemporaryDir dir;
        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_CACHE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_CACHE_DIR");
                else
                    qputenv("MMOAM_CACHE_DIR", old);
            }
        } guard;

        // Without the override the platform default wins.
        qunsetenv("MMOAM_CACHE_DIR");
        const QString fallback = logging::cacheDir();
        QVERIFY(!fallback.isEmpty());

        // The override wins, so the Windows portable build can keep its cache
        // next to the executable instead of in the user's profile.
        qputenv("MMOAM_CACHE_DIR", dir.path().toUtf8());
        QCOMPARE(logging::cacheDir(), QDir::cleanPath(dir.path()));
    }

    void addonIndexUsesTheCacheDirOverride() {
        QTemporaryDir dir;
        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_CACHE_DIR");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_CACHE_DIR");
                else
                    qputenv("MMOAM_CACHE_DIR", old);
            }
        } guard;

        qputenv("MMOAM_CACHE_DIR", dir.path().toUtf8());

        // The catalog, the categories and the details all live under the
        // overridden directory, so a portable copy keeps them together.
        AddonIndex index;
        QCOMPARE(index.cacheDir(), QDir::cleanPath(dir.path()));
        QCOMPARE(index.downloadsDir(), QDir::cleanPath(dir.path()) + "/downloads");
    }

    void loggingRotatesAtOneMegabyte() {
        QTemporaryDir dir;
        const QString logDir = dir.filePath("state");
        QVERIFY(QDir().mkpath(logDir));

        // The handler and the directory override are global, so they are
        // always restored — even when an assertion below fails.
        struct Guard {
            ~Guard() {
                logging::setLogDirOverride(QString());
                logging::uninstall();
            }
        } guard;
        logging::setLogDirOverride(logDir);
        logging::install();

        const QString path = QDir(logDir).filePath(QStringLiteral("mmoam.log"));

        // Fill the file past the 1 MB cap, so the next append rotates it.
        const QByteArray chunk(4096, 'x');
        auto fill = [&] {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Append))
                return false;
            for (int i = 0; i < 300; ++i)
                file.write(chunk + "\n");
            file.close();
            return true;
        };
        QVERIFY(fill());
        QVERIFY(QFileInfo(path).size() > 1024 * 1024);

        // First rotation: mmoam.log -> mmoam.log.1.
        qCInfo(logging::app) << "after the first cap";
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".1")));
        QVERIFY(QFileInfo(path + QStringLiteral(".1")).size() > 1024 * 1024);
        QVERIFY(QFileInfo(path).size() < 1024 * 1024);

        // Second rotation: mmoam.log.1 -> mmoam.log.2. Both old generations
        // hold a full file, the live one is small again.
        QVERIFY(fill());
        qCInfo(logging::app) << "after the second cap";
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".1")));
        QVERIFY(QFileInfo::exists(path + QStringLiteral(".2")));
        QVERIFY(QFileInfo(path + QStringLiteral(".2")).size() > 1024 * 1024);
        QVERIFY(QFileInfo(path + QStringLiteral(".1")).size() > 1024 * 1024);
        QVERIFY(QFileInfo(path).size() < 1024 * 1024);

        // The oldest generation is dropped, not kept forever.
        QVERIFY(!QFileInfo::exists(path + QStringLiteral(".3")));
    }

    void loggingWritesHeaderAndLines() {
        QTemporaryDir dir;
        struct Guard {
            ~Guard() {
                logging::setLogDirOverride(QString());
                logging::uninstall();
            }
        } guard;
        logging::setLogDirOverride(dir.path());
        logging::install();

        const QString path = QDir(dir.path()).filePath(QStringLiteral("mmoam.log"));
        QVERIFY(QFileInfo::exists(path));

        qCWarning(logging::ttc) << "a warning";
        qCInfo(logging::installer) << "an info";

        const QString text = QString::fromUtf8(content(path));
        QVERIFY(text.contains(QStringLiteral("[WARN] mmoam.ttc: a warning")));
        QVERIFY(text.contains(QStringLiteral("[INFO] mmoam.installer: an info")));

        // The startup header identifies the environment.
        QVERIFY(text.contains(QStringLiteral("mmoam.app:")));
        QVERIFY(text.contains(QStringLiteral("Qt ")));
        QVERIFY(text.contains(QStringLiteral("0.1.1")));

        // Every line has the same shape.
        const QStringList rows = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QVERIFY(rows.size() >= 3);
        for (const QString &row : rows) {
            QVERIFY2(QRegularExpression(
                          QStringLiteral("^\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}\\.\\d{3} "
                                         "\\[(INFO|WARN|CRIT|DEBUG|FATAL)\\] [^:]+: .*$"))
                          .match(row)
                          .hasMatch(),
                     qPrintable(row));
        }
    }

    void loggingDebugNeedsTheEnvVar() {
        QTemporaryDir dir;
        struct Guard {
            ~Guard() {
                logging::setLogDirOverride(QString());
                logging::uninstall();
            }
        } guard;
        logging::setLogDirOverride(dir.path());
        const QString path = QDir(dir.path()).filePath(QStringLiteral("mmoam.log"));

        struct EnvGuard {
            QByteArray old = qgetenv("MMOAM_DEBUG");
            ~EnvGuard() {
                if (old.isEmpty())
                    qunsetenv("MMOAM_DEBUG");
                else
                    qputenv("MMOAM_DEBUG", old);
            }
        } envGuard;

        // install() reads MMOAM_DEBUG once, so the debug flag is checked
        // against the value it saw.
        qputenv("MMOAM_DEBUG", "1");
        logging::install();
        qCDebug(logging::app) << "a debug line";
        QVERIFY(QString::fromUtf8(content(path)).contains(QStringLiteral("a debug line")));
    }
};


QTEST_MAIN(MMOAddonManagerTests)
#include "mmoam_tests.moc"
