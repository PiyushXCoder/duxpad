#include "model.h"
#include <QRegularExpression>
#include <QStringList>
#include <QTextDocumentFragment>
#include <md4c.h>

namespace dux {

Spans normalized(const Spans &source)
{
    // A soft line break only means something between two pieces of text.
    Spans in = source;
    bool content = false;
    int openSoft = -1;
    for (int i = 0; i < in.size(); i++) {
        Span &s = in[i];
        if (s.flags & Soft) {
            if (!content || !s.text.startsWith(u' ') || (s.flags & Code))
                s.flags &= ~Soft;
            else
                openSoft = i, content = false;
        }
        for (int c = (s.flags & Soft) ? 1 : 0; c < s.text.size(); c++) {
            if (s.text[c] == LineSep)
                content = false;
            else if (!s.text[c].isSpace())
                content = true, openSoft = -1;
        }
        if (s.image)
            content = true, openSoft = -1;
    }
    if (openSoft >= 0)
        in[openSoft].flags &= ~Soft;

    Spans out;
    for (const Span &s : in) {
        if (!s.image && s.text.isEmpty())
            continue;
        if (!out.isEmpty() && out.last().sameStyle(s) && !(s.flags & Soft))
            out.last().text += s.text;
        else
            out << s;
    }
    return out;
}

QString plainText(const Spans &spans)
{
    QString t;
    for (const Span &s : spans)
        t += s.image ? QString(QChar::ObjectReplacementCharacter) : s.text;
    return t;
}

namespace {

// The parser turns leading tabs in code into spaces, so they travel as this noncharacter.
constexpr QChar CodeTab(0xFDD3);

// Extra blank lines are empty paragraphs. Markdown ignores them, so mark them before parsing.
QString markEmptyLines(const QString &src)
{
    static const QRegularExpression fence(QStringLiteral("^(?:[ \\t]|>|[-*+][ \\t]|\\d{1,9}[.)][ \\t])*(`{3,}|~{3,})(.*)$"));
    QStringList lines = src.split(u'\n');
    const bool endsNl = lines.size() > 1 && lines.last().isEmpty();
    if (endsNl)
        lines.removeLast();
    QStringList out;
    QString open;
    int blanks = 0, column = 0;
    bool any = false;
    for (const QString &l : lines) {
        if (open.isEmpty() && l.trimmed().isEmpty()) {
            blanks++;
            continue;
        }
        const bool indented = l.startsWith(u' ') || l.startsWith(u'\t');
        if (blanks) {
            if (any)
                out << QString();
            const int extra = indented && any ? 0 : (any ? blanks - 1 : blanks);
            for (int i = 0; i < extra; i++)
                out << QStringLiteral("<br>") << QString();
            blanks = 0;
        }
        any = true;
        const auto m = fence.match(l);
        const QString inner = l.mid(column).trimmed();
        const bool closes = !open.isEmpty() && inner.size() >= open.size() && inner == QString(inner.size(), open[0]) && !l.mid(column).startsWith(u'\t');
        if (!open.isEmpty() && l.contains(u'\t') && !l.left(column).contains(u'\t') && !closes)
            out << l.left(column) + l.mid(column).replace(u'\t', CodeTab);
        else
            out << l;
        if (m.hasMatch()) {
            const QString f = m.captured(1);
            if (open.isEmpty()) {
                if (!(f[0] == u'`' && m.captured(2).contains(u'`')))
                    open = f, column = m.capturedStart(1);
            } else if (closes) {
                open.clear();
            }
        }
    }
    if (!any)
        blanks = endsNl ? lines.size() + 1 : lines.size();
    for (int i = 0; i < blanks; i++)
        out << QString() << QStringLiteral("<br>");
    return out.join(u'\n') + u'\n';
}

struct Reader {
    struct List {
        bool ordered;
        int next, id;
        bool pending = false;
        int check = -1;
    };
    struct Tag {
        QString name;
        int flag;
        QString color;
        bool raw;
    };
    Blocks out;
    QVector<List> lists;
    QVector<Tag> tags;
    int quote = 0, ids = 0, cur = -1;
    int depth[8] = {};
    QString href, title;
    bool inCode = false, inHtml = false, inTable = false;
    int inImage = 0;
    QString html;
    Span img;
    Spans *cell = nullptr;

