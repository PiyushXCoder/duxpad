#pragma once
#include "../src/model.h"
#include <QStringList>
using namespace dux;

static QString dumpSpans(const Spans &in, bool raw = true)
{
    // Per character, so that how runs are split does not matter. Emphasis on spaces is invisible.
    QString r;
    for (const Span &s : in) {
        if (s.image) {
            r += QStringLiteral("{img %1 %2 %3 %4}").arg(s.src, s.alt, s.href).arg(s.width);
            continue;
        }
        for (int i = 0; i < s.text.size(); i++) {
            int f = s.flags;
            if (i) f &= ~Soft;
            if (s.text[i].isSpace()) f &= ~(Bold | Italic | Strike | Raw);
            if (!raw) f &= ~Raw;
            r += QStringLiteral("%1/%2%3%4 ").arg(s.text[i] == LineSep ? QStringLiteral("LS") : QString(s.text[i])).arg(f).arg(s.color, s.href);
        }
    }
    return r;
}
static QStringList dump(const Blocks &bs, bool raw = true)
{
    QStringList r;
    for (const Block &b : bs) {
        QString l = QStringLiteral("t%1 h%2 q%3 l%4 i%5 ").arg(b.type).arg(b.heading).arg(b.quote).arg(b.level).arg(b.item);
        if (b.item) l += QStringLiteral("o%1 n%2 c%3 ").arg(b.ordered).arg(b.ordered ? b.number : 0).arg(b.check);
        l += b.lang + u'|' + b.code + u'|' + dumpSpans(b.spans, raw);
        for (const auto &row : b.rows) { l += QStringLiteral("\n  row "); for (const auto &c : row) l += u'[' + dumpSpans(c, raw) + u']'; }
        for (int a : b.align) l += QString::number(a);
        r << l;
    }
    return r;
}
