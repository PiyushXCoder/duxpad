#include "docio.h"
#include "safety.h"
#include <QUrl>
#include <QImageReader>
#include <QImage>
#include <QHash>
#include <QTextFrame>
#include <QTextList>

namespace dux {

int newCodeId()
{
    static int id = 0;
    return ++id;
}
bool isCode(const QTextBlock &b) { return b.blockFormat().hasProperty(P_CodeId); }
bool isDivider(const QTextBlock &b) { return b.blockFormat().boolProperty(P_Divider); }
int quoteOf(const QTextBlock &b) { return b.blockFormat().intProperty(P_Quote); }
int levelOf(const QTextBlock &b) { return b.textList() ? b.textList()->format().indent() : b.blockFormat().indent(); }
bool isRemote(const QString &src) { return src.contains(QLatin1String("://")) && !src.startsWith(QLatin1String("file://")); }

QTextBlockFormat blockFormat(const Block &b)
{
    QTextBlockFormat f;
    f.setTopMargin(2);
    f.setBottomMargin(2);
    if (b.quote > 0) {
        f.setProperty(P_Quote, b.quote);
        f.setLeftMargin(16 * b.quote);
    }
    if (b.level > 0 && !b.item)
        f.setIndent(b.level);
    switch (b.type) {
    case Block::Heading:
        f.setHeadingLevel(std::clamp(b.heading, 1, 6));
        f.setTopMargin(10);
        f.setBottomMargin(4);
        break;
    case Block::CodeBlock:
        f.setProperty(P_Lang, b.lang);
        f.setLeftMargin(f.leftMargin() + 10);
        f.setRightMargin(10);
        f.setTopMargin(0);
        f.setBottomMargin(0);
        break;
    case Block::Divider:
        f.setProperty(P_Divider, true);
        break;
    default:
        break;
    }
    if (b.item && b.check >= 0)
        f.setMarker(b.check ? QTextBlockFormat::MarkerType::Checked : QTextBlockFormat::MarkerType::Unchecked);
    return f;
}

QColor &tableLine()
{
    static QColor line(128, 128, 128, 110);
    return line;
}

QTextTableFormat tableFormat(int quote)
{
    QTextTableFormat f;
    f.setBorder(1);
    f.setBorderCollapse(true);
    f.setCellPadding(6);
    f.setCellSpacing(0);
    f.setHeaderRowCount(1);
    f.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    f.setTopMargin(6);
    f.setBottomMargin(6);
    f.setLeftMargin(16 * quote);
    f.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    f.setBorderBrush(tableLine());
    f.setProperty(P_Quote, quote);
    return f;
}

QTextCharFormat charFormat(const Span &s)
{
    QTextCharFormat f;
    if (s.flags & Bold) f.setFontWeight(QFont::Bold);
    if (s.flags & Italic) f.setFontItalic(true);
    if (s.flags & Strike) f.setFontStrikeOut(true);
    if (s.flags & Under) f.setFontUnderline(true);
    if (s.flags & Code) f.setProperty(P_CodeSpan, true);
    if (s.flags & Mark) f.setProperty(P_Mark, true);
    if (s.flags & Raw) f.setProperty(P_Raw, true);
    if (s.flags & Soft) f.setProperty(P_Soft, true);
    if (!s.color.isEmpty()) f.setProperty(P_Color, s.color);
    if (!s.href.isEmpty()) {
        f.setAnchor(true);
        f.setAnchorHref(s.href);
        if (!s.title.isEmpty() && !s.image) f.setToolTip(s.title);
    }
    return f;
}

QString &imageFolder()
{
    static QString f;
    return f;
}
QString imagePath(const QString &src)
{
    const QUrl u = QUrl::fromLocalFile(imageFolder() + u'/').resolved(QUrl(src));
    return u.isLocalFile() && (u.host().isEmpty()) ? u.toLocalFile() : QString();
}

static QTextImageFormat imageFormat(const Span &s)
{
    static int id = 0;
    QTextImageFormat f;
    f.setProperty(P_ImageId, ++id);
    f.merge(charFormat(s));
    f.setObjectType(QTextFormat::ImageObject);
    // Never fetch from the network, and never hand Qt a pipe, a device or a decompression bomb.
    if (isRemote(s.src) || !isSafeImage(imagePath(s.src))) {
        f.setName(QStringLiteral("qrc:/duxpad/remote.png"));
        f.setProperty(P_Src, s.src);
    } else {
        f.setName(s.src);
    }
    f.setProperty(QTextFormat::ImageAltText, s.alt);
    if (!s.title.isEmpty()) f.setProperty(QTextFormat::ImageTitle, s.title);
    if (s.width > 0) f.setWidth(s.width);
    f.setMaximumWidth(QTextLength(QTextLength::PercentageLength, 100));
    return f;
}

int &imagePixels()
{
    static int width = 1920;
    return width;
}

// Qt keeps images decoded at full size, about 46 MB for a phone photo. Hand it one no larger than the
// panel can show; the pixel ratio makes it still count as its real size.
static void shrinkImage(QTextDocument *doc, const QString &src)
{
    const QUrl url = doc->baseUrl().resolved(QUrl(src));
    QImageReader r(imagePath(src));
    const QSize real = r.size();
    if (real.width() <= imagePixels() || r.supportsAnimation())
        return;
    r.setScaledSize(QSize(imagePixels(), qMax(1, qRound(double(real.height()) * imagePixels() / real.width()))));
    QImage image = r.read();
    if (image.isNull())
        return;
    image.setDevicePixelRatio(double(image.width()) / real.width());
    doc->addResource(QTextDocument::ImageResource, url, image);
}

static void insertImage(QTextCursor &c, const Span &s)
{
    const QTextImageFormat f = imageFormat(s);
    if (!f.hasProperty(P_Src))
        shrinkImage(c.document(), s.src);
    c.insertImage(f);
}

Span spanOf(const QString &text, const QTextCharFormat &f)
{
    Span s;
    if (f.fontWeight() >= QFont::DemiBold) s.flags |= Bold;
    if (f.fontItalic()) s.flags |= Italic;
    if (f.fontStrikeOut()) s.flags |= Strike;
    if (f.fontUnderline() && !f.isAnchor()) s.flags |= Under;
    if (f.boolProperty(P_CodeSpan) || f.fontFixedPitch()) s.flags |= Code;
    if (f.boolProperty(P_Mark)) s.flags |= Mark;
    if (f.boolProperty(P_Raw)) s.flags |= Raw;
    if (f.boolProperty(P_Soft)) s.flags |= Soft;
    s.color = f.stringProperty(P_Color);
    if (f.isAnchor()) s.href = f.anchorHref();
    if (!s.href.isEmpty()) s.title = f.toolTip();
    if (f.isImageFormat()) {
        const QTextImageFormat i = f.toImageFormat();
        s.image = true;
        s.flags = 0;
        s.color.clear();
        s.src = i.hasProperty(P_Src) ? i.stringProperty(P_Src) : i.name();
        s.alt = i.stringProperty(QTextFormat::ImageAltText);
        s.title = i.stringProperty(QTextFormat::ImageTitle);
        s.width = qRound(i.width());
    } else {
        s.text = text;
        s.text.replace(u'\n', LineSep);
    }
    return s;
}

QTextListFormat listFormat(bool ordered, int level, int start)
{
    static const QTextListFormat::Style bullets[] = {QTextListFormat::ListDisc, QTextListFormat::ListCircle, QTextListFormat::ListSquare};
    QTextListFormat f;
    f.setIndent(level);
    f.setStyle(ordered ? QTextListFormat::ListDecimal : bullets[(level - 1) % 3]);
    if (ordered)
        f.setStart(start);
    return f;
}

void insertSpans(QTextCursor &c, const Spans &spans)
{
    for (const Span &s : spans) {
        if (s.image)
            insertImage(c, s);
        else
            c.insertText(s.text, charFormat(s));
    }
}

void insertBlocks(QTextCursor &c, const Blocks &blocks, bool reuse)
{
    QHash<int, QTextList *> lists;
    auto start = [&](const QTextBlockFormat &f) {
        if (reuse) {
            c.setBlockFormat(f);
            c.setBlockCharFormat(QTextCharFormat());
            c.setCharFormat(QTextCharFormat());
        } else {
            c.insertBlock(f, QTextCharFormat());
        }
        reuse = false;
    };
    auto join = [&](const Block &b) {
        QTextList *&l = lists[b.listId];
        if (l)
            l->add(c.block());
        else
            l = c.createList(listFormat(b.ordered, b.level, b.number));
    };
    for (const Block &b : blocks) {
        if (b.type == Block::Table) {
            int cols = 1;
            for (const auto &r : b.rows)
                cols = std::max(cols, int(r.size()));
            QTextTable *t = c.insertTable(std::max(1, int(b.rows.size())), cols, tableFormat(b.quote));
            for (int r = 0; r < b.rows.size(); r++) {
                for (int k = 0; k < cols; k++) {
                    QTextCursor cell = t->cellAt(r, k).firstCursorPosition();
                    QTextBlockFormat f;
                    const int a = b.align.value(k);
                    if (a)
                        f.setAlignment(a == 1 ? Qt::AlignLeft : a == 2 ? Qt::AlignHCenter : Qt::AlignRight);
                    cell.setBlockFormat(f);
                    cell.setBlockCharFormat(QTextCharFormat());
                    insertSpans(cell, b.rows[r].value(k));
                }
            }
            c.setPosition(t->lastPosition() + 1);
            reuse = true; // a table is always followed by a block
            c.setBlockFormat(blockFormat(Block()));
            c.setBlockCharFormat(QTextCharFormat());
            continue;
        }
        if (b.type == Block::CodeBlock) {
            QTextBlockFormat f = blockFormat(b);
            f.setProperty(P_CodeId, newCodeId());
            bool head = true;
            for (const QString &line : b.code.split(u'\n')) {
                start(f);
                if (head && b.item)
                    join(b);
                head = false;
                f.setIndent(b.level);
                c.insertText(line, QTextCharFormat());
            }
            continue;
        }
        start(blockFormat(b));
        if (b.item)
            join(b);
        insertSpans(c, b.spans);
    }
}

static Spans spansOf(const QTextBlock &b)
{
    Spans r;
    for (auto it = b.begin(); !it.atEnd(); ++it) {
        const QTextFragment f = it.fragment();
        const Span s = spanOf(f.text(), f.charFormat());
        if (s.image) // equal neighbouring images share a fragment
            for (int i = 0; i < f.length(); i++)
                r << s;
        else
            r << s;
    }
    return normalized(r);
}

Blocks fromDocument(const QTextDocument *doc)
{
    Blocks out;
    QHash<QTextList *, QPair<int, int>> lists; // id, next number
    int codeId = 0;
    bool afterTable = false;
    const QTextFrame *root = doc->rootFrame();
    for (auto it = root->begin(); !it.atEnd(); ++it) {
        if (QTextFrame *frame = it.currentFrame()) {
            // Qt needs a block before the first table and between tables; an empty one there is not content.
            if (!out.isEmpty() && out.last().type == Block::Para && out.last().spans.isEmpty() && !out.last().level && !out.last().quote
                && (out.size() == 1 || out[out.size() - 2].type == Block::Table))
                out.removeLast();
            codeId = 0;
            const auto *t = qobject_cast<QTextTable *>(frame);
            if (!t)
                continue;
            Block b;
            b.type = Block::Table;
            b.quote = t->format().intProperty(P_Quote);
            for (int r = 0; r < t->rows(); r++) {
                QVector<Spans> row;
                for (int c = 0; c < t->columns(); c++) {
                    const QTextTableCell cell = t->cellAt(r, c);
                    Spans s;
                    bool first = true;
                    for (QTextBlock cb = cell.firstCursorPosition().block(); cb.isValid() && cb.position() <= cell.lastPosition(); cb = cb.next()) {
                        if (!first) {
                            Span nl;
                            nl.text = LineSep;
                            s << nl;
                        }
                        first = false;
                        s += spansOf(cb);
                    }
                    for (Span &x : s)
                        x.flags &= ~Soft;
                    s = normalized(s);
                    if (s.size() == 1 && !s[0].image && s[0].text == QString(LineSep))
                        s.clear();
                    row << s;
                    if (r == 0) {
                        const QTextBlockFormat f = cell.firstCursorPosition().blockFormat();
                        const auto a = f.alignment();
                        b.align << (!f.hasProperty(QTextFormat::BlockAlignment) ? 0 : a & Qt::AlignHCenter ? 2 : a & Qt::AlignRight ? 3 : 1);
                    }
                }
                b.rows << row;
            }
            out << b;
            afterTable = true;
            continue;
        }
        const QTextBlock tb = it.currentBlock();
        if (!tb.isValid())
            continue;
        if (afterTable && !tb.next().isValid() && tb.length() <= 1 && !tb.textList())
            break; // the block Qt keeps after a final table
        afterTable = false;
        const QTextBlockFormat f = tb.blockFormat();
        const bool pre = isCode(tb) || f.nonBreakableLines();
        const int id = isCode(tb) ? f.intProperty(P_CodeId) : -1;
        if (pre && codeId == id && !out.isEmpty() && !tb.textList() && out.last().quote == quoteOf(tb)) {
            out.last().code += u'\n' + tb.text().replace(LineSep, u'\n');
            continue;
        }
        Block b;
        b.quote = quoteOf(tb);
        b.level = levelOf(tb);
        if (QTextList *l = tb.textList()) {
            b.item = true;
            b.ordered = l->format().style() <= QTextListFormat::ListDecimal;
            if (!lists.contains(l))
                lists.insert(l, {int(lists.size()) + 1, l->format().hasProperty(QTextFormat::ListStart) ? l->format().start() : 1});
            auto &p = lists[l];
            b.listId = p.first;
            b.number = p.second++;
            if (f.marker() != QTextBlockFormat::MarkerType::NoMarker)
                b.check = f.marker() == QTextBlockFormat::MarkerType::Checked;
        }
        codeId = 0;
        if (pre) {
            b.type = Block::CodeBlock;
            b.lang = f.stringProperty(P_Lang);
            b.code = tb.text().replace(LineSep, u'\n');
            b.check = -1;
            codeId = id;
        } else if (isDivider(tb) && tb.length() <= 1) {
            b.type = Block::Divider;
            b.check = -1;
        } else {
            b.spans = spansOf(tb);
            if (f.headingLevel() > 0) {
                b.type = Block::Heading;
                b.heading = f.headingLevel();
                for (Span &x : b.spans)
                    x.flags &= ~Soft;
                b.spans = normalized(b.spans);
                b.check = -1;
            }
            if (plainText(b.spans) == QString(LineSep))
                b.spans.clear();
        }
        out << b;
    }
    if (out.isEmpty())
        out << Block();
    return out;
}

}