    int flags() const
    {
        static const int f[] = {Bold, Italic, Strike, Under, Code};
        int r = 0;
        for (int i = 0; i < 5; i++)
            if (depth[i])
                r |= f[i];
        for (const Tag &t : tags)
            r |= t.flag;
        return r;
    }
    QString color() const
    {
        for (int i = tags.size() - 1; i >= 0; i--)
            if (!tags[i].color.isEmpty())
                return tags[i].color;
        return {};
    }
    Block &begin(Block::Type type)
    {
        Block b;
        b.type = type;
        b.quote = quote;
        if (type != Block::Table) {
            b.level = lists.size();
            if (!lists.isEmpty()) {
                List &l = lists.last();
                b.ordered = l.ordered;
                b.listId = l.id;
                if (l.pending) {
                    b.item = true;
                    b.number = l.next++;
                    b.check = l.check;
                    l.pending = false;
                }
            }
        }
        out << b;
        cur = out.size() - 1;
        return out.last();
    }
    void flushItem()
    {
        if (!lists.isEmpty() && lists.last().pending) {
            begin(Block::Para);
            end();
        }
    }
    void end()
    {
        if (cur >= 0) {
            Spans &s = out[cur].spans;
            s = normalized(s);
            // A lone <br> stands for an empty paragraph.
            if (s.size() == 1 && !s[0].image && s[0].text == QString(LineSep))
                s.clear();
        }
        cur = -1;
        tags.clear();
    }
    Spans &target()
    {
        if (cell)
            return *cell;
        if (cur < 0)
            begin(Block::Para);
        return out[cur].spans;
    }
    void add(const QString &t, int extra = 0)
    {
        Span s;
        s.text = t;
        s.flags = flags() | extra;
        s.color = color();
        s.href = href;
        s.title = title;
        target() << s;
    }
    void addImage(Span s)
    {
        static const QRegularExpression frag(QStringLiteral("#width=(\\d{1,5})$"));
        const auto m = frag.match(s.src);
        if (m.hasMatch()) {
            s.width = m.captured(1).toInt();
            s.src.chop(m.capturedLength());
        }
        s.image = true;
        s.href = href;
        target() << s;
    }
    static QString unescape(const QString &s)
    {
        return s.contains(u'&') ? QTextDocumentFragment::fromHtml(QString(s).replace(u'<', QLatin1String("&lt;"))).toPlainText() : s;
    }
    static QString attr(const QString &tag, const char *name)
    {
        const QRegularExpression re(QStringLiteral("\\b%1\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>/]+))").arg(QLatin1String(name)),
                                    QRegularExpression::CaseInsensitiveOption);
        const auto m = re.match(tag);
        return m.hasMatch() ? unescape(m.captured(1) + m.captured(2) + m.captured(3)) : QString();
    }
    static bool htmlImage(const QString &tag, Span *s)
    {
        static const QRegularExpression re(QStringLiteral("^<img\\s[^<>]*>$"), QRegularExpression::CaseInsensitiveOption);
        if (!re.match(tag).hasMatch() || attr(tag, "src").isEmpty())
            return false;
        s->src = attr(tag, "src");
        s->alt = attr(tag, "alt");
        s->title = attr(tag, "title");
        s->width = attr(tag, "width").toInt();
        return true;
    }
    void tag(const QString &t)
    {
        static const QRegularExpression re(QStringLiteral("^<(/?)([a-zA-Z]+)([^>]*)>$"));
        static const QRegularExpression colorRe(QStringLiteral("^\\s*style=\"color:\\s*(#[0-9a-fA-F]{6})\\s*;?\"\\s*$"));
        const auto m = re.match(t);
        const QString name = m.captured(2).toLower();
        const bool closing = !m.captured(1).isEmpty(), bare = m.captured(3).trimmed().isEmpty();
        if (m.hasMatch() && closing) {
            for (int i = tags.size() - 1; i >= 0; i--) {
                if (tags[i].name != name)
                    continue;
                const bool raw = tags[i].raw;
                tags.removeAt(i);
                if (raw)
                    break;
                return;
            }
        } else if (m.hasMatch()) {
            if (name == u"br" && (bare || m.captured(3).trimmed() == u"/")) {
                add(QString(LineSep));
                return;
            }
            Span s;
            if (htmlImage(t, &s)) {
                addImage(s);
                return;
            }
            static const QHash<QString, int> known{{"b", Bold}, {"strong", Bold}, {"i", Italic}, {"em", Italic}, {"s", Strike},
                                                   {"del", Strike}, {"u", Under}, {"mark", Mark}, {"code", Code}};
            if (bare && known.contains(name)) {
                tags << Tag{name, known[name], {}, false};
                return;
            }
            if (name == u"span") {
                const auto c = colorRe.match(m.captured(3));
                tags << Tag{name, 0, c.captured(1).toLower(), !c.hasMatch()};
                if (c.hasMatch())
                    return;
            }
        }
        add(QString(t).replace(u'\n', LineSep), Raw);
    }

