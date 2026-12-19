#pragma once

#include <QString>

// ESOUI descriptions and changelogs are BBCode. Convert them to safe plain
// text: QML shows the result with Text.PlainText, so no tag content can ever
// become markup. Paragraph breaks and indentation are kept where they carry
// meaning; formatting, images and unknown tags are dropped.
namespace bbcode {

QString toPlainText(const QString &input);

} // namespace bbcode
