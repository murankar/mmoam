// mmoam — one line on what it does.

#include <QByteArray>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlProperty>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

#include <iostream>
#include <memory>

#include "addondetails.h"
#include "addonindex.h"
#include "appfont.h"
#include "backupmanager.h"
#include "backend.h"
#include "datascript.h"
#include "installer.h"
#include "installedmodel.h"
#include "keybindings.h"
#include "logging.h"
#include "pricesearch.h"
#include "theme.h"
#include "translator.h"
#include "tradersearch.h"
#include "ttcmanager.h"

// One of the two pickers is built per platform: the XDG desktop portal on
// Unix-like systems, Qt's own directory dialog everywhere else.
#ifdef Q_OS_UNIX
#include "portalfilepicker.h"
#else
#include "nativefilepicker.h"
#endif

namespace {
// One source of truth: QML reads Qt.application.version and --version prints
// the same string.
constexpr const char *kVersion = "0.1.1";

// The directory chooser for this platform: the XDG desktop portal where it
// exists, Qt's own dialog everywhere else. One place decides, so the rest of
// the app only sees the FilePicker interface.
std::unique_ptr<FilePicker> makeFilePicker() {
#ifdef Q_OS_UNIX
    return std::make_unique<PortalFilePicker>();
#else
    return std::make_unique<NativeFilePicker>();
#endif
}

// QML visual children are not necessarily QObject children, so the harness
// finds panes by walking the item tree.
QQuickItem *findItem(QQuickItem *from, const QString &name) {
    if (!from) return nullptr;
    for (QQuickItem *child : from->childItems()) {
        if (child->objectName() == name) return child;
        if (QQuickItem *found = findItem(child, name)) return found;
    }
    return nullptr;
}
} // namespace

