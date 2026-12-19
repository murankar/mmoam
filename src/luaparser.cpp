#include "luaparser.h"

void LuaParser::skipSpace() {
    while (m_pos < m_data.size()) {
        const char c = m_data.at(m_pos);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++m_pos;
            continue;
        }
        if (c == '-' && m_pos + 1 < m_data.size() && m_data.at(m_pos + 1) == '-') {
            m_pos += 2;
            while (m_pos < m_data.size() && m_data.at(m_pos) != '\n')
                ++m_pos;
            continue;
        }
        break;
    }
}

char LuaParser::peek() {
    skipSpace();
    return m_pos < m_data.size() ? m_data.at(m_pos) : '\0';
}

bool LuaParser::consume(char c) {
    skipSpace();
    if (m_pos < m_data.size() && m_data.at(m_pos) == c) {
        ++m_pos;
        return true;
    }
    return false;
}

bool LuaParser::expect(char c) {
    return consume(c);
}

bool LuaParser::parseString(QString *out) {
    skipSpace();
    if (m_pos >= m_data.size() || m_data.at(m_pos) != '"')
        return false;
    ++m_pos;
    QByteArray raw;
    while (m_pos < m_data.size()) {
        const char c = m_data.at(m_pos);
        if (c == '"') {
            ++m_pos;
            *out = QString::fromUtf8(raw);
            return true;
        }
        if (c != '\\') {
            raw.append(c);
            ++m_pos;
            continue;
        }
        ++m_pos;
        if (m_pos >= m_data.size())
            return false;
        const char escaped = m_data.at(m_pos++);
        switch (escaped) {
        case 'n': raw.append('\n'); break;
        case 'r': raw.append('\r'); break;
        case 't': raw.append('\t'); break;
        case 'b': raw.append('\b'); break;
        case 'f': raw.append('\f'); break;
        case '\\': raw.append('\\'); break;
        case '"': raw.append('"'); break;
        case '\'': raw.append('\''); break;
        case '/': raw.append('/'); break;
        case 'x': {
            int value = 0;
            int digits = 0;
            while (digits < 2 && m_pos < m_data.size()) {
                const char h = m_data.at(m_pos);
                int digit = -1;
                if (h >= '0' && h <= '9') digit = h - '0';
                else if (h >= 'a' && h <= 'f') digit = h - 'a' + 10;
                else if (h >= 'A' && h <= 'F') digit = h - 'A' + 10;
                if (digit < 0)
                    break;
                value = value * 16 + digit;
                ++digits;
                ++m_pos;
            }
            if (digits == 0)
                return false;
            raw.append(static_cast<char>(value));
            break;
        }
        case 'z':
            skipSpace();
            break;
        default:
            if (escaped >= '0' && escaped <= '9') {
                int value = escaped - '0';
                int digits = 1;
                while (digits < 3 && m_pos < m_data.size()) {
                    const char d = m_data.at(m_pos);
                    if (d < '0' || d > '9')
                        break;
                    value = value * 10 + (d - '0');
                    ++digits;
                    ++m_pos;
                }
                raw.append(QString(QChar(static_cast<ushort>(value))).toUtf8());
            } else {
                raw.append(escaped);
            }
            break;
        }
    }
    return false;
}

bool LuaParser::parseNumber(double *out) {
    skipSpace();
    const qsizetype start = m_pos;
    if (m_pos < m_data.size() && (m_data.at(m_pos) == '-' || m_data.at(m_pos) == '+'))
        ++m_pos;
    bool digits = false;
    while (m_pos < m_data.size() && m_data.at(m_pos) >= '0' && m_data.at(m_pos) <= '9') {
        ++m_pos;
        digits = true;
    }
    if (m_pos < m_data.size() && m_data.at(m_pos) == '.') {
        ++m_pos;
        while (m_pos < m_data.size() && m_data.at(m_pos) >= '0' && m_data.at(m_pos) <= '9') {
            ++m_pos;
            digits = true;
        }
    }
    if (!digits) {
        m_pos = start;
        return false;
    }
    if (m_pos < m_data.size() && (m_data.at(m_pos) == 'e' || m_data.at(m_pos) == 'E')) {
        const qsizetype expStart = m_pos;
        ++m_pos;
        if (m_pos < m_data.size() && (m_data.at(m_pos) == '-' || m_data.at(m_pos) == '+'))
            ++m_pos;
        bool expDigits = false;
        while (m_pos < m_data.size() && m_data.at(m_pos) >= '0' && m_data.at(m_pos) <= '9') {
            ++m_pos;
            expDigits = true;
        }
        if (!expDigits)
            m_pos = expStart;
    }
    const QString text = QString::fromLatin1(m_data.constData() + start, static_cast<qsizetype>(m_pos - start));
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (!ok)
        return false;
    // Reject a number glued to an identifier so malformed input is not
    // silently split into a number followed by junk.
    if (m_pos < m_data.size()) {
        const char next = m_data.at(m_pos);
        if ((next >= 'A' && next <= 'Z') || (next >= 'a' && next <= 'z') || next == '_')
            return false;
    }
    *out = value;
    return true;
}

