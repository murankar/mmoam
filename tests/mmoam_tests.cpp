#include <QDir>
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
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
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

    void windowLoadsAndGatesFirstRun() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path() + "/config", dir.path() + "/home");
        FakePicker picker;
        backend.setFilePicker(&picker);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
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

        QTest::keyClick(window, '?');
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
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
