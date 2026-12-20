#pragma once

#include <QFont>
#include <QString>

// Applies the user's font override to QGuiApplication. Empty family, size 0
// and the "pt" unit all mean the app default.
namespace appfont {
// The font the app uses for the given choices, without applying it.
QFont resolve(const QString &family, int size, const QString &unit);
void apply(const QString &family, int size, const QString &unit);

// The font the app actually uses right now: the system default with the
// user's family/size/unit override applied on top. QML binds the window's
// font to this, because QGuiApplication::setFont() alone does not refresh
// the already-created items (their inherited font binding is resolved once).
QFont effective();

// The size of the unmodified system font, in the unit the user picked. This
// is what the Font size spinner starts on, so it never shows a word.
int defaultSize(const QString &unit);
} // namespace appfont
