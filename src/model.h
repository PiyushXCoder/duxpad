// Neutral note model. Markdown and QTextDocument are both converted to and from this.
#pragma once
#include <QString>
#include <QVector>

namespace dux {

enum Flag { Bold = 1, Italic = 2, Strike = 4, Under = 8, Mark = 16, Code = 32, Raw = 64, Soft = 128 };
constexpr QChar LineSep(0x2028); // hard line break inside a block

struct Span {
    QString text;
    int flags = 0;
    QString color, href, title;
    bool image = false;
    QString src, alt;
    int width = 0; // 0 = natural size
    bool sameStyle(const Span &o) const
    {
        return !image && !o.image && flags == o.flags && color == o.color && href == o.href && title == o.title;
    }
};
using Spans = QVector<Span>;

struct Block {
    enum Type { Para, Heading, CodeBlock, Divider, Table } type = Para;
    int heading = 0;
    int quote = 0;   // quote depth
    int level = 0;   // list depth; 0 = not in a list
    bool item = false; // starts a list item (otherwise it continues one)
    bool ordered = false;
    int number = 1;
    int listId = 0;
    int check = -1; // -1 none, 0 open, 1 done
    QString lang, code;
    Spans spans;
    QVector<QVector<Spans>> rows;
    QVector<int> align; // per column: 0 none, 1 left, 2 center, 3 right
};
using Blocks = QVector<Block>;

Spans normalized(const Spans &in);
Blocks fromMarkdown(const QString &md);
QString toMarkdown(const Blocks &blocks);
QString plainText(const Spans &spans);

}
