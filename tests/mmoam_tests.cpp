#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QHostAddress>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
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

#include <archive.h>
#include <archive_entry.h>

#include "addonindex.h"
#include "backend.h"
#include "filepicker.h"
#include "installer.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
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

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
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

void writeDetails(const QString &cache, const QString &uid, const QString &md5, const QString &url,
                  const QStringList &dirs) {
    QDir().mkpath(cache + "/details");
    const QJsonArray data{detailObject(uid, md5, url, dirs)};
    write(cache + "/details/" + uid + ".json",
          QJsonDocument(envelope(QDateTime::currentMSecsSinceEpoch(), data)).toJson());
}

// A real zip archive, written with the same libarchive the installer reads.
QByteArray makeZip(const QList<QPair<QString, QByteArray>> &files,
                   const QList<QPair<QString, QString>> &links = {}) {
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
    auto add = [&](const QString &name, mode_t type, const QByteArray &content, const QString &target) {
        archive_entry *entry = archive_entry_new();
        archive_entry_set_pathname(entry, name.toUtf8().constData());
        archive_entry_set_filetype(entry, type);
        archive_entry_set_perm(entry, 0644);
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
    for (const auto &file : files)
        ok = ok && add(file.first, AE_IFREG, file.second, QString());
    for (const auto &link : links)
        ok = ok && add(link.first, AE_IFLNK, QByteArray(), link.second);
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

} // namespace

class MMOAddonManagerTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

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
        QSignalSpy finished(&installer, &Installer::finished);
        installer.install({"1"});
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
        Installer installer(&index, dir.filePath("installer"));
        installer.setAddonDir(addon);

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
        engine.rootContext()->setContextProperty("installer", &installer);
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
        QVERIFY(search->property("activeFocus").toBool());
        search->forceActiveFocus();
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

    void windowLoadsAndGatesFirstRun() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/config", dir.path() + "/home");
        FakePicker picker;
        backend.setFilePicker(&picker);
        AddonIndex index(dir.filePath("cache"));
        Installer installer(&index, dir.filePath("installer"));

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
        engine.rootContext()->setContextProperty("installer", &installer);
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
        QCOMPARE(window->property("section").toInt(), 3);
        auto *banner = item(window->contentItem(), "setupBanner");
        QVERIFY(banner);
        QVERIFY(banner->property("visible").toBool());

        auto *addonField = item(window->contentItem(), "addonField");
        QVERIFY(addonField);
        auto *aboutText = window->findChild<QObject *>("aboutText");
        QVERIFY(aboutText);
        QCOMPARE(aboutText->property("text").toString(),
                 QString("MMO Addon Manager — developed by UriX3 · https://uritechlab.com · © 2026 · Apache-2.0"));

        // A search field owns the keyboard on Browse, so single-key
        // shortcuts are off until focus moves elsewhere.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QTest::keyClick(window, Qt::Key_Comma, Qt::ControlModifier);
        QCOMPARE(window->property("section").toInt(), 3);
        QTest::keyClick(window, '2');
        QCOMPARE(window->property("section").toInt(), 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(MMOAddonManagerTests)
#include "mmoam_tests.moc"
