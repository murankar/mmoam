#pragma once

#include <QHash>
#include <QKeySequence>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// One registry for every rebindable action. The C++ table is the single source
// of truth for ids, defaults and scopes; QML binds each Shortcut's sequence to
// `sequences` so a change takes effect without a restart. Overrides are saved
// as strings under "keyBindings" in the same settings.json Backend writes.
class KeyBindings : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList bindings READ bindings NOTIFY changed)
    Q_PROPERTY(QVariantMap sequences READ sequences NOTIFY changed)

public:
    explicit KeyBindings(const QString &configDir = {}, QObject *parent = nullptr);

    QVariantList bindings() const { return m_bindings; }
    QVariantMap sequences() const { return m_sequences; }

    Q_INVOKABLE QString sequenceFor(const QString &id) const;
    Q_INVOKABLE QString defaultFor(const QString &id) const;
    // Returns { ok: bool, message: string }; nothing is saved on a conflict or
    // an empty/invalid sequence.
    Q_INVOKABLE QVariantMap setBinding(const QString &id, const QString &sequence);
    Q_INVOKABLE bool resetBinding(const QString &id);
    Q_INVOKABLE void resetAll();

    // Names and scope labels are translated here so a language switch updates
    // both the Settings list and the Help table.
    void retranslate();

signals:
    void changed();

private:
    void load();
    void save();
    void rebuild();
    QString nameFor(const QString &id) const;
    QString scopeFor(const QString &scope) const;
    QString settingsPath() const;

    QString m_configDir;
    QHash<QString, QString> m_overrides;
    QVariantList m_bindings;
    QVariantMap m_sequences;
};