int main(int argc, char *argv[]) {
    // These answers need no window. Decide before QGuiApplication's
    // constructor, which aborts on a machine without a display.
    for (int i = 1; i < argc; ++i) {
        const QByteArray argument(argv[i]);
        if (argument == "--version" || argument == "-v") {
            std::cout << "mmoam " << kVersion << '\n';
            return 0;
        }
        if (argument == "--help" || argument == "-h") {
            std::cout << "Usage: mmoam [OPTIONS]\n\n"
                         "Manage Elder Scrolls Online add-ons.\n\n"
                         "  --version       Print the version and exit\n"
                         "  --help          Show this help and exit\n"
                         "  --ttc-headless  Run the TTC price table updater without a window\n";
            return 0;
        }
        if (argument == "--ttc-headless") {
            QCoreApplication app(argc, argv);
            app.setApplicationName("mmoam");
            app.setApplicationVersion(QString::fromLatin1(kVersion));
            // Installed before the TTC updater logs anything.
            logging::install();
            // The headless flag marks this process as the background service
            // itself: it keeps persistent mode even when the service manager
            // cannot be reached. The systemd unit and the Windows Scheduled
            // Task both start this very entry point.
            TtcManager ttc({}, {}, nullptr, true);
            if (!ttc.prepareHeadless()) return 0;
            return app.exec();
        }
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("mmoam");
    app.setApplicationVersion(QString::fromLatin1(kVersion));

    // First thing after the application exists, so everything logged later
    // (including Qt's own warnings) lands in mmoam.log.
    logging::install();
    qCInfo(logging::app) << "starting" << kVersion << "on" << QGuiApplication::platformName();

    // Matches the window to mmoam.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("mmoam");
    app.setWindowIcon(QIcon::fromTheme("mmoam", QIcon(":/mmoam.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;
    qCInfo(logging::app) << "addon dir:" << backend.addonDir() << "backup dir:" << backend.backupDir()
                          << "server:" << backend.serverDir();
    theme.setCustomTheme(backend.customThemeEnabled(), backend.customTheme());
    const auto applyCustomTheme = [&] { theme.setCustomTheme(backend.customThemeEnabled(), backend.customTheme()); };
    QObject::connect(&backend, &Backend::customThemeEnabledChanged, &theme, applyCustomTheme);
    QObject::connect(&backend, &Backend::customThemeChanged, &theme, applyCustomTheme);
    const auto applyFont = [&backend] {
        appfont::apply(backend.fontFamily(), backend.fontSize(), backend.fontUnit());
    };
    applyFont();
    // The app font follows the resolved one, so the window and QGuiApplication
    // never disagree about the size the user picked.
    QObject::connect(&backend, &Backend::appFontChanged, &backend, applyFont);    KeyBindings keyBindings;
    AddonIndex addonIndex;
    AddonDetails addonDetails(&addonIndex, &translator);
    Installer installer(&addonIndex);
    InstalledModel installed(&addonIndex, &installer);
    BackupManager backups(&addonIndex);
    DataScriptRunner dataScriptRunner;
    TtcManager ttc;
    PriceSearch priceSearch;
    TraderSearch traderSearch;
    // Add-ons are installed into the folder kept in settings; connect before
    // the window opens so startup detection and later saves agree.
    installer.setAddonDir(backend.addonDir());
    installer.setBackupDir(backend.backupDir());
    installed.setBackupDir(backend.backupDir());
    installed.setAddonDir(backend.addonDir());
    backups.setAddonDir(backend.addonDir());
    backups.setBackupDir(backend.backupDir());
    ttc.setAddonDir(backend.addonDir());
    priceSearch.setAddonDir(backend.addonDir());
    traderSearch.setAddonDir(backend.addonDir());
    // Restoring a SavedVariables backup reinstalls missing add-ons through
    // the same pipeline (and the same dependency dialog) as a normal install.
    backups.setReinstallRequest([&installer](const QStringList &uids) {
        QVariantList values;
        for (const QString &uid : uids)
            values << uid;
        installer.install(values);
    });
    QObject::connect(&backend, &Backend::addonDirChanged, &installer, [&] {
        installer.setAddonDir(backend.addonDir());
        installed.setAddonDir(backend.addonDir());
        backups.setAddonDir(backend.addonDir());
        ttc.setAddonDir(backend.addonDir());
        priceSearch.setAddonDir(backend.addonDir());
        traderSearch.setAddonDir(backend.addonDir());
    });
    QObject::connect(&backend, &Backend::backupDirChanged, &installer, [&] {
        installer.setBackupDir(backend.backupDir());
        installed.setBackupDir(backend.backupDir());
        backups.setBackupDir(backend.backupDir());
        backups.refresh();
    });
    // A catalog refresh changes the available versions. No update is ever
    // started from this callback; installs and updates trigger their own
    // rescan inside InstalledModel.
    QObject::connect(&addonIndex, &AddonIndex::refreshed, &installed, [&] { installed.refresh(); });
    // Directory picks go through the XDG portal on Unix-like systems, and
    // through Qt's own directory dialog everywhere else (Windows).
    std::unique_ptr<FilePicker> picker = makeFilePicker();
    backend.setFilePicker(picker.get());

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    QObject::connect(&translator, &Translator::changed, &keyBindings, &KeyBindings::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("keyBindings", &keyBindings);
    engine.rootContext()->setContextProperty("addonIndex", &addonIndex);
    engine.rootContext()->setContextProperty("addonDetails", &addonDetails);
    engine.rootContext()->setContextProperty("installer", &installer);
    engine.rootContext()->setContextProperty("installedModel", &installed);
    engine.rootContext()->setContextProperty("backupManager", &backups);
    engine.rootContext()->setContextProperty("dataScriptRunner", &dataScriptRunner);
    engine.rootContext()->setContextProperty("ttcManager", &ttc);
    engine.rootContext()->setContextProperty("priceSearch", &priceSearch);
    engine.rootContext()->setContextProperty("traderSearch", &traderSearch);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    // A fetch is asynchronous and holds its own event-loop lock.
    addonIndex.refreshIfStale();

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        // The harness sets these to inspect a section whose text field would
        // otherwise own the single-key shortcuts. They are inert in normal use.
        if (const QString section = qEnvironmentVariable("OMARCHY_LOOK_SECTION"); !section.isEmpty())
            QQmlProperty::write(engine.rootObjects().constFirst(), "section", section.toInt());
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_CONFIRM")) {
            if (auto *view = engine.rootObjects().constFirst()->findChild<QObject *>("installedView"))
                QMetaObject::invokeMethod(view, "showConfirmDialog");
        }
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_DEPENDENCIES"))
            installer.showDependencyPreview();
        // About and the shortcut overlay can't be reached through --keys
        // while a search field owns the single-key shortcuts.
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_ABOUT"))
            if (auto *dialog = engine.rootObjects().constFirst()->findChild<QObject *>("aboutDialog"))
                QMetaObject::invokeMethod(dialog, "open");
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_HELP"))
            if (auto *overlay = engine.rootObjects().constFirst()->findChild<QObject *>("help"))
                QMetaObject::invokeMethod(overlay, "open");
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_PTS_COPY"))
            if (auto *dialog = engine.rootObjects().constFirst()->findChild<QObject *>("ptsCopyDialog"))
                QMetaObject::invokeMethod(dialog, "open");
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_PTS_SWITCH"))
            if (auto *dialog = engine.rootObjects().constFirst()->findChild<QObject *>("ptsSwitchDialog"))
                QMetaObject::invokeMethod(dialog, "open");
        // Details pane previews: the image is a local fixture path, never a
        // network fetch, so screenshots work offline and touch no user data.
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_DETAILS")) {
            addonDetails.showPreview(qEnvironmentVariable("MMOAM_LOOK_DETAILS_IMAGE"));
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
            QString section = qEnvironmentVariable("OMARCHY_LOOK_SECTION");
            if (section.isEmpty()) section = qEnvironmentVariable("OMARCHY_LOOK_VIEW");
            const char *paneName = section.toInt() == 1 ? "installedDetailsPane" : "browseDetailsPane";
            if (QQuickItem *pane = findItem(window->contentItem(), QString::fromLatin1(paneName))) {
                if (qEnvironmentVariableIsSet("OMARCHY_LOOK_CHANGELOG")) {
                    QMetaObject::invokeMethod(pane, "expandChangelog");
                    QMetaObject::invokeMethod(pane, "scrollToChangelog");
                }
                if (qEnvironmentVariableIsSet("OMARCHY_LOOK_SCROLL"))
                    QMetaObject::invokeMethod(pane, "scrollToDescription");
            }
        }
        if (const QString section = qEnvironmentVariable("OMARCHY_LOOK_VIEW"); !section.isEmpty())
            QQmlProperty::write(engine.rootObjects().constFirst(), "section", section.toInt());
        if (qEnvironmentVariableIsSet("OMARCHY_LOOK_REBIND"))
            if (auto *view = engine.rootObjects().constFirst()->findChild<QObject *>("keyBindingsSection")) {
                QMetaObject::invokeMethod(view, "startCapturePreview");
                if (qEnvironmentVariableIsSet("OMARCHY_LOOK_CONFLICT"))
                    view->setProperty("conflictPreviewRequest", true);
            }
        if (auto *view = engine.rootObjects().constFirst()->findChild<QObject *>("installedView")) {
            if (qEnvironmentVariableIsSet("OMARCHY_LOOK_BLOCK"))
                view->setProperty("removalRequest", QStringLiteral("LibFoo"));
            if (qEnvironmentVariableIsSet("OMARCHY_LOOK_ORPHANS"))
                view->setProperty("orphanPreviewRequest", true);
        }
        if (auto *view = engine.rootObjects().constFirst()->findChild<QObject *>("backupsView")) {
            if (qEnvironmentVariableIsSet("OMARCHY_LOOK_RESTORE"))
                QMetaObject::invokeMethod(view, "showRestoreDialog");
            if (qEnvironmentVariableIsSet("OMARCHY_LOOK_DELETE"))
                QMetaObject::invokeMethod(view, "showDeleteDialog");
        }
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
                window->grabWindow().save(shot);
            }
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
