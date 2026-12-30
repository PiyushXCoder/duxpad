// Limits that keep hostile or odd input from freezing the shell this runs in.
#pragma once
#include "model.h"
#include <QTextDocument>

namespace dux {

constexpr qint64 MaxFile = 64 * 1024 * 1024;
constexpr int MaxParagraph = 30000; // Qt's text layout is quadratic in this; about half a second

// A regular file (not a pipe or device) of sane size.
bool isPlainFile(const QString &path);
// A raster image that is safe to decode. SVG is left out: a tiny one can take forever to draw.
bool isSafeImage(const QString &path);
// "" when the text can be edited, "heavy" when showing it would freeze, "altered" when saving would change it.
QString trouble(const QString &text, bool plain);
bool tooHeavy(const Blocks &blocks, int limit = MaxParagraph);
bool longLine(const QString &text, int limit = MaxParagraph);
bool tooHeavyHtml(const QString &html);

// Reads HTML without opening the files or addresses it names.
class ClosedDocument : public QTextDocument
{
protected:
    QVariant loadResource(int, const QUrl &) override { return QByteArray(); }
};

}
