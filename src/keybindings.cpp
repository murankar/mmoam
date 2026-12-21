#include "keybindings.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QSaveFile>

namespace {

struct ActionDef {
    const char *id;
    const char *sequence;
    const char *scope; // global / browse / installed / backups
};

// Every rebindable action in the app. A scope is what makes two actions with
// the same default key (Space in Browse and Installed) legal: a conflict is
// only a conflict inside the same view, or against a global action.
const ActionDef kActions[] = {
    {"quit", "Q", "global"},
    {"shortcuts", "?", "global"},
    {"settings", "Ctrl+,", "global"},
    {"about", "A", "global"},
    {"goBrowse", "1", "global"},
    {"goInstalled", "2", "global"},
    {"goBackups", "3", "global"},
    {"goSettings", "4", "global"},
    {"goAbout", "5", "global"},
    {"goHelp", "6", "global"},
    {"goTtc", "7", "global"},
    {"backToSidebar", "Escape", "global"},
    {"focusContent", "Ctrl+Right", "global"},
    {"toggleSelection", "Space", "browse"},
    {"installSelected", "Return", "browse"},
    {"refreshBrowse", "Ctrl+R", "browse"},
    {"toggleUpdates", "Space", "installed"},
    {"updateAll", "Return", "installed"},
    {"updateSelected", "U", "installed"},
    {"removeSelected", "Delete", "installed"},
    {"refreshInstalled", "Ctrl+R", "installed"},
    {"backUpNow", "B", "backups"},
    {"refreshBackups", "R", "backups"},
    {"toggleDetails", "D", "global"},
};

const ActionDef *findAction(const QString &id) {
    for (const ActionDef &action : kActions)
        if (id == QLatin1String(action.id))
            return &action;
    return nullptr;
}

QByteArray contentOf(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QString defaultConfigDir() {
    const QString fromEnv = qEnvironmentVariable("MMOAM_CONFIG_DIR");
    return fromEnv.isEmpty() ? QDir::homePath() + "/.config/mmoam" : fromEnv;
}

// A parsed key is valid when it is exactly one complete key sequence. Qt turns
// partial input such as "Ctrl" into an empty sequence, which we refuse.
QKeySequence parse(const QString &text) {
    const QString trimmed = text.trimmed();
    const QString lower = trimmed.toLower();
    // Qt happily parses "Ctrl" as the Control key itself; that is not a combo.
    if (lower == QLatin1String("ctrl") || lower == QLatin1String("control")
        || lower == QLatin1String("alt") || lower == QLatin1String("shift")
        || lower == QLatin1String("meta"))
        return QKeySequence();
    const QKeySequence sequence = QKeySequence::fromString(trimmed);
    if (sequence.count() != 1 || sequence.isEmpty())
        return QKeySequence();
    return sequence;
}

} // namespace

KeyBindings::KeyBindings(const QString &configDir, QObject *parent)
    : QObject(parent),
      m_configDir(QDir::cleanPath(configDir.isEmpty() ? defaultConfigDir() : configDir)) {
    load();
    rebuild();
}

QString KeyBindings::settingsPath() const {
    return m_configDir + "/settings.json";
}

QString KeyBindings::defaultFor(const QString &id) const {
    const ActionDef *action = findAction(id);
    return action ? QString::fromLatin1(action->sequence) : QString();
}

QString KeyBindings::sequenceFor(const QString &id) const {
    return m_sequences.value(id, defaultFor(id)).toString();
}

// Names are written as literals on purpose: the catalog test reads tr("...")
// directly from the sources, so every translated name has a catalog entry.
QString KeyBindings::nameFor(const QString &id) const {
    if (id == QLatin1String("quit")) return tr("Quit");
    if (id == QLatin1String("shortcuts")) return tr("Shortcuts overlay");
    if (id == QLatin1String("settings")) return tr("Open Settings");
    if (id == QLatin1String("about")) return tr("About this app");
    if (id == QLatin1String("goBrowse")) return tr("Go to Browse");
    if (id == QLatin1String("goInstalled")) return tr("Go to Installed");
    if (id == QLatin1String("goBackups")) return tr("Go to Backups");
    if (id == QLatin1String("goSettings")) return tr("Go to Settings");
    if (id == QLatin1String("goAbout")) return tr("Go to About");
    if (id == QLatin1String("goHelp")) return tr("Go to Help");
    if (id == QLatin1String("goTtc")) return tr("Go to Lookup");
    if (id == QLatin1String("backToSidebar")) return tr("Back to sidebar");
    if (id == QLatin1String("focusContent")) return tr("Focus content");
    if (id == QLatin1String("toggleSelection")) return tr("Toggle selection");
    if (id == QLatin1String("installSelected")) return tr("Install selected");
    if (id == QLatin1String("refreshBrowse")) return tr("Refresh the catalog");
    if (id == QLatin1String("toggleUpdates")) return tr("Toggle updates filter");
    if (id == QLatin1String("updateAll")) return tr("Update all");
    if (id == QLatin1String("updateSelected")) return tr("Update the selected add-on");
    if (id == QLatin1String("removeSelected")) return tr("Remove the selected add-on");
    if (id == QLatin1String("refreshInstalled")) return tr("Rescan installed add-ons");
    if (id == QLatin1String("backUpNow")) return tr("Back up SavedVariables");
    if (id == QLatin1String("refreshBackups")) return tr("Refresh backups");
    if (id == QLatin1String("toggleDetails")) return tr("Show add-on details");
    return id;
}

QString KeyBindings::scopeFor(const QString &scope) const {
    if (scope == QLatin1String("global")) return tr("Global");
    if (scope == QLatin1String("browse")) return tr("Browse");
    if (scope == QLatin1String("installed")) return tr("Installed");
    if (scope == QLatin1String("backups")) return tr("Backups");
    return scope;
}

QVariantMap KeyBindings::setBinding(const QString &id, const QString &sequence) {
    QVariantMap result;
    const ActionDef *action = findAction(id);
    if (!action) {
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("message"), tr("Unknown action."));
        return result;
    }
    const QKeySequence candidate = parse(sequence);
    if (candidate.isEmpty()) {
        result.insert(QStringLiteral("ok"), false);
        result.insert(QStringLiteral("message"), tr("Enter a valid key combination."));
        return result;
    }
    for (const ActionDef &other : kActions) {
        if (other.id == action->id)
            continue;
        const QString theirs = m_overrides.value(QLatin1String(other.id), QLatin1String(other.sequence));
        if (parse(theirs) != candidate)
            continue;
        const bool sameScope = QLatin1String(other.scope) == QLatin1String(action->scope);
        const bool eitherGlobal = QLatin1String(other.scope) == QLatin1String("global")
                                  || QLatin1String(action->scope) == QLatin1String("global");
        if (sameScope || eitherGlobal) {
            result.insert(QStringLiteral("ok"), false);
            result.insert(QStringLiteral("message"),
                          tr("%1 is already used by %2.").arg(sequence.trimmed(), nameFor(QLatin1String(other.id))));
            return result;
        }
    }
    m_overrides.insert(id, candidate.toString(QKeySequence::PortableText));
    rebuild();
    save();
    result.insert(QStringLiteral("ok"), true);
    result.insert(QStringLiteral("message"), QString());
    return result;
}

