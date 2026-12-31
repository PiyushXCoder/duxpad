// Converts between the note model and a QTextDocument.
#pragma once
#include "model.h"
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QTextTable>

namespace dux {

enum Prop {
    P_Quote = QTextFormat::UserProperty + 100, // block and table: quote depth
    P_CodeId,   // block: lines with the same id form one code block
    P_Lang,     // block: code language
    P_Divider,  // block
    P_CodeSpan, // char
    P_Mark,     // char
    P_Color,    // char: "#rrggbb"
    P_Raw,      // char: literal HTML
    P_Soft,     // char: a line break in the source that shows as a space
    P_Src,      // image: original address when a placeholder is shown
    P_ImageId,  // image: unique, so equal neighbours stay separate (Qt Quick draws one image per fragment)
};

int newCodeId();
// Folder that relative image addresses are looked up in; set before inserting anything.
QString &imageFolder();
int &imagePixels(); // widest an image can be on screen, in real pixels
QString imagePath(const QString &src); // "" unless it is a file on this machine
bool isCode(const QTextBlock &b);
bool isDivider(const QTextBlock &b);
int quoteOf(const QTextBlock &b);
int levelOf(const QTextBlock &b); // list depth, for items and their continuations

QTextBlockFormat blockFormat(const Block &b);
QColor &tableLine(); // border colour, from the theme
QTextTableFormat tableFormat(int quote);
QTextListFormat listFormat(bool ordered, int level, int start = 1);
QTextCharFormat charFormat(const Span &s);
Span spanOf(const QString &text, const QTextCharFormat &f);
bool isRemote(const QString &src);

void insertSpans(QTextCursor &c, const Spans &spans);
// Writes blocks at the cursor. With reuse, the first one takes over the (empty) current block.
void insertBlocks(QTextCursor &c, const Blocks &blocks, bool reuse);
Blocks fromDocument(const QTextDocument *doc);

}
