#include "bbcode.h"

#include <algorithm>
#include <QRegularExpression>
#include <QStringList>
#include <QVector>

namespace bbcode {
namespace {

struct UrlMark {
    qsizetype position = 0;
    QString url;
};

// Only real BBCode-looking brackets are tags: [1] and [2026] stay as text,
// while [B], [url=...] and even an unknown [foo] are recognized and removed.
const QRegularExpression &tagPattern() {
    static const QRegularExpression pattern(QStringLiteral("\\[(/?)([A-Za-z][A-Za-z0-9_]*|[*])(=[^\\]\\[]*)?\\]"));
    return pattern;
}

// An opening bracket at the very end that never became a tag is malformed
// input, not a genuine bracket; drop it instead of showing "[B" forever.
const QRegularExpression &malformedTailPattern() {
    static const QRegularExpression pattern(QStringLiteral("\\[/?[A-Za-z][A-Za-z0-9_]*[^\\]\\[]*$"));
    return pattern;
}

class Converter {
public:
    explicit Converter(const QString &source) {
        m_input = source;
        m_input.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        m_input.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    }

    QString run() {
        int cursor = 0;
        for (auto it = tagPattern().globalMatch(m_input); it.hasNext();) {
            const QRegularExpressionMatch match = it.next();
            append(m_input.mid(cursor, match.capturedStart() - cursor));
            applyTag(match.captured(1) == QStringLiteral("/"), match.captured(2).toUpper(),
                     match.captured(3).mid(1));
            cursor = match.capturedEnd();
        }
        // While inside [IMG] everything, including nested tags, is discarded.
        append(m_input.mid(cursor));
        QString result = m_out;
        result.replace(QRegularExpression(QStringLiteral("\n{3,}")), QStringLiteral("\n\n"));
        return result.trimmed();
    }

private:
    QString indent() const {
        const int list = m_listDepth > 0 ? m_listDepth - 1 : 0;
        return QString((list + m_indentDepth) * 2, QLatin1Char(' '));
    }

    void append(const QString &text) {
        QString cleaned = text;
        cleaned.remove(malformedTailPattern());
        if (!m_images.isEmpty()) {
            // Content inside an image tag is a URL, never display text.
            return;
        }
        if (cleaned.isEmpty())
            return;
        const QStringList lines = cleaned.split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            if (i > 0) {
                m_out += QLatin1Char('\n');
                m_atLineStart = true;
            }
            if (lines.at(i).isEmpty())
                continue;
            if (m_atLineStart) {
                m_out += indent();
                m_atLineStart = false;
            }
            m_out += lines.at(i);
        }
    }

    void newLine() {
        if (!m_out.isEmpty() && !m_out.endsWith(QLatin1Char('\n'))) {
            m_out += QLatin1Char('\n');
            m_atLineStart = true;
        }
    }

    void applyTag(bool closing, const QString &name, const QString &parameter) {
        if (!m_images.isEmpty()) {
            if (name == QStringLiteral("IMG")) {
                if (closing) {
                    // The mark was taken before the tag, so truncate back to it.
                    m_out.truncate(m_images.takeLast());
                    m_atLineStart = m_out.isEmpty() || m_out.endsWith(QLatin1Char('\n'));
                } else {
                    m_images << m_out.size();
                }
            }
            return;
        }
        if (name == QStringLiteral("IMG")) {
            m_images << m_out.size();
            return;
        }
        if (name == QStringLiteral("URL")) {
            if (closing) {
                if (!m_urls.isEmpty()) {
                    const UrlMark mark = m_urls.takeLast();
                    const QString text = m_out.mid(mark.position).trimmed();
                    if (!mark.url.isEmpty()) {
                        if (text.isEmpty())
                            append(mark.url);
                        else if (!text.contains(mark.url, Qt::CaseInsensitive))
                            append(QStringLiteral(" (") + mark.url + QStringLiteral(")"));
                    }
                }
            } else {
                m_urls.append({m_out.size(), parameter.trimmed()});
            }
            return;
        }
        if (name == QStringLiteral("*")) {
            if (!closing) {
                newLine();
                append(QStringLiteral("• "));
            }
            return;
        }
        if (name == QStringLiteral("LIST")) {
            if (closing) {
                m_listDepth = std::max(0, m_listDepth - 1);
                newLine();
            } else {
                newLine();
                ++m_listDepth;
            }
            return;
        }
        if (name == QStringLiteral("QUOTE") || name == QStringLiteral("CODE")
            || name == QStringLiteral("HIGHLIGHT") || name == QStringLiteral("INDENT")) {
            if (closing) {
                m_indentDepth = std::max(0, m_indentDepth - 1);
                newLine();
            } else {
                newLine();
                ++m_indentDepth;
            }
            return;
        }
        if (name == QStringLiteral("CENTER") || name == QStringLiteral("HEADER")) {
            // A block break; the tags themselves carry no text.
            newLine();
            return;
        }
        // B, I, U, S, COLOR, SIZE, FONT and unknown tags: keep the text only.
    }

    QString m_input;
    QString m_out;
    QVector<UrlMark> m_urls;
    QVector<qsizetype> m_images;
    int m_listDepth = 0;
    int m_indentDepth = 0;
    bool m_atLineStart = true;
};

} // namespace

QString toPlainText(const QString &input) {
    return Converter(input).run();
}

} // namespace bbcode