    static QString str(const MD_CHAR *p, MD_SIZE n) { return QString::fromUtf8(p, n); }
    static QString attrText(const MD_ATTRIBUTE &a)
    {
        QString r;
        for (int i = 0; a.text && a.substr_offsets[i] < a.size; i++) {
            const QString t = str(a.text + a.substr_offsets[i], a.substr_offsets[i + 1] - a.substr_offsets[i]);
            r += a.substr_types[i] == MD_TEXT_ENTITY ? unescape(t) : t;
        }
        return r;
    }

    int enterBlock(MD_BLOCKTYPE t, void *d)
    {
        switch (t) {
        case MD_BLOCK_QUOTE:
            flushItem();
            cur = -1;
            quote++;
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            flushItem();
            end();
            lists << List{t == MD_BLOCK_OL, t == MD_BLOCK_OL ? int(static_cast<MD_BLOCK_OL_DETAIL *>(d)->start) : 1, ++ids};
            break;
        case MD_BLOCK_LI: {
            const auto *li = static_cast<MD_BLOCK_LI_DETAIL *>(d);
            lists.last().pending = true;
            lists.last().check = li->is_task ? (li->task_mark == ' ' ? 0 : 1) : -1;
            break;
        }
        case MD_BLOCK_HR:
            begin(Block::Divider);
            end();
            break;
        case MD_BLOCK_H:
            begin(Block::Heading).heading = static_cast<MD_BLOCK_H_DETAIL *>(d)->level;
            break;
        case MD_BLOCK_CODE:
            begin(Block::CodeBlock).lang = attrText(static_cast<MD_BLOCK_CODE_DETAIL *>(d)->info);
            inCode = true;
            break;
        case MD_BLOCK_HTML:
            inHtml = true;
            html.clear();
            break;
        case MD_BLOCK_P:
            begin(Block::Para);
            break;
        case MD_BLOCK_TABLE:
            flushItem();
            begin(Block::Table);
            inTable = true;
            break;
        case MD_BLOCK_TR:
            out[cur].rows << QVector<Spans>();
            break;
        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            Block &b = out[cur];
            if (b.rows.size() == 1) {
                const auto a = static_cast<MD_BLOCK_TD_DETAIL *>(d)->align;
                b.align << (a == MD_ALIGN_LEFT ? 1 : a == MD_ALIGN_CENTER ? 2 : a == MD_ALIGN_RIGHT ? 3 : 0);
            }
            b.rows.last() << Spans();
            cell = &b.rows.last().last();
            break;
        }
        default:
            break;
        }
        return 0;
    }
    int leaveBlock(MD_BLOCKTYPE t)
    {
        switch (t) {
        case MD_BLOCK_QUOTE:
            end();
            quote--;
            break;
        case MD_BLOCK_UL:
        case MD_BLOCK_OL:
            lists.removeLast();
            break;
        case MD_BLOCK_LI:
            flushItem();
            end();
            break;
        case MD_BLOCK_CODE:
            if (out[cur].code.endsWith(u'\n'))
                out[cur].code.chop(1);
            inCode = false;
            cur = -1;
            break;
        case MD_BLOCK_HTML: {
            inHtml = false;
            QString h = html.endsWith(u'\n') ? html.chopped(1) : html;
            while (h.startsWith(u' '))
                h.remove(0, 1);
            begin(Block::Para);
            Span s;
            if (htmlImage(h.trimmed(), &s))
                addImage(s);
            else if (h.trimmed() != u"<br>")
                add(QString(h).replace(u'\n', LineSep), Raw);
            end();
            break;
        }
        case MD_BLOCK_TH:
        case MD_BLOCK_TD:
            *cell = normalized(*cell);
            if (plainText(*cell) == QString(LineSep))
                cell->clear();
            cell = nullptr;
            tags.clear();
            break;
        case MD_BLOCK_TABLE:
            inTable = false;
            cur = -1;
            break;
        case MD_BLOCK_H:
        case MD_BLOCK_P:
            end();
            break;
        default:
            break;
        }
        return 0;
    }
    int span(MD_SPANTYPE t, void *d, bool enter)
    {
        const int by = enter ? 1 : -1;
        switch (t) {
        case MD_SPAN_STRONG: depth[0] += by; break;
        case MD_SPAN_EM: depth[1] += by; break;
        case MD_SPAN_DEL: depth[2] += by; break;
        case MD_SPAN_U: depth[3] += by; break;
        case MD_SPAN_CODE: depth[4] += by; break;
        case MD_SPAN_A:
            if (inImage)
                break;
            href = enter ? attrText(static_cast<MD_SPAN_A_DETAIL *>(d)->href) : QString();
            title = enter ? attrText(static_cast<MD_SPAN_A_DETAIL *>(d)->title) : QString();
            break;
        case MD_SPAN_IMG:
            if (enter && inImage++ == 0) {
                img = Span();
                img.src = attrText(static_cast<MD_SPAN_IMG_DETAIL *>(d)->src);
                img.title = attrText(static_cast<MD_SPAN_IMG_DETAIL *>(d)->title);
            } else if (!enter && --inImage == 0) {
                addImage(img);
            }
            break;
        default:
            break;
        }
        return 0;
    }
    int text(MD_TEXTTYPE t, const MD_CHAR *p, MD_SIZE n)
    {
        QString s = t == MD_TEXT_NULLCHAR ? QString(QChar(0xFFFD)) : str(p, n);
        if (inCode) {
            out[cur].code += s.replace(CodeTab, u'\t');
            return 0;
        }
        if (inHtml) {
            html += s;
            return 0;
        }
        if (t == MD_TEXT_ENTITY)
            s = s == u"&#32;" ? QStringLiteral(" ") : s == u"&#9;" ? QStringLiteral("\t") : unescape(s);
        if (inImage) {
            img.alt += t == MD_TEXT_BR || t == MD_TEXT_SOFTBR ? QStringLiteral(" ") : s;
            return 0;
        }
        switch (t) {
        case MD_TEXT_BR: add(QString(LineSep)); break;
        case MD_TEXT_SOFTBR: add(QStringLiteral(" "), Soft); break;
        case MD_TEXT_HTML: tag(s); break;
        default: add(s); break;
        }
        return 0;
    }
};

}

