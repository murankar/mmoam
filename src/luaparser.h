#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

// Generic value tree produced by LuaParser::parseValue. It covers only the
// data literal subset TTC's generated Lua files use: tables, numbers, strings,
// booleans and nil. Tables are keyed by their Lua key converted to a string;
// numeric keys keep their decimal spelling (e.g. "0", "52").
struct LuaValue {
    enum class Type { Nil, Boolean, Number, String, Table };

    Type type = Type::Nil;
    bool boolean = false;
    double number = 0;
    QString string;
    QHash<QString, LuaValue> table;

    bool isNil() const { return type == Type::Nil; }
    bool isBoolean() const { return type == Type::Boolean; }
    bool isNumber() const { return type == Type::Number; }
    bool isString() const { return type == Type::String; }
    bool isTable() const { return type == Type::Table; }

    double toNumber(double fallback = 0) const { return type == Type::Number ? number : fallback; }
    qint64 toInteger(qint64 fallback = 0) const
    {
        return type == Type::Number ? static_cast<qint64>(number) : fallback;
    }
    QString toString(const QString &fallback = {}) const
    {
        return type == Type::String ? string : fallback;
    }

    const LuaValue *find(const QString &key) const
    {
        if (type != Type::Table)
            return nullptr;
        const auto it = table.constFind(key);
        return it == table.cend() ? nullptr : &it.value();
    }
    bool contains(const QString &key) const { return find(key) != nullptr; }
};

// A small tolerant reader for the generated Lua tables. It only understands
// keys, strings, numbers, booleans, nil and nested { ... } tables; generated
// files use nothing else. Every read is bounds-checked so truncated or corrupt
// files fail cleanly instead of reading past the buffer.
//
// The token-level methods let large tables be filled directly into compact
// structures (PriceSearch), while parseValue()/parseTable() build a generic
// LuaValue tree for smaller files (TraderSearch SavedVariables and TTC add-on
// data files).
class LuaParser {
public:
    explicit LuaParser(const QByteArray &data) : m_data(data) {}

    void setPos(qsizetype pos) { m_pos = pos; }
    qsizetype pos() const { return m_pos; }

    void skipSpace();
    char peek();
    bool consume(char c);
    bool expect(char c);

    bool parseString(QString *out);
    bool parseNumber(double *out);
    bool parseIdentifier(QString *out);

    // Reads a table key: ["quoted"], [number] or a bare identifier. The caller
    // consumes the following '='.
    bool parseKey(QString *stringKey, qint64 *numberKey, bool *isString);

    bool skipLiteral();
    bool skipValue(int depth);
    bool skipTable(int depth);

    // Generic tree readers. parseValue() accepts a string, number, boolean,
    // nil or table; parseTable() expects the opening '{' to be next.
    bool parseValue(LuaValue *out, int depth = 0);
    bool parseTable(LuaValue *out, int depth = 0);

private:
    const QByteArray &m_data;
    qsizetype m_pos = 0;
};