bool LuaParser::parseIdentifier(QString *out) {
    skipSpace();
    if (m_pos >= m_data.size())
        return false;
    const char first = m_data.at(m_pos);
    if (!((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z') || first == '_'))
        return false;
    const qsizetype start = m_pos;
    while (m_pos < m_data.size()) {
        const char c = m_data.at(m_pos);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')
            ++m_pos;
        else
            break;
    }
    *out = QString::fromLatin1(m_data.constData() + start, static_cast<qsizetype>(m_pos - start));
    return true;
}

bool LuaParser::parseKey(QString *stringKey, qint64 *numberKey, bool *isString) {
    skipSpace();
    if (m_pos >= m_data.size())
        return false;
    if (m_data.at(m_pos) == '[') {
        ++m_pos;
        skipSpace();
        if (m_pos >= m_data.size())
            return false;
        if (m_data.at(m_pos) == '"') {
            if (!parseString(stringKey))
                return false;
            *isString = true;
        } else {
            double value = 0;
            if (!parseNumber(&value))
                return false;
            *numberKey = static_cast<qint64>(value);
            *isString = false;
        }
        return expect(']');
    }
    if (!parseIdentifier(stringKey))
        return false;
    *isString = true;
    return true;
}

bool LuaParser::skipLiteral() {
    QString word;
    if (!parseIdentifier(&word))
        return false;
    return word == QLatin1String("true") || word == QLatin1String("false")
        || word == QLatin1String("nil");
}

bool LuaParser::skipValue(int depth) {
    if (depth > 64)
        return false;
    skipSpace();
    if (m_pos >= m_data.size())
        return false;
    const char c = m_data.at(m_pos);
    if (c == '"') {
        QString ignored;
        return parseString(&ignored);
    }
    if (c == '{')
        return skipTable(depth);
    if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.') {
        double ignored = 0;
        return parseNumber(&ignored);
    }
    return skipLiteral();
}

bool LuaParser::skipTable(int depth) {
    if (!expect('{'))
        return false;
    while (true) {
        const char c = peek();
        if (c == '\0')
            return false;
        if (c == '}') {
            ++m_pos;
            return true;
        }
        QString stringKey;
        qint64 numberKey = 0;
        bool isString = false;
        if (!parseKey(&stringKey, &numberKey, &isString) || !expect('=') || !skipValue(depth + 1))
            return false;
        skipSpace();
        if (consume(','))
            continue;
        if (peek() == '}') {
            ++m_pos;
            return true;
        }
        return false;
    }
}

bool LuaParser::parseValue(LuaValue *out, int depth) {
    if (depth > 64)
        return false;
    skipSpace();
    if (m_pos >= m_data.size())
        return false;
    const char c = m_data.at(m_pos);
    if (c == '"') {
        QString text;
        if (!parseString(&text))
            return false;
        out->type = LuaValue::Type::String;
        out->string = std::move(text);
        return true;
    }
    if (c == '{')
        return parseTable(out, depth);
    if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.') {
        double number = 0;
        if (!parseNumber(&number))
            return false;
        out->type = LuaValue::Type::Number;
        out->number = number;
        return true;
    }
    QString word;
    if (!parseIdentifier(&word))
        return false;
    if (word == QLatin1String("true") || word == QLatin1String("false")) {
        out->type = LuaValue::Type::Boolean;
        out->boolean = word == QLatin1String("true");
        return true;
    }
    if (word == QLatin1String("nil")) {
        out->type = LuaValue::Type::Nil;
        return true;
    }
    return false;
}

bool LuaParser::parseTable(LuaValue *out, int depth) {
    if (depth > 64)
        return false;
    if (!expect('{'))
        return false;
    out->type = LuaValue::Type::Table;
    out->table.clear();
    qint64 sequence = 1;
    while (true) {
        const char c = peek();
        if (c == '\0')
            return false;
        if (c == '}') {
            ++m_pos;
            return true;
        }

        QString key;
        bool keyed = false;
        if (c == '[') {
            QString stringKey;
            qint64 numberKey = 0;
            bool isString = false;
            if (!parseKey(&stringKey, &numberKey, &isString) || !expect('='))
                return false;
            key = isString ? stringKey : QString::number(numberKey);
            keyed = true;
        } else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') {
            // A bare identifier is a key only when '=' follows; otherwise it
            // begins a positional value such as true/false/nil.
            const qsizetype saved = m_pos;
            QString identifier;
            parseIdentifier(&identifier);
            skipSpace();
            if (m_pos < m_data.size() && m_data.at(m_pos) == '=') {
                ++m_pos;
                key = identifier;
                keyed = true;
            } else {
                m_pos = saved;
            }
        }

        LuaValue value;
        if (!parseValue(&value, depth + 1))
            return false;
        if (!keyed) {
            key = QString::number(sequence++);
        }
        out->table.insert(key, std::move(value));

        skipSpace();
        if (m_pos < m_data.size() && (m_data.at(m_pos) == ',' || m_data.at(m_pos) == ';')) {
            ++m_pos;
            continue;
        }
        if (peek() == '}') {
            ++m_pos;
            return true;
        }
        return false;
    }
}