Blocks fromMarkdown(const QString &md)
{
    Reader r;
    MD_PARSER p = {};
    p.flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS | MD_FLAG_PERMISSIVEURLAUTOLINKS;
    p.enter_block = [](MD_BLOCKTYPE t, void *d, void *u) { return static_cast<Reader *>(u)->enterBlock(t, d); };
    p.leave_block = [](MD_BLOCKTYPE t, void *, void *u) { return static_cast<Reader *>(u)->leaveBlock(t); };
    p.enter_span = [](MD_SPANTYPE t, void *d, void *u) { return static_cast<Reader *>(u)->span(t, d, true); };
    p.leave_span = [](MD_SPANTYPE t, void *d, void *u) { return static_cast<Reader *>(u)->span(t, d, false); };
    p.text = [](MD_TEXTTYPE t, const MD_CHAR *s, MD_SIZE n, void *u) { return static_cast<Reader *>(u)->text(t, s, n); };
    QString src = md;
    src.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(u'\r', u'\n');
    if (src.isEmpty())
        return {Block()};
    const QByteArray utf8 = markEmptyLines(src).toUtf8();
    md_parse(utf8.constData(), utf8.size(), &p, &r);
    if (r.out.isEmpty())
        r.out << Block();
    return r.out;
}

}
