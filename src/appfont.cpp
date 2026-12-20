#include "appfont.h"

#include <QFont>
#include <QGuiApplication>
#include <QScreen>
#include <QtMath>

namespace appfont {
namespace {

// The font the app started with: the system font before any override. It is
// captured once so clearing the override restores the real defaults instead
// of the previously applied override.
const QFont &systemFont() {
    static const QFont defaults = QGuiApplication::font();
    return defaults;
}

} // namespace

QFont resolve(const QString &family, int size, const QString &unit) {
    QFont font = systemFont();
    if (!family.isEmpty())
        font.setFamily(family);
    if (size > 0) {
        if (unit == QLatin1String("px"))
            font.setPixelSize(size);
        else
            font.setPointSizeF(size);
    }
    return font;
}

void apply(const QString &family, int size, const QString &unit) {
    QGuiApplication::setFont(resolve(family, size, unit));
}

QFont effective() {
    return QGuiApplication::font();
}

int defaultSize(const QString &unit) {
    const QFont font = systemFont();
    if (unit == QLatin1String("px")) {
        // A point-size system font has no pixel size yet; convert it so the
        // spinner can show a number in the unit the user picked.
        if (font.pixelSize() > 0)
            return font.pixelSize();
        const qreal ratio = QGuiApplication::primaryScreen() ? QGuiApplication::primaryScreen()->devicePixelRatio() : 1.0;
        return qRound(font.pointSizeF() * ratio);
    }
    if (font.pointSizeF() > 0.0)
        return qRound(font.pointSizeF());
    return font.pixelSize();
}

} // namespace appfont
