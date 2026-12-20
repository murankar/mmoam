#include "appfont.h"

#include <QFont>
#include <QGuiApplication>

namespace appfont {

void apply(const QString &family, int size, const QString &unit) {
    // Capture the startup font once so clearing the override restores the
    // real defaults instead of the previously applied override.
    static const QFont defaults = QGuiApplication::font();
    QFont font = defaults;
    if (!family.isEmpty())
        font.setFamily(family);
    if (size > 0) {
        if (unit == QLatin1String("px"))
            font.setPixelSize(size);
        else
            font.setPointSizeF(size);
    }
    QGuiApplication::setFont(font);
}

} // namespace appfont
