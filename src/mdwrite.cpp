#include "model.h"
#include <QRegularExpression>
#include <QStringList>

namespace dux {
namespace {

// Stand-ins (Unicode noncharacters) for things that must survive until the final pass.
constexpr QChar Space(0xFDD0), Tab(0xFDD1), RawNl(0xFDD2);

// Markdown or HTML tags for emphasis; raw HTML kept, or written as ordinary text.
struct Mode { bool html, literal; };

bool isWs(QChar c) { return c.isSpace() || c == Space || c == Tab; }
bool isPunct(QChar c) { return c.isPunct() || c.isSymbol(); }

QString escapeText(const QString &t, bool table, bool link)
{
    QString r;
    for (int i = 0; i < t.size(); i++) {
        const QChar c = t[i], prev = i ? t[i - 1] : QChar(), next = i + 1 < t.size() ? t[i + 1] : QChar();
        bool esc = false;
        switch (c.unicode()) {
        case '\\': esc = next.isNull() || next == u'\n' || next == Space || next == Tab || next == LineSep || (next.unicode() < 128 && isPunct(next)); break;
        case '_': esc = !(prev.isLetterOrNumber() && next.isLetterOrNumber()); break;
        case '`': case '*': case '~': case '[': esc = true; break;
        case ']': esc = link; break;
        case '<': esc = next != u' ' && next != u'='; break;
        case '&': esc = next.isNull() || next.isLetter() || next == u'#'; break;
        case '!': esc = next.isNull(); break;
        case '|': esc = table; break;
        case ':': esc = (next == u'/' || next.isNull()) && prev.isLetter(); break;
        case 0xFDD0: r += QLatin1String("&#32;"); continue;
        case 0xFDD1: r += QLatin1String("&#9;"); continue;
        }
        if (esc)
            r += u'\\';
        r += c;
    }
    return r;
}

QString escapeUrl(const QString &u, bool table)
{
    static const QRegularExpression special(QStringLiteral("([()<>\\\\]|&(?=#?\\w+;))"));
    QString r = u;
    r.remove(u'\n');
    r.replace(special, QStringLiteral("\\\\1"));
    if (table)
        r.replace(u'|', QLatin1String("\\|"));
    static const QRegularExpression ws(QStringLiteral("\\s"));
    return r.contains(ws) || r.isEmpty() ? u'<' + r + u'>' : r;
}

QString titlePart(QString t, bool table)
{
    if (t.isEmpty())
        return {};
    t.replace(u'\\', QLatin1String("\\\\")).replace(u'"', QLatin1String("\\\"")).replace(u'&', QLatin1String("\\&")).replace(u'\n', u' ');
    if (table)
        t.replace(u'|', QLatin1String("\\|"));
    return QStringLiteral(" \"%1\"").arg(t);
}

struct Inline {
    Mode mode;
    bool oneLine, table; // headings and cells cannot contain newlines

    QString code(const QString &t) const
    {
        if ((table && t.contains(u'|')) || mode.html || t.contains(LineSep) || t.contains(u'\n')) {
            QString e = escapeText(t, table, true);
            return QStringLiteral("<code>%1</code>").arg(e.replace(LineSep, QLatin1String("<br>")));
        }
        int run = 0, best = 0;
        for (QChar c : t)
            best = std::max(best, run = c == u'`' ? run + 1 : 0);
        const QString ticks(best + 1, u'`');
        const bool blank = t.trimmed().isEmpty();
        const bool pad = !blank && (t.startsWith(u'`') || t.endsWith(u'`') || (t.startsWith(u' ') && t.endsWith(u' ')));
        return ticks + (pad ? " " : "") + t + (pad ? " " : "") + ticks;
    }
    QString leaf(const Span &s, bool last) const
    {
        if (s.image)
            return QStringLiteral("![%1](%2%3)").arg(escapeText(s.alt, table, true).replace(u'\n', u' ').replace(LineSep, u' '),
                       escapeUrl(s.src + (s.width > 0 ? QStringLiteral("#width=%1").arg(s.width) : QString()), table), titlePart(s.title, table));
        if ((s.flags & Raw) && !mode.literal)
            return QString(s.text).replace(LineSep, oneLine ? QChar(u' ') : RawNl).replace(Space, QLatin1String("&#32;")).replace(Tab, QLatin1String("&#9;"));
        if (s.flags & Code)
            return code(s.text);
        QString text = s.text, r;
        if ((s.flags & Soft) && !oneLine && !text.isEmpty() && isWs(text[0])) {
            r = QStringLiteral("\n");
            text.remove(0, 1);
        }
        const QStringList parts = text.split(LineSep);
        for (int i = 0; i < parts.size(); i++) {
            if (i)
                r += oneLine || mode.html || (last && i == parts.size() - 1 && parts[i].isEmpty()) ? QStringLiteral("<br>") : QStringLiteral("\\\n");
            r += escapeText(parts[i], table, !s.href.isEmpty());
        }
        return r;
    }
    static QString wrap(const QString &open, const QString &inner, const QString &close) { return inner.isEmpty() ? inner : open + inner + close; }

