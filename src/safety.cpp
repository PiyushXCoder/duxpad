#include "safety.h"
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>

namespace dux {

bool isPlainFile(const QString &path)
{
    const QFileInfo i(path);
    return i.isFile() && i.size() <= MaxFile;
}

bool isSafeImage(const QString &path)
{
    if (!isPlainFile(path))
        return false;
    QImageReader r(path);
    r.setDecideFormatFromContent(true);
    const QByteArray f = r.format();
    if (f.isEmpty() || f.startsWith("svg") || f == "pdf")
        return false;
    const QSize s = r.size();
    return !s.isValid() || qint64(s.width()) * s.height() <= 64'000'000;
}

bool longLine(const QString &t, int limit)
{
    qsizetype from = 0;
    for (qsizetype i; (i = t.indexOf(u'\n', from)) >= 0; from = i + 1)
        if (i - from > limit)
            return true;
    return t.size() - from > limit;
}

bool tooHeavy(const Blocks &blocks, int limit)
{
    qsizetype cells = 0;
    for (const Block &b : blocks) {
        qsizetype n = 0;
        for (const Span &s : b.spans)
            n += s.text.size();
        if (n > limit || b.spans.size() > 2000 || longLine(b.code, limit))
            return true;
        for (const auto &row : b.rows) {
            cells += row.size();
            for (const Spans &cell : row) {
                qsizetype m = 0;
                for (const Span &s : cell)
                    m += s.text.size();
                if (m > limit || cell.size() > 2000)
                    return true;
            }
        }
    }
    return cells > 5000;
}

QString trouble(const QString &text, bool plain)
{
    if (!plain) // a cheap look first: a paragraph can't be longer than the file
        return text.size() > MaxParagraph && tooHeavy(fromMarkdown(QString(text).replace(QLatin1String("\r\n"), QLatin1String("\n")))) ? QStringLiteral("heavy") : QString();
    if (longLine(text))
        return QStringLiteral("heavy");
    qsizetype lf = 0, crlf = 0;
    for (qsizetype i = 0; i < text.size(); i++) {
        const char16_t c = text[i].unicode();
        if (c == u'\n')
            i && text[i - 1] == u'\r' ? crlf++ : lf++;
        else if ((c == u'\r' && (i + 1 == text.size() || text[i + 1] != u'\n')) || c == 0x2028 || c == 0x2029 || (c >= 0xfdd0 && c <= 0xfdef))
            return QStringLiteral("altered");
    }
    return lf && crlf ? QStringLiteral("altered") : QString();
}

bool tooHeavyHtml(const QString &html)
{
    if (html.size() > 2'000'000)
        return true;
    static const QRegularExpression tag(QStringLiteral("<(/?)(?!(?:br|hr|img|p|li|input|meta|link|col|td|tr|th|dt|dd|option|source|wbr)\\b)[a-z][^<>]*(/?)>"), QRegularExpression::CaseInsensitiveOption);
    int depth = 0;
    for (auto it = tag.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        depth += m.capturedLength(1) ? -1 : m.captured(0).endsWith(QLatin1String("/>")) ? 0 : 1;
        if (depth > 300)
            return true;
        depth = qMax(0, depth);
    }
    return false;
}

}
