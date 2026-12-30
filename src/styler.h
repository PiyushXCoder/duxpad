// Theme colours and fonts for note content. Purely visual: never stored, never in the undo history.
#pragma once
#include <QColor>
#include <QSyntaxHighlighter>

namespace dux {

struct Look {
    QColor text = Qt::black, link = Qt::blue, dim = Qt::gray, codeText = Qt::black, codeBg = QColor(128, 128, 128, 40), mark = QColor(255, 220, 80, 110), found = QColor(120, 170, 255, 120);
    QString mono = QStringLiteral("monospace");
    int size = 15;
};

class Styler : public QSyntaxHighlighter
{
public:
    using QSyntaxHighlighter::QSyntaxHighlighter;
    Look look;
    QString query;
    bool plain = false;

protected:
    void highlightBlock(const QString &text) override;
};

}
