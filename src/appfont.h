#pragma once

#include <QString>

// Applies the user's font override to QGuiApplication. Empty family, size 0
// and the "pt" unit all mean the app default.
namespace appfont {
void apply(const QString &family, int size, const QString &unit);
}