bool KeyBindings::resetBinding(const QString &id) {
    if (!findAction(id) || !m_overrides.contains(id))
        return false;
    m_overrides.remove(id);
    rebuild();
    save();
    return true;
}

void KeyBindings::resetAll() {
    if (m_overrides.isEmpty())
        return;
    m_overrides.clear();
    rebuild();
    save();
}

void KeyBindings::load() {
    const QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    const QJsonObject bindings = settings.value(QStringLiteral("keyBindings")).toObject();
    for (auto it = bindings.begin(); it != bindings.end(); ++it) {
        const QString id = it.key();
        const QString sequence = it.value().toString();
        if (!findAction(id) || parse(sequence).isEmpty())
            continue;
        // A persisted file is trusted; a conflicting entry would make both
        // shortcuts ambiguous, so keep only the first one in table order.
        const QKeySequence candidate = parse(sequence);
        bool clash = false;
        for (const ActionDef &action : kActions) {
            if (action.id == id)
                break;
            const QString previous = m_overrides.value(QLatin1String(action.id), QLatin1String(action.sequence));
            if (parse(previous) == candidate) {
                clash = true;
                break;
            }
        }
        if (!clash)
            m_overrides.insert(id, candidate.toString(QKeySequence::PortableText));
    }
}

void KeyBindings::save() {
    QJsonObject settings = QJsonDocument::fromJson(contentOf(settingsPath())).object();
    QJsonObject bindings;
    for (auto it = m_overrides.begin(); it != m_overrides.end(); ++it)
        bindings.insert(it.key(), it.value());
    settings.insert(QStringLiteral("keyBindings"), bindings);

    QDir().mkpath(m_configDir);
    QSaveFile file(settingsPath());
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(QJsonDocument(settings).toJson(QJsonDocument::Indented)) >= 0)
        file.commit();
}

void KeyBindings::rebuild() {
    QVariantMap sequences;
    QVariantList bindings;
    for (const ActionDef &action : kActions) {
        const QString id = QLatin1String(action.id);
        const QString current = m_overrides.value(id, QLatin1String(action.sequence));
        sequences.insert(id, current);
        QVariantMap binding;
        binding.insert(QStringLiteral("id"), id);
        binding.insert(QStringLiteral("name"), nameFor(id));
        binding.insert(QStringLiteral("sequence"), current);
        binding.insert(QStringLiteral("defaultSequence"), QLatin1String(action.sequence));
        binding.insert(QStringLiteral("scope"), scopeFor(QLatin1String(action.scope)));
        bindings << binding;
    }
    m_sequences = sequences;
    m_bindings = bindings;
    emit changed();
}

void KeyBindings::retranslate() {
    rebuild();
}