    // Peel one attribute at a time, outermost first, so neighbours share markers.
    QString emitSpans(const Spans &in, int step, bool last) const
    {
        static const int order[] = {-2, -1, Mark, Under, Strike, Bold, Italic};
        if (step == 7) {
            QString r;
            for (int i = 0; i < in.size(); i++)
                r += leaf(in[i], last && i == in.size() - 1);
            return r;
        }
        const int what = order[step];
        auto key = [&](const Span &s) -> QString {
            if (what == -2)
                return s.href.isEmpty() ? QString() : s.href + u'\n' + (s.image ? QString() : s.title);
            if (s.image)
                return {};
            if (what == -1)
                return s.color;
            return s.flags & what ? QStringLiteral("1") : QString();
        };
        QString r;
        for (int i = 0; i < in.size();) {
            int j = i + 1;
            while (j < in.size() && key(in[j]) == key(in[i]))
                j++;
            const Spans part = in.mid(i, j - i);
            const bool lastPart = last && j == in.size();
            const QString k = key(in[i]);
            if (k.isEmpty()) {
                r += emitSpans(part, step + 1, lastPart);
            } else if (what == -2) {
                static const QRegularExpression plain(QStringLiteral("^https?://[^\\s<>|\\\\&]+$"));
                const Span &s = part[0];
                if (part.size() == 1 && !s.image && !s.flags && s.color.isEmpty() && s.title.isEmpty() && s.text == s.href && plain.match(s.href).hasMatch())
                    r += u'<' + s.href + u'>';
                else
                    r += u'[' + emitSpans(part, step + 1, false) + QStringLiteral("](") + escapeUrl(s.href, table) + titlePart(s.image ? QString() : s.title, table) + u')';
            } else if (what == -1) {
                r += wrap(QStringLiteral("<span style=\"color:%1\">").arg(k), emitSpans(part, step + 1, lastPart), QStringLiteral("</span>"));
            } else if (what == Mark || what == Under) {
                const QString n = what == Mark ? QStringLiteral("mark") : QStringLiteral("u");
                r += wrap(u'<' + n + u'>', emitSpans(part, step + 1, lastPart), QStringLiteral("</") + n + u'>');
            } else if (mode.html) {
                const QString n = what == Bold ? QStringLiteral("b") : what == Italic ? QStringLiteral("i") : QStringLiteral("s");
                r += wrap(u'<' + n + u'>', emitSpans(part, step + 1, lastPart), QStringLiteral("</") + n + u'>');
            } else {
                // Markdown markers may not touch whitespace on the inside.
                Spans core = part;
                QString before, after;
                auto edge = [](const Span &s) { return !s.image && !(s.flags & (Code | Raw)); };
                while (!core.isEmpty() && edge(core.first()) && !core.first().text.isEmpty() && (isWs(core.first().text[0]))) {
                    Span ws = core.first();
                    ws.text = ws.text.left(1);
                    ws.flags &= ~(Bold | Italic | Strike);
                    before += leaf(ws, false);
                    core.first().text.remove(0, 1);
                    core.first().flags &= ~Soft;
                    if (core.first().text.isEmpty())
                        core.removeFirst();
                }
                while (!core.isEmpty() && edge(core.last()) && !core.last().text.isEmpty() && isWs(core.last().text.back())) {
                    Span ws = core.last();
                    if (ws.text.size() > 1)
                        ws.flags &= ~Soft;
                    ws.text = ws.text.right(1);
                    ws.flags &= ~(Bold | Italic | Strike);
                    after.prepend(leaf(ws, false));
                    core.last().text.chop(1);
                    if (core.last().text.isEmpty())
                        core.removeLast();
                }
                const QString d = what == Bold ? QStringLiteral("**") : what == Italic ? QStringLiteral("*") : QStringLiteral("~~");
                r += before + wrap(d, emitSpans(core, step + 1, lastPart && after.isEmpty()), d) + after;
            }
            i = j;
        }
        return r;
    }
};

// Whitespace at a line edge is dropped by Markdown, so spell it out.
Spans protectEdges(Spans in)
{
    struct Ref { int s, c; };
    QVector<Ref> line;
    auto flush = [&] {
        auto fix = [&](const Ref &r) {
            QChar &c = in[r.s].text[r.c];
            if (c != u' ' && c != u'\t')
                return false;
            c = c == u' ' ? Space : Tab;
            return true;
        };
        int a = 0, b = line.size() - 1;
        while (a <= b && line[a].s >= 0 && fix(line[a]))
            a++;
        while (b >= a && line[b].s >= 0 && fix(line[b]))
            b--;
        line.clear();
    };
    for (int s = 0; s < in.size(); s++) {
        if (in[s].image || (in[s].flags & Code)) {
            line << Ref{-1, 0};
            continue;
        }
        for (int c = 0; c < in[s].text.size(); c++) {
            if (in[s].flags & Raw)
                line << (in[s].text[c] == LineSep ? Ref{-1, 0} : Ref{s, c}); // keep the layout inside HTML
            else if (in[s].text[c] == LineSep || (c == 0 && (in[s].flags & Soft)))
                flush();
            else
                line << Ref{s, c};
        }
    }
    flush();
    return in;
}

QString escapeLineStarts(const QString &t)
{
    static const QRegularExpression mark(QStringLiteral("^([-+=|:>]|#{1,6}(?=\\s|$|&))"));
    static const QRegularExpression num(QStringLiteral("^(\\d{1,9})([.)])"));
    QStringList lines = t.split(u'\n');
    for (QString &l : lines) {
        l.replace(mark, QStringLiteral("\\\\1"));
        l.replace(num, QStringLiteral("\\1\\\\2"));
    }
    return lines.join(u'\n');
}

QString render(const Spans &spans, Mode mode, bool oneLine, bool table)
{
    const Inline w{mode, oneLine, table};
    QString r = w.emitSpans(normalized(protectEdges(spans)), 0, true);
    if (!table)
        r = escapeLineStarts(r);
    if (oneLine && !table && r.endsWith(u'#')) { // would be read as a closing heading marker
        int slashes = 0;
        while (slashes + 1 < r.size() && r[r.size() - 2 - slashes] == u'\\')
            slashes++;
        if (slashes % 2 == 0)
            r.insert(r.size() - 1, u'\\');
    }
    // A "!" is escaped in case a link follows; at the very end nothing does.
    if (!spans.isEmpty() && !(spans.last().flags & (Code | Raw)) && !spans.last().image && r.endsWith(QLatin1String("\\!")) && !r.endsWith(QLatin1String("\\\\!")))
        r.remove(r.size() - 2, 1);
    return r.replace(RawNl, u'\n');
}

// Same characters with the same meaning; emphasis on whitespace is invisible, so it is ignored.
bool equivalent(const Spans &a, const Spans &b)
{
    auto flat = [](const Spans &in) {
        QVector<Span> r;
        for (const Span &s : in) {
            if (s.image) {
                r << s;
                continue;
            }
            for (int i = 0; i < s.text.size(); i++) {
                Span c = s;
                c.text = s.text[i];
                if (i)
                    c.flags &= ~Soft;
                if (isWs(s.text[i]))
                    c.flags &= ~(Bold | Italic | Strike | Raw);
                r << c;
            }
        }
        return r;
    };
    const auto x = flat(a), y = flat(b);
    if (x.size() != y.size())
        return false;
    for (int i = 0; i < x.size(); i++) {
        const Span &p = x[i], &q = y[i];
        if (p.image != q.image || p.href != q.href)
            return false;
        if (p.image ? (p.src != q.src || p.width != q.width || p.alt != q.alt) : (p.text != q.text || p.flags != q.flags || p.color != q.color))
            return false;
    }
    return true;
}

QString inlineMarkdown(const Spans &spans, int heading, bool table)
{
    if (spans.isEmpty())
        return {};
    QString r;
    const Spans clean = normalized(spans);
    for (Mode mode : {Mode{false, false}, Mode{false, true}, Mode{true, false}, Mode{true, true}}) {
        r = render(clean, mode, heading > 0 || table, table);
        // Read it back. If Markdown's rules bite, fall back to a plainer spelling.
        const Blocks back = fromMarkdown(table ? u'|' + r + QStringLiteral("|\n|-|\n") : heading ? QString(heading, u'#') + u' ' + r : r);
        if (back.size() != 1)
            continue;
        Spans want = clean;
        if (mode.literal)
            for (Span &s : want)
                s.flags &= ~Raw;
        if (heading || table)
            for (Span &s : want)
                s.flags &= ~Soft;
        const Block &b = back[0];
        if (table ? b.type == Block::Table && b.rows.size() == 1 && b.rows[0].size() == 1 && equivalent(want, b.rows[0][0])
                  : b.type == (heading ? Block::Heading : Block::Para) && equivalent(want, b.spans))
            return r;
    }
    return r;
}

QString codeFence(const Block &b)
{
    const QChar c = b.lang.contains(u'`') ? u'~' : u'`';
    int run = 0, best = 2;
    for (QChar x : b.code)
        best = std::max(best, run = x == c ? run + 1 : 0);
    const QString f(best + 1, c);
    QString lang = b.lang;
    lang.replace(u'\n', u' ').replace(u'\\', QLatin1String("\\\\")).replace(u'&', QLatin1String("\\&"));
    return f + lang + u'\n' + b.code + u'\n' + f;
}

QString tableText(const Block &b)
{
    int cols = 1;
    for (const auto &r : b.rows)
        cols = std::max(cols, int(r.size()));
    QStringList lines;
    for (int r = 0; r < b.rows.size(); r++) {
        QString l = QStringLiteral("|");
        for (int c = 0; c < cols; c++)
            l += u' ' + (c < b.rows[r].size() ? inlineMarkdown(b.rows[r][c], 0, true) : QString()) + QStringLiteral(" |");
        lines << l;
        if (r == 0) {
            QString d = QStringLiteral("|");
            for (int c = 0; c < cols; c++) {
                const int a = c < b.align.size() ? b.align[c] : 0;
                d += a == 1 ? QStringLiteral(":--|") : a == 2 ? QStringLiteral(":-:|") : a == 3 ? QStringLiteral("--:|") : QStringLiteral("---|");
            }
            lines << d;
        }
    }
    return lines.join(u'\n');
}

}

QString toMarkdown(const Blocks &blocks)
{
    struct Level { int listId, width; bool ordered, alt; };
    QVector<Level> stack;
    QString out;
    int quote = 0;
    bool wroteAny = false, prevInList = false, prevHtml = false;
    auto bare = [](const Block &b) { return b.type == Block::Para && b.spans.isEmpty() && !b.quote && !b.level; };

    // Can this item start a list directly under a line of text?
    auto joins = [](const Block &b) { return !(b.type == Block::Para && b.spans.isEmpty()) && (!b.ordered || b.number == 1); };

    for (int i = 0; i < blocks.size(); i++) {
        const Block &b = blocks[i];
        if (bare(b)) {
            // An empty paragraph is one more blank line. The first in an otherwise empty note is implied.
            stack.clear();
            quote = 0;
            prevInList = false;
            bool allBare = !wroteAny;
            for (int k = i; allBare && k < blocks.size(); k++)
                allBare = bare(blocks[k]);
            if (!(allBare && i == blocks.size() - 1))
                out += u'\n';
            continue;
        }
        if (b.quote != quote) {
            stack.clear();
            prevInList = false;
        }
        const QString qp = QStringLiteral("> ").repeated(b.quote);
        QString first, rest;
        bool tight = false;
        if (b.item && b.level > 0) {
            const int eff = std::min(b.level, int(stack.size()) + 1);
            bool fresh = stack.size() < eff;
            bool alt = false;
            if (!fresh) {
                stack.resize(eff);
                if (stack.last().listId != b.listId) {
                    alt = stack.last().ordered == b.ordered ? !stack.last().alt : false;
                    fresh = true;
                    stack.removeLast();
                }
            }
            if (fresh)
                stack << Level{b.listId, 0, b.ordered, alt};
            Level &l = stack.last();
            const QString marker = b.ordered ? QString::number(std::clamp(b.number, 0, 999999999)) + (l.alt ? u')' : u'.') + u' '
                                             : (l.alt ? QStringLiteral("* ") : QStringLiteral("- "));
            l.width = marker.size();
            int in = 0;
            for (int k = 0; k + 1 < stack.size(); k++)
                in += stack[k].width;
            first = QString(in, u' ') + marker + (b.check >= 0 && b.type == Block::Para ? (b.check ? QStringLiteral("[x] ") : QStringLiteral("[ ] ")) : QString());
            rest = QString(in + l.width, u' ');
            tight = prevInList && (!fresh || joins(b));
        } else {
            stack.resize(std::min(b.level, int(stack.size())));
            int in = 0;
            for (const Level &l : stack)
                in += l.width;
            first = rest = QString(in, u' ');
        }

        QString body;
        switch (b.type) {
        case Block::Divider: body = first.endsWith(QLatin1String("* ")) ? QStringLiteral("---") : QStringLiteral("***"); break;
        case Block::CodeBlock: body = codeFence(b); break;
        case Block::Table: body = tableText(b); break;
        case Block::Heading: {
            const int n = std::clamp(b.heading, 1, 6);
            const QString text = inlineMarkdown(b.spans, n, false);
            body = QString(n, u'#') + (text.isEmpty() ? QString() : u' ' + text);
            break;
        }
        case Block::Para: {
            body = inlineMarkdown(b.spans, 0, false);
            if (body.isEmpty()) {
                // An empty item cannot be followed by a blank line, so give it a body when the next block needs one.
                bool next = false;
                if (i + 1 < blocks.size() && blocks[i + 1].quote == b.quote && blocks[i + 1].level > 0) {
                    const Block &f = blocks[i + 1];
                    next = !f.item || (f.level > b.level && !joins(f));
                }
                if (!b.item || next || b.level == 0)
                    body = QStringLiteral("<br>");
            }
            break;
        }
        }

        if (wroteAny) {
            if (!tight || prevHtml) { // an HTML block only ends at a blank line
                const QString sep = QString(u'>').repeated(0) + QStringLiteral("> ").repeated(std::min(quote, b.quote)).trimmed();
                out += sep + u'\n';
            }
        }
        const QStringList lines = body.split(u'\n');
        for (int k = 0; k < lines.size(); k++) {
            QString l = qp + (k ? rest : first) + lines[k];
            if (lines[k].isEmpty()) // no trailing blanks on otherwise empty lines
                while (l.endsWith(u' '))
                    l.chop(1);
            out += l + u'\n';
        }
        wroteAny = true;
        prevHtml = body.startsWith(u'<');
        quote = b.quote;
        prevInList = !stack.isEmpty();
    }
    return out;
}

}
