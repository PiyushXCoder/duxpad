#include "controller.h"
#include "safety.h"
#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QMimeData>
#include <QMouseEvent>
#include <QQuickItem>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTextDocumentFragment>
#include <QUrl>
#include <QtMath>

using namespace dux;

namespace {
struct Busy {
    int &n;
    explicit Busy(int &v) : n(v) { n++; }
    ~Busy() { n--; }
};
struct Edit { // one undo step
    QTextCursor c;
    explicit Edit(const QTextCursor &k) : c(k) { c.beginEditBlock(); }
    ~Edit() { c.endEditBlock(); }
};
const char MarkdownMime[] = "text/markdown";
const char OwnMime[] = "application/x-duxpad-markdown";

void setChar(QTextCharFormat &f, const QString &name, bool on)
{
    if (name == u"bold") f.setFontWeight(on ? QFont::Bold : QFont::Normal);
    else if (name == u"italic") f.setFontItalic(on);
    else if (name == u"underline") f.setFontUnderline(on);
    else if (name == u"strike") f.setFontStrikeOut(on);
    else if (name == u"code") f.setProperty(P_CodeSpan, on);
    else if (name == u"mark") f.setProperty(P_Mark, on);
}
bool hasChar(const QTextCharFormat &f, const QString &name)
{
    const int flags = spanOf(QString(), f).flags;
    return flags & (name == u"bold" ? Bold : name == u"italic" ? Italic : name == u"underline" ? Under : name == u"strike" ? Strike : name == u"code" ? Code : Mark);
}
bool isListish(const QTextBlock &b) { return b.isValid() && levelOf(b) > 0; }
bool ordered(const QTextList *l) { return l && l->format().style() <= QTextListFormat::ListDecimal; }
}

int DocumentController::clamp(int p) const { return m_doc ? std::clamp(p, 0, m_doc->characterCount() - 1) : 0; }

void DocumentController::setTextDocument(QQuickTextDocument *d)
{
    if (m_quick == d)
        return;
    if (m_doc)
        m_doc->disconnect(this);
    delete m_styler;
    if (m_quick && m_quick->parent())
        m_quick->parent()->removeEventFilter(this);
    m_quick = d;
    if (d && d->parent())
        d->parent()->installEventFilter(this);
    m_doc = d ? d->textDocument() : nullptr;
    m_typed.clear();
    if (m_doc) {
        m_doc->setIndentWidth(24);
        m_styler = new Styler(m_doc);
        connect(m_doc, &QTextDocument::contentsChange, this, &DocumentController::onContentsChange);
        connect(m_doc, &QTextDocument::contentsChanged, this, &DocumentController::ensureLayout);
    }
    setLook(m_look);
    emit textDocumentChanged();
}

// Qt 6.12 can leave blocks without lines after an undo, and painting an image in such a block
// crashes inside Qt Quick. Runs after every change, before the next frame.
void DocumentController::ensureLayout()
{
    if (m_layoutCheck || !m_doc)
        return;
    m_layoutCheck = true;
    auto complete = [this] {
        m_doc->documentLayout()->documentSize(); // finish any lazy layout first
        for (QTextBlock b = m_doc->begin(); b.isValid(); b = b.next())
            if (b.layout()->lineCount() == 0)
                return false;
        return true;
    };
    if (!complete())
        m_doc->markContentsDirty(0, m_doc->characterCount());
    m_layoutCheck = false;
}

void DocumentController::setCursorPosition(int p)
{
    if (m_cursor == p)
        return;
    m_cursor = p;
    if (m_hasPending && p != m_pendingPos)
        m_hasPending = false;
    emit cursorMoved();
    scheduleState();
}
void DocumentController::setSelStart(int p)
{
    m_selStart = p;
    scheduleState();
}
void DocumentController::setSelEnd(int p)
{
    m_selEnd = p;
    scheduleState();
}

void DocumentController::setLook(const QVariantMap &l)
{
    m_look = l;
    const QColor line = l.value(QStringLiteral("line")).value<QColor>();
    if (line.isValid())
        tableLine() = line;
    if (m_styler) {
        Look &k = m_styler->look;
        auto color = [&](const char *n, QColor &c) {
            const QColor v = l.value(QLatin1String(n)).value<QColor>();
            if (v.isValid())
                c = v;
        };
        color("text", k.text);
        color("link", k.link);
        color("dim", k.dim);
        color("codeText", k.codeText);
        color("codeBg", k.codeBg);
        color("mark", k.mark);
        color("found", k.found);
        if (!l.value(QStringLiteral("mono")).toString().isEmpty())
            k.mono = l.value(QStringLiteral("mono")).toString();
        if (l.value(QStringLiteral("size")).toInt() > 0)
            k.size = l.value(QStringLiteral("size")).toInt();
        Busy busy(m_busy);
        m_styler->rehighlight();
        recolorTables();
    }
    emit lookChanged();
}

// Table borders are part of the document, so changing them is an edit that Qt records. Undo history
// matters more than a line's colour: a note that has some gets the new colour when next loaded.
void DocumentController::recolorTables()
{
    if (m_doc->isUndoAvailable() || m_doc->isRedoAvailable())
        return;
    QList<QTextTable *> stale;
    QList<QTextFrame *> frames{m_doc->rootFrame()};
    while (!frames.isEmpty()) {
        QTextFrame *f = frames.takeLast();
        frames += f->childFrames();
        if (auto *t = qobject_cast<QTextTable *>(f); t && t->format().borderBrush() != QBrush(tableLine()))
            stale += t;
    }
    if (stale.isEmpty())
        return;
    const bool modified = m_doc->isModified();
    m_doc->setUndoRedoEnabled(false);
    for (QTextTable *t : std::as_const(stale)) {
        QTextTableFormat f = t->format();
        f.setBorderBrush(tableLine());
        t->setFormat(f);
    }
    m_doc->setUndoRedoEnabled(true);
    m_doc->setModified(modified);
}

QString DocumentController::query() const { return m_styler ? m_styler->query : QString(); }
void DocumentController::setQuery(const QString &q)
{
    if (!m_styler || m_styler->query == q)
        return;
    m_styler->query = q;
    Busy busy(m_busy);
    m_styler->rehighlight();
    emit queryChanged();
}

// ---- load and save

void DocumentController::load(const QString &text, bool plain)
{
    if (!m_doc)
        return;
    {
        Busy busy(m_busy);
        m_typed.clear();
        m_hasPending = false;
        m_plain = plain;
        m_front.clear();
        m_crlf = text.contains(QLatin1String("\r\n"));
        QString t = text;
        if (m_crlf)
            t.replace(QLatin1String("\r\n"), QLatin1String("\n"));
        if (m_styler)
            m_styler->plain = plain;
        m_doc->setUndoRedoEnabled(false);
        m_doc->clear();
        QTextCursor c(m_doc);
        c.beginEditBlock();
        if (plain) {
            c.insertText(t.replace(u'\n', QChar::ParagraphSeparator));
        } else {
            static const QRegularExpression front(QStringLiteral("\\A---[ \\t]*\\n(?:[^\\n]*\\n)*?---[ \\t]*(?:\\n|\\z)"));
            const auto m = front.match(t);
            if (m.hasMatch() && m.captured(0).contains(u':')) {
                m_front = m.captured(0);
                t.remove(0, m_front.size());
            }
            imagePixels() = qCeil(960 * qGuiApp->devicePixelRatio()); // the expanded panel, on the sharpest screen
            imageFolder() = m_folder;
            dux::insertBlocks(c, fromMarkdown(t), true);
        }
        c.endEditBlock();
        m_doc->setUndoRedoEnabled(true);
        m_doc->setModified(false);
    }
    // Paint only what is visible. Qt does this by itself for long plain text but not for rich text.
    if (auto *item = qobject_cast<QQuickItem *>(m_quick ? m_quick->parent() : nullptr))
        item->setFlag(QQuickItem::ItemObservesViewport, true);
    emit loaded();
    emit cursorRequested(0);
    updateState();
}

QString DocumentController::save()
{
    flush();
    if (!m_doc)
        return {};
    QString t;
    if (m_plain) {
        t = m_doc->toRawText();
        t.replace(QChar::ParagraphSeparator, u'\n');
    } else {
        t = m_front + toMarkdown(fromDocument(m_doc));
    }
    if (m_crlf)
        t.replace(u'\n', QLatin1String("\r\n"));
    return t;
}

QString DocumentController::title() const
{
    QString line;
    if (!m_doc || m_plain)
        return line;
    for (QTextBlock b = m_doc->begin(); b.isValid(); b = b.next()) {
        QString t = b.text();
        t.replace(LineSep, u' ').remove(QChar::ObjectReplacementCharacter);
        t = t.trimmed();
        if (t.isEmpty())
            continue;
        if (b.blockFormat().headingLevel())
            return t.left(80);
        if (line.isEmpty())
            line = t.left(80);
    }
    return line;
}

// ---- helpers

QTextCursor DocumentController::at(int pos) const
{
    QTextCursor c(m_doc);
    c.setPosition(clamp(pos));
    return c;
}
QTextCursor DocumentController::cursor() const
{
    QTextCursor c(m_doc);
    if (m_selStart != m_selEnd) {
        c.setPosition(clamp(m_selStart));
        c.setPosition(clamp(m_selEnd), QTextCursor::KeepAnchor);
    } else {
        c.setPosition(clamp(m_cursor));
    }
    return c;
}
void DocumentController::finish(const QTextCursor &c)
{
    m_repair = true;
    emit cursorRequested(c.position());
    emit edited();
    updateState();
    scheduleState();
}

QVector<QTextBlock> DocumentController::selectedBlocks() const
{
    QVector<QTextBlock> r;
    const QTextCursor c = cursor();
    QTextBlock b = m_doc->findBlock(c.selectionStart());
    const int end = c.selectionEnd();
    for (; b.isValid() && (b.position() < end || r.isEmpty()); b = b.next())
        r << b;
    return r;
}
bool DocumentController::canStyleBlocks(const QTextBlock &b) const { return !m_plain && !QTextCursor(b).currentTable(); }

void DocumentController::plainBlock(const QTextBlock &b, bool keepQuote)
{
    Block p;
    p.quote = keepQuote ? quoteOf(b) : 0;
    QTextCursor c(b);
    c.setBlockFormat(blockFormat(p));
}

// Puts a block in the neighbouring list of the same kind and depth, or starts a new one.
void DocumentController::joinList(const QTextBlock &b, bool ord, int level, int check)
{
    QTextList *found = nullptr;
    for (int dir : {-1, 1}) {
        for (QTextBlock n = dir < 0 ? b.previous() : b.next(); !found && isListish(n) && quoteOf(n) == quoteOf(b) && !QTextCursor(n).currentTable(); n = dir < 0 ? n.previous() : n.next()) {
            const int l = levelOf(n);
            if (l < level)
                break;
            if (l == level && n.textList()) {
                if (ordered(n.textList()) == ord)
                    found = n.textList();
                break;
            }
        }
    }
    Block k;
    k.quote = quoteOf(b);
    k.item = true;
    k.level = level;
    k.check = check;
    QTextCursor c(b);
    c.setBlockFormat(blockFormat(k));
    if (found)
        found->add(b);
    else
        c.createList(listFormat(ord, level));
}

QTextCharFormat DocumentController::typingFormat() const
{
    if (m_hasPending && m_pendingPos == m_cursor)
        return m_pending;
    QTextCharFormat f = at(m_cursor).charFormat();
    if (f.isImageFormat())
        return {};
    return f;
}

// Deleting lines can leave list items deeper than their parent, or continuations without an item.
// Pull them back to what can be saved, as part of the edit that caused it.
void DocumentController::repair()
{
    m_repair = false;
    if (m_plain || !m_doc)
        return;
    struct Fix { int pos, level; bool item; };
    QVector<Fix> fixes;
    int depth = 0, quote = 0;
    for (QTextBlock b = m_doc->begin(); b.isValid(); b = b.next()) {
        const int level = levelOf(b);
        if (QTextCursor(b).currentTable()) {
            depth = 0;
            if (level)
                fixes << Fix{b.position(), 0, false};
            continue;
        }
        if (quoteOf(b) != quote)
            depth = 0;
        quote = quoteOf(b);
        const bool item = b.textList();
        const int want = item ? std::clamp(level, 1, depth + 1) : std::min(level, depth);
        const bool stray = item && b.blockFormat().marker() != QTextBlockFormat::MarkerType::NoMarker && b.blockFormat().headingLevel();
        if (want != level || stray)
            fixes << Fix{b.position(), want, item};
        depth = want;
    }
    if (fixes.isEmpty())
        return;
    Busy busy(m_busy);
    QTextCursor edit(m_doc);
    if (m_doc->isUndoAvailable())
        edit.joinPreviousEditBlock();
    else
        edit.beginEditBlock();
    for (const Fix &f : std::as_const(fixes)) {
        const QTextBlock b = m_doc->findBlock(f.pos);
        const auto m = b.blockFormat().marker();
        if (f.item && !b.blockFormat().headingLevel() && !isCode(b) && !isDivider(b)) {
            joinList(b, ordered(b.textList()), f.level, m == QTextBlockFormat::MarkerType::NoMarker ? -1 : m == QTextBlockFormat::MarkerType::Checked);
        } else {
            QTextBlockFormat n = b.blockFormat();
            n.clearProperty(QTextFormat::ObjectIndex);
            n.setMarker(QTextBlockFormat::MarkerType::NoMarker);
            n.setIndent(f.item ? 0 : f.level);
            QTextCursor(b).setBlockFormat(n);
        }
    }
    edit.endEditBlock();
}

// ---- reacting to typing done by the TextEdit itself

void DocumentController::onContentsChange(int pos, int removed, int added)
{
    if (m_busy)
        return;
    m_repair = m_repair || removed > 0;
    emit edited();
    scheduleState();
    if (m_plain || added <= 0 || added > 64)
        return;
    Typed t{pos, added, false, {}, false, false};
    if (m_hasPending && m_pendingPos == pos) {
        t.hasFormat = true;
        t.format = m_pending;
        m_hasPending = false;
    } else if (pos > 0) {
        const QTextCharFormat before = at(pos).charFormat(), after = at(pos + added + 1).charFormat();
        t.dropMarks = before.hasProperty(P_Soft) || before.hasProperty(P_Raw);
        t.dropLink = before.isAnchor() && !(after.isAnchor() && after.anchorHref() == before.anchorHref() && at(pos + added).block() == at(pos).block() && !at(pos + added).atBlockEnd());
    }
    m_typed << t;
    if (m_typed.size() == 1)
        QMetaObject::invokeMethod(this, &DocumentController::processTyped, Qt::QueuedConnection);
}

void DocumentController::processTyped()
{
    const auto typed = std::exchange(m_typed, {});
    if (!m_doc || m_plain || typed.isEmpty())
        return;
    Busy busy(m_busy);
    for (const Typed &t : typed) {
        QTextCursor c = at(t.pos);
        c.setPosition(clamp(t.pos + t.len), QTextCursor::KeepAnchor);
        if (!c.hasSelection())
            continue;
        if (t.hasFormat) {
            c.joinPreviousEditBlock();
            c.setCharFormat(t.format);
            c.endEditBlock();
        } else if (t.dropLink || t.dropMarks) {
            QTextCharFormat f = c.charFormat();
            if (t.dropLink) {
                f.clearProperty(QTextFormat::IsAnchor);
                f.clearProperty(QTextFormat::AnchorHref);
                f.clearProperty(QTextFormat::TextToolTip);
            }
            f.clearProperty(P_Soft);
            f.clearProperty(P_Raw);
            c.joinPreviousEditBlock();
            c.setCharFormat(f);
            c.endEditBlock();
        }
    }
    const Typed &last = typed.last();
    const int end = last.pos + last.len;
    if (m_selStart == m_selEnd && m_cursor == end && at(end - 1).block() == at(end).block()) {
        const QTextBlock b = at(end).block();
        if (!isCode(b)) {
            const QChar ch = m_doc->characterAt(end - 1);
            if (ch == u' ') {
                autoLink(end - 1);
                typedShortcut(end);
            } else {
                inlineShortcut(end);
            }
        }
    }
    updateState();
}

// "# ", "- ", "1. ", "[] ", "> " at the start of a plain paragraph.
bool DocumentController::typedShortcut(int end)
{
    const QTextBlock b = at(end).block();
    if (!canStyleBlocks(b) || b.blockFormat().headingLevel())
        return false;
    const QString typed = b.text().left(end - b.position());
    static const QRegularExpression num(QStringLiteral("^(\\d{1,4})[.)] $"));
    const bool inList = b.textList();
    int heading = 0, check = -1, start = 1;
    enum { None, Head, Bullet, Number, Check, Quote } what = None;
    if (typed == u"# " || typed == u"## " || typed == u"### ") what = Head, heading = typed.size() - 1;
    else if (typed == u"- " || typed == u"* " || typed == u"+ ") what = Bullet;
    else if (typed == u"[] " || typed == u"[ ] ") what = Check, check = 0;
    else if (typed == u"[x] " || typed == u"[X] ") what = Check, check = 1;
    else if (typed == u"> ") what = Quote;
    else if (const auto m = num.match(typed); m.hasMatch()) what = Number, start = m.captured(1).toInt();
    if (what == None || (inList && what != Check))
        return false;
    if (isListish(b) && !inList)
        return false;
    QTextCursor c(b);
    Edit edit(c);
    c.setPosition(end, QTextCursor::KeepAnchor);
    c.removeSelectedText();
    if (what == Head) {
        Block h;
        h.type = Block::Heading;
        h.heading = heading;
        h.quote = quoteOf(b);
        c.setBlockFormat(blockFormat(h));
    } else if (what == Quote) {
        Block q;
        q.quote = std::min(quoteOf(b) + 1, 5);
        c.setBlockFormat(blockFormat(q));
    } else if (inList) {
        QTextBlockFormat f;
        f.setMarker(check ? QTextBlockFormat::MarkerType::Checked : QTextBlockFormat::MarkerType::Unchecked);
        c.mergeBlockFormat(f);
    } else {
        joinList(b, what == Number, 1, check);
        if (what == Number && start != 1 && b.textList() && b.textList()->count() == 1)
            b.textList()->setFormat(listFormat(true, 1, start));
    }
    emit cursorRequested(c.position());
    return true;
}

// **bold**, *italic*, ~~strike~~, `code` once the closing mark is typed.
bool DocumentController::inlineShortcut(int end)
{
    struct Rule { QRegularExpression re; const char *name; int len; };
    static const Rule rules[] = {
        {QRegularExpression(QStringLiteral("(?<!\\*)\\*\\*([^\\s*](?:[^*]*[^\\s*])?)\\*\\*$")), "bold", 2},
        {QRegularExpression(QStringLiteral("(?<![*\\w])\\*([^\\s*](?:[^*]*[^\\s*])?)\\*$")), "italic", 1},
        {QRegularExpression(QStringLiteral("(?<!~)~~([^\\s~](?:[^~]*[^\\s~])?)~~$")), "strike", 2},
        {QRegularExpression(QStringLiteral("(?<!`)`([^`]+)`$")), "code", 1},
    };
    const QChar ch = m_doc->characterAt(end - 1);
    if (ch != u'*' && ch != u'~' && ch != u'`')
        return false;
    const QTextBlock b = at(end).block();
    const QString text = b.text().left(end - b.position());
    if (hasChar(at(end - 1).charFormat(), QStringLiteral("code")))
        return false;
    for (const Rule &r : rules) {
        const auto m = r.re.match(text);
        if (!m.hasMatch())
            continue;
        const int from = b.position() + m.capturedStart(0);
        const QTextCharFormat outside = at(from + 1).charFormat();
        QTextCursor c = at(end);
        Edit edit(c);
        c.setPosition(end - r.len);
        c.setPosition(end, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        c.setPosition(from);
        c.setPosition(from + r.len, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        c.setPosition(from);
        c.setPosition(end - 2 * r.len, QTextCursor::KeepAnchor);
        QTextCharFormat f;
        setChar(f, QLatin1String(r.name), true);
        c.mergeCharFormat(f);
        const int stop = end - 2 * r.len;
        emit cursorRequested(stop);
        m_pending = outside;
        m_pendingPos = stop;
        m_hasPending = true;
        return true;
    }
    return false;
}

void DocumentController::autoLink(int end)
{
    static const QRegularExpression url(QStringLiteral("(?:^|[\\s(])(https?://[^\\s<>]+[^\\s<>.,;:!?)'\"])$"));
    const QTextBlock b = at(end).block();
    if (m_plain || isCode(b))
        return;
    const auto m = url.match(b.text().left(end - b.position()));
    if (!m.hasMatch())
        return;
    QTextCursor c = at(b.position() + m.capturedStart(1));
    c.setPosition(b.position() + m.capturedEnd(1), QTextCursor::KeepAnchor);
    if (c.charFormat().isAnchor() || hasChar(c.charFormat(), QStringLiteral("code")))
        return;
    Edit edit(c);
    QTextCharFormat f;
    f.setAnchor(true);
    f.setAnchorHref(m.captured(1));
    c.mergeCharFormat(f);
}

// ---- keys

bool DocumentController::handleKey(int key, int modifiers)
{
    if (!m_doc)
        return false;
    const bool shift = modifiers & Qt::ShiftModifier, ctrl = modifiers & Qt::ControlModifier, alt = modifiers & Qt::AltModifier;
    if (alt || (modifiers & Qt::MetaModifier))
        return false;
    if (ctrl) {
        flush();
        switch (key) {
        case Qt::Key_Z: shift ? redo() : undo(); return true;
        case Qt::Key_Y: redo(); return true;
        case Qt::Key_C: copy(false); return true;
        case Qt::Key_X: copy(true); return true;
        case Qt::Key_V: paste(shift); return true;
        }
        if (m_plain)
            return false;
        switch (key) {
        case Qt::Key_B: toggleFormat(QStringLiteral("bold")); return true;
        case Qt::Key_I: toggleFormat(QStringLiteral("italic")); return true;
        case Qt::Key_U: toggleFormat(QStringLiteral("underline")); return true;
        case Qt::Key_E: toggleFormat(QStringLiteral("code")); return true;
        case Qt::Key_0: setBlock(QStringLiteral("text")); return true;
        case Qt::Key_1: setBlock(QStringLiteral("h1")); return true;
        case Qt::Key_2: setBlock(QStringLiteral("h2")); return true;
        case Qt::Key_3: setBlock(QStringLiteral("h3")); return true;
        }
        if (shift) {
            switch (key) {
            case Qt::Key_S: toggleFormat(QStringLiteral("strike")); return true;
            case Qt::Key_H: toggleFormat(QStringLiteral("mark")); return true;
            case Qt::Key_7: case Qt::Key_Ampersand: setBlock(QStringLiteral("number")); return true;
            case Qt::Key_8: case Qt::Key_Asterisk: setBlock(QStringLiteral("bullet")); return true;
            case Qt::Key_9: case Qt::Key_ParenLeft: setBlock(QStringLiteral("check")); return true;
            }
        }
    }
    if (m_plain)
        return false;
    flush();
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return enter(cursor(), shift, ctrl);
    case Qt::Key_Backspace:
        return !ctrl && backspace(cursor());
    case Qt::Key_Delete: {
        const QTextCursor c = cursor();
        // Joining a line with a table would tear the table apart.
        return !c.hasSelection() && c.atBlockEnd() && (c.currentTable() ? c.block() == c.currentTable()->cellAt(c).lastCursorPosition().block()
                                                                       : c.block().next().isValid() && QTextCursor(c.block().next()).currentTable());
    }
    case Qt::Key_Tab: return !ctrl && tab(cursor(), shift);
    case Qt::Key_Backtab: return !ctrl && tab(cursor(), true);
    }
    return false;
}

bool DocumentController::enter(QTextCursor c, bool shift, bool ctrl)
{
    Busy busy(m_busy);
    m_hasPending = false;
    QTextTable *t = c.currentTable();
    if (t) {
        if (shift) {
            Edit edit(c);
            c.insertText(QString(LineSep));
            finish(c);
            return true;
        }
        const QTextTableCell cell = t->cellAt(c);
        if (ctrl || cell.row() + 1 >= t->rows())
            c.setPosition(t->lastPosition() + 1);
        else
            c = t->cellAt(cell.row() + 1, cell.column()).lastCursorPosition();
        emit cursorRequested(c.position());
        return true;
    }
    if (!c.hasSelection())
        autoLink(c.position());
    Edit edit(c);
    if (c.hasSelection())
        c.removeSelectedText();
    const QTextBlock b = c.block();
    const bool empty = b.length() <= 1;
    auto fresh = [&](const QTextBlockFormat &f) { c.insertBlock(f, QTextCharFormat()); };

    if (isCode(b)) {
        const bool last = !isCode(b.next()) || b.next().blockFormat().intProperty(P_CodeId) != b.blockFormat().intProperty(P_CodeId);
        const bool first = !isCode(b.previous()) || b.previous().blockFormat().intProperty(P_CodeId) != b.blockFormat().intProperty(P_CodeId);
        if (ctrl) { // leave the code block
            c.movePosition(QTextCursor::EndOfBlock);
            QTextBlock e = b;
            while (isCode(e.next()) && e.next().blockFormat().intProperty(P_CodeId) == b.blockFormat().intProperty(P_CodeId))
                e = e.next();
            c.setPosition(e.position() + e.length() - 1);
            Block p;
            p.quote = quoteOf(b);
            fresh(blockFormat(p));
        } else if (empty && last && !first && b.previous().length() <= 1) { // two empty lines end it
            QTextCursor k(b.previous());
            plainBlock(b);
            k.movePosition(QTextCursor::NextBlock, QTextCursor::KeepAnchor);
            k.removeSelectedText();
            plainBlock(k.block());
            c.setPosition(k.position());
        } else {
            QTextBlockFormat f = b.blockFormat();
            if (b.textList()) {
                f.clearProperty(QTextFormat::ObjectIndex);
                f.setIndent(levelOf(b));
            }
            QString lead = b.text().left(c.positionInBlock());
            if (b.text().trimmed().isEmpty() && !empty) { // leave no stray indentation behind
                c.movePosition(QTextCursor::StartOfBlock);
                c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
                c.removeSelectedText();
                lead.clear();
            }
            fresh(f);
            int n = 0;
            while (n < lead.size() && lead[n].isSpace())
                n++;
            c.insertText(lead.left(n));
        }
        finish(c);
        return true;
    }
    if (shift) {
        c.insertText(QString(LineSep), typingFormat());
        finish(c);
        return true;
    }
    static const QRegularExpression fence(QStringLiteral("^```\\s*([\\w+#.-]*)$"));
    if (const auto m = fence.match(b.text()); m.hasMatch() && c.atBlockEnd() && !isListish(b)) {
        c.select(QTextCursor::BlockUnderCursor);
        c.setPosition(b.position());
        c.setPosition(b.position() + b.length() - 1, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        Block k;
        k.type = Block::CodeBlock;
        k.quote = quoteOf(b);
        k.lang = m.captured(1);
        QTextBlockFormat f = blockFormat(k);
        f.setProperty(P_CodeId, newCodeId());
        c.setBlockFormat(f);
        finish(c);
        return true;
    }
    if (!isListish(b) && !b.blockFormat().headingLevel() && (b.text() == u"---" || b.text() == u"***")) {
        c.setPosition(b.position());
        c.setPosition(b.position() + b.length() - 1, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        Block d;
        d.type = Block::Divider;
        d.quote = quoteOf(b);
        c.setBlockFormat(blockFormat(d));
        Block p;
        p.quote = d.quote;
        fresh(blockFormat(p));
        finish(c);
        return true;
    }
    if (b.textList() && empty) { // an empty item steps out
        const int level = levelOf(b);
        if (level > 1)
            joinList(b, ordered(b.textList()), level - 1, b.blockFormat().marker() == QTextBlockFormat::MarkerType::NoMarker ? -1 : 0);
        else
            plainBlock(b);
        finish(c);
        return true;
    }
    if (empty && (isListish(b) || quoteOf(b))) {
        plainBlock(b, isListish(b));
        finish(c);
        return true;
    }
    if (isDivider(b) || b.blockFormat().headingLevel()) {
        Block p;
        p.quote = quoteOf(b);
        p.level = b.textList() ? 0 : levelOf(b);
        if (b.blockFormat().headingLevel() && c.atBlockStart() && !empty) { // open a line above
            const QTextBlockFormat h = b.blockFormat();
            c.insertBlock(h);
            QTextCursor above(c.block().previous());
            above.setBlockFormat(blockFormat(p));
        } else {
            fresh(blockFormat(p));
        }
        finish(c);
        return true;
    }
    QTextCharFormat f = c.charFormat();
    if (f.isImageFormat())
        f = QTextCharFormat();
    f.clearProperty(QTextFormat::IsAnchor);
    f.clearProperty(QTextFormat::AnchorHref);
    f.clearProperty(QTextFormat::TextToolTip);
    f.clearProperty(P_CodeSpan);
    f.clearProperty(P_Soft);
    f.clearProperty(P_Raw);
    c.insertBlock(b.blockFormat(), f);
    if (c.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked) {
        QTextBlockFormat open;
        open.setMarker(QTextBlockFormat::MarkerType::Unchecked);
        c.mergeBlockFormat(open);
    }
    finish(c);
    return true;
}

bool DocumentController::backspace(QTextCursor c)
{
    if (c.hasSelection() || !c.atBlockStart())
        return false;
    const QTextBlock b = c.block();
    if (QTextTable *t = c.currentTable())
        return b == t->cellAt(c).firstCursorPosition().block(); // never leak out of a cell
    Busy busy(m_busy);
    const bool firstCode = isCode(b) && (!isCode(b.previous()) || b.previous().blockFormat().intProperty(P_CodeId) != b.blockFormat().intProperty(P_CodeId));
    if (isListish(b) || b.blockFormat().headingLevel() || quoteOf(b) || isDivider(b) || firstCode) {
        Edit edit(c);
        if (b.textList() && levelOf(b) > 1)
            joinList(b, ordered(b.textList()), levelOf(b) - 1, b.blockFormat().marker() == QTextBlockFormat::MarkerType::NoMarker ? -1 : b.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked);
        else
            plainBlock(b, isListish(b) || b.blockFormat().headingLevel() || firstCode);
        finish(c);
        return true;
    }
    if (b.previous().isValid() && QTextCursor(b.previous()).currentTable()) {
        emit cursorRequested(b.position() - 1);
        return true;
    }
    if (b.previous().isValid() && isDivider(b.previous())) {
        Edit edit(c);
        plainBlock(b.previous());
        c.deletePreviousChar();
        finish(c);
        return true;
    }
    return false;
}

bool DocumentController::tab(QTextCursor c, bool back)
{
    Busy busy(m_busy);
    if (QTextTable *t = c.currentTable()) {
        const QTextTableCell cell = t->cellAt(c);
        int i = cell.row() * t->columns() + cell.column() + (back ? -1 : 1);
        if (i < 0)
            return true;
        if (i >= t->rows() * t->columns()) {
            Edit edit(c);
            QVector<Qt::Alignment> al;
            for (int k = 0; k < t->columns(); k++)
                al << t->cellAt(0, k).firstCursorPosition().blockFormat().alignment();
            t->appendRows(1);
            for (int k = 0; k < t->columns(); k++) {
                QTextCursor n = t->cellAt(t->rows() - 1, k).firstCursorPosition();
                n.setBlockFormat(t->cellAt(0, k).firstCursorPosition().blockFormat());
                n.setBlockCharFormat(QTextCharFormat());
            }
            emit edited();
        }
        const QTextTableCell next = t->cellAt(i / t->columns(), i % t->columns());
        emit selectionRequested(next.firstPosition(), next.lastPosition());
        return true;
    }
    if (isListish(c.block())) {
        indentList(back ? -1 : 1);
        return true;
    }
    if (back)
        return true;
    if (c.hasSelection())
        return true;
    Edit edit(c);
    c.insertText(isCode(c.block()) ? QStringLiteral("    ") : QStringLiteral("\t"));
    finish(c);
    return true;
}

void DocumentController::undo()
{
    if (!m_doc || !m_doc->isUndoAvailable())
        return;
    Busy busy(m_busy);
    m_typed.clear();
    m_hasPending = false;
    QTextCursor c = cursor();
    const QTextCursor before = c; // follows the text as it changes
    m_doc->undo(&c);
    if (before.currentTable() && !c.currentTable())
        c = before; // stay in the table rather than jump past it
    finish(c);
    m_repair = false;
}
void DocumentController::redo()
{
    if (!m_doc || !m_doc->isRedoAvailable())
        return;
    Busy busy(m_busy);
    m_typed.clear();
    m_hasPending = false;
    QTextCursor c = cursor();
    const QTextCursor before = c; // follows the text as it changes
    m_doc->redo(&c);
    if (before.currentTable() && !c.currentTable())
        c = before; // stay in the table rather than jump past it
    finish(c);
    m_repair = false;
}

// ---- formatting

void DocumentController::toggleFormat(const QString &name)
{
    if (!m_doc || m_plain)
        return;
    const QTextCursor c = cursor();
    if (!c.hasSelection()) {
        if (isCode(c.block()))
            return;
        QTextCharFormat f = typingFormat();
        setChar(f, name, !hasChar(f, name));
        m_pending = f;
        m_pendingPos = m_cursor;
        m_hasPending = true;
        updateState();
        return;
    }
    const bool on = !m_state.value(name).toBool();
    QTextCharFormat f;
    setChar(f, name, on);
    Busy busy(m_busy);
    QTextCursor k = c;
    {
        Edit edit(k);
        k.mergeCharFormat(f);
    }
    emit edited();
    updateState();
}

void DocumentController::setColor(const QString &color)
{
    if (!m_doc || m_plain)
        return;
    QTextCursor c = cursor();
    auto apply = [&](QTextCharFormat f) {
        if (color.isEmpty())
            f.clearProperty(P_Color);
        else
            f.setProperty(P_Color, QColor(color).name());
        return f;
    };
    if (!c.hasSelection()) {
        m_pending = apply(typingFormat());
        m_pendingPos = m_cursor;
        m_hasPending = true;
        updateState();
        return;
    }
    Busy busy(m_busy);
    {
        Edit edit(c);
        if (!color.isEmpty()) {
            QTextCharFormat f;
            f.setProperty(P_Color, QColor(color).name());
            c.mergeCharFormat(f);
        } else { // a property can only be removed piece by piece
            const int a = c.selectionStart(), e = c.selectionEnd();
            for (int p = a; p < e; p++) {
                QTextCursor k = at(p);
                k.setPosition(p + 1, QTextCursor::KeepAnchor);
                if (k.charFormat().hasProperty(P_Color))
                    k.setCharFormat(apply(k.charFormat()));
            }
        }
    }
    emit edited();
    updateState();
}

void DocumentController::clearFormat()
{
    QTextCursor c = cursor();
    if (!m_doc || m_plain || !c.hasSelection())
        return;
    Busy busy(m_busy);
    {
        Edit edit(c);
        const int a = c.selectionStart(), e = c.selectionEnd();
        for (int p = a; p < e; p++) {
            QTextCursor k = at(p);
            k.setPosition(p + 1, QTextCursor::KeepAnchor);
            const QTextCharFormat f = k.charFormat();
            if (f.isImageFormat() || m_doc->characterAt(p) == QChar::ParagraphSeparator || f.isEmpty())
                continue;
            QTextCharFormat n;
            if (f.isAnchor()) {
                n.setAnchor(true);
                n.setAnchorHref(f.anchorHref());
            }
            k.setCharFormat(n);
        }
    }
    emit edited();
    updateState();
}

void DocumentController::setBlock(const QString &kind)
{
    if (!m_doc || m_plain)
        return;
    auto blocks = selectedBlocks();
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [&](const QTextBlock &b) { return !canStyleBlocks(b); }), blocks.end());
    if (blocks.isEmpty())
        return;
    Busy busy(m_busy);
    QTextCursor c = cursor();
    const int from = m_selStart, to = m_selEnd;
    {
        Edit edit(c);
        const int heading = kind.size() == 2 && kind[0] == u'h' ? kind[1].digitValue() : 0;
        const bool list = kind == u"bullet" || kind == u"number" || kind == u"check";
        auto is = [&](const QTextBlock &b) {
            if (heading) return b.blockFormat().headingLevel() == heading;
            if (kind == u"quote") return quoteOf(b) > 0;
            if (kind == u"code") return isCode(b);
            if (list) return b.textList() && ordered(b.textList()) == (kind == u"number") && (b.blockFormat().marker() != QTextBlockFormat::MarkerType::NoMarker) == (kind == u"check");
            return false;
        };
        const bool off = std::all_of(blocks.begin(), blocks.end(), is);
        const int codeId = newCodeId();
        for (const QTextBlock &b : std::as_const(blocks)) {
            QTextCursor k(b);
            if (off || kind == u"text") {
                plainBlock(b, kind != u"quote" && kind != u"text");
            } else if (heading || kind == u"code") {
                Block n;
                n.quote = quoteOf(b);
                n.type = heading ? Block::Heading : Block::CodeBlock;
                n.heading = heading;
                QTextBlockFormat f = blockFormat(n);
                if (!heading) {
                    f.setProperty(P_CodeId, codeId);
                    k.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
                    const QString text = k.selectedText().remove(QChar::ObjectReplacementCharacter);
                    if (k.hasSelection())
                        k.insertText(text, QTextCharFormat());
                }
                k.setBlockFormat(f);
            } else if (kind == u"quote") {
                if (isListish(b) || isCode(b)) {
                    QTextBlockFormat f;
                    f.setProperty(P_Quote, 1);
                    f.setLeftMargin(16 + (isCode(b) ? 10 : 0));
                    k.mergeBlockFormat(f);
                } else {
                    Block n;
                    n.quote = 1;
                    k.setBlockFormat(blockFormat(n));
                }
            } else if (list) {
                joinList(b, kind == u"number", std::max(1, b.textList() ? levelOf(b) : 1), kind == u"check" ? 0 : -1);
            }
        }
    }
    if (from == to)
        emit cursorRequested(clamp(c.position()));
    m_repair = true;
    emit edited();
    updateState();
    scheduleState();
}

void DocumentController::indentList(int by)
{
    if (!m_doc || m_plain)
        return;
    struct Item { QTextBlock b; bool item, ord; int level, check; };
    QVector<Item> items;
    auto add = [&](const QTextBlock &b) {
        const auto m = b.blockFormat().marker();
        items << Item{b, b.textList() != nullptr, ordered(b.textList()), levelOf(b), m == QTextBlockFormat::MarkerType::NoMarker ? -1 : m == QTextBlockFormat::MarkerType::Checked};
    };
    for (const QTextBlock &b : selectedBlocks())
        if (isListish(b) && canStyleBlocks(b))
            add(b);
    if (items.isEmpty())
        return;
    const int base = items.first().level;
    for (QTextBlock b = items.last().b.next(); isListish(b) && (levelOf(b) > base || (levelOf(b) == base && !b.textList())); b = b.next())
        add(b); // children come along
    if (by > 0) {
        QTextBlock p = items.first().b.previous();
        while (isListish(p) && !p.textList())
            p = p.previous();
        if (!isListish(p) || levelOf(p) < base || base >= 8)
            return; // nothing to nest under
    }
    Busy busy(m_busy);
    QTextCursor c = cursor();
    {
        Edit edit(c);
        for (const Item &i : std::as_const(items)) {
            const int level = i.level + by;
            if (level < 1) {
                plainBlock(i.b);
            } else if (i.item) {
                joinList(i.b, i.ord, level, i.check);
            } else {
                QTextBlockFormat f;
                f.setIndent(level);
                QTextCursor(i.b).mergeBlockFormat(f);
            }
        }
    }
    if (!c.hasSelection())
        emit cursorRequested(c.position());
    m_repair = true;
    emit edited();
    updateState();
    scheduleState();
}

void DocumentController::insertDivider()
{
    QTextCursor c = cursor();
    if (!m_doc || !canStyleBlocks(c.block()) || isCode(c.block()))
        return;
    c.clearSelection();
    Busy busy(m_busy);
    {
        Edit edit(c);
        Block d, p;
        d.type = Block::Divider;
        d.quote = p.quote = quoteOf(c.block());
        if (c.block().length() <= 1) {
            c.setBlockFormat(blockFormat(d));
        } else {
            c.movePosition(QTextCursor::EndOfBlock);
            c.insertBlock(blockFormat(d), QTextCharFormat());
        }
        c.insertBlock(blockFormat(p), QTextCharFormat());
    }
    finish(c);
}

// ---- tables

void DocumentController::insertTable(int rows, int columns)
{
    QTextCursor c = cursor();
    if (!m_doc || !canStyleBlocks(c.block()) || isCode(c.block()))
        return;
    c.clearSelection();
    Busy busy(m_busy);
    int target = 0;
    {
        Edit edit(c);
        const QTextBlock b = c.block();
        Block t;
        t.type = Block::Table;
        t.quote = quoteOf(b);
        for (int r = 0; r < std::clamp(rows, 1, 50); r++)
            t.rows << QVector<Spans>(std::clamp(columns, 1, 20));
        const QTextBlock before = b.previous();
        if (b.length() <= 1 && before.isValid() && !QTextCursor(before).currentTable() && !isListish(b)) {
            // Use up the empty line instead of leaving it above the table.
            const QTextBlockFormat keep = before.blockFormat();
            QTextCursor k(m_doc);
            k.setPosition(before.position() + before.length() - 1);
            k.setPosition(b.position(), QTextCursor::KeepAnchor);
            k.removeSelectedText();
            k.setBlockFormat(keep);
            c.setPosition(k.position());
        } else {
            c.movePosition(QTextCursor::EndOfBlock);
        }
        const int start = c.position();
        dux::insertBlocks(c, {t}, false);
        target = start + 1;
    }
    QTextCursor cell = at(target);
    finish(cell);
}

void DocumentController::tableAction(const QString &a)
{
    QTextCursor c = cursor();
    QTextTable *t = m_doc ? c.currentTable() : nullptr;
    if (!t || m_plain)
        return;
    const QTextTableCell cell = t->cellAt(c);
    int row = cell.row(), col = cell.column();
    Busy busy(m_busy);
    Edit *edit = new Edit(c);
    auto fixCells = [&] { // new cells copy formats from their neighbours; keep only the alignment
        QVector<QTextBlockFormat> f;
        for (int k = 0; k < t->columns(); k++) {
            QTextBlockFormat n;
            for (int r = 0; r < t->rows(); r++) {
                const QTextBlockFormat o = t->cellAt(r, k).firstCursorPosition().blockFormat();
                if (o.hasProperty(QTextFormat::BlockAlignment)) {
                    n.setAlignment(o.alignment());
                    break;
                }
            }
            f << n;
        }
        for (int r = 0; r < t->rows(); r++)
            for (int k = 0; k < t->columns(); k++) {
                QTextCursor n = t->cellAt(r, k).firstCursorPosition();
                if (n.blockFormat() != f[k])
                    n.setBlockFormat(f[k]);
            }
    };
    bool gone = false;
    if (a == u"rowAbove") t->insertRows(row, 1);
    else if (a == u"rowBelow") t->insertRows(++row, 1);
    else if (a == u"columnLeft" || a == u"columnRight") {
        if (a == u"columnRight")
            col++;
        t->insertColumns(col, 1);
        for (int r = 0; r < t->rows(); r++)
            t->cellAt(r, col).firstCursorPosition().setBlockFormat(QTextBlockFormat());
    } else if (a == u"removeRow" && t->rows() > 1) {
        t->removeRows(row, 1);
        row = std::min(row, t->rows() - 1);
    } else if (a == u"removeColumn" && t->columns() > 1) {
        t->removeColumns(col, 1);
        col = std::min(col, t->columns() - 1);
    } else if (a == u"left" || a == u"center" || a == u"right") {
        for (int r = 0; r < t->rows(); r++) {
            QTextBlockFormat f;
            f.setAlignment(a == u"left" ? Qt::AlignLeft : a == u"center" ? Qt::AlignHCenter : Qt::AlignRight);
            t->cellAt(r, col).firstCursorPosition().mergeBlockFormat(f);
        }
    } else if (a.startsWith(u"remove")) {
        const int start = t->firstPosition() - 1;
        t->removeRows(0, t->rows());
        c.setPosition(clamp(start));
        gone = true;
    }
    if (!gone) {
        fixCells();
        c = t->cellAt(row, col).lastCursorPosition();
    }
    delete edit;
    finish(c);
}

// ---- links

QVariantMap DocumentController::linkAt(int position) const
{
    if (!m_doc || m_plain)
        return {};
    const QTextBlock b = m_doc->findBlock(clamp(position));
    QVariantMap r;
    int start = -1, end = -1;
    QString href;
    for (auto it = b.begin(); !it.atEnd(); ++it) {
        const QTextFragment f = it.fragment();
        const QString h = f.charFormat().isAnchor() ? f.charFormat().anchorHref() : QString();
        if (!h.isEmpty() && h == href && end == f.position()) {
            end += f.length();
        } else {
            if (start >= 0 && position >= start && position <= end)
                break;
            href = h;
            start = h.isEmpty() ? -1 : f.position();
            end = h.isEmpty() ? -1 : f.position() + f.length();
        }
    }
    if (start < 0 || position < start || position > end)
        return {};
    return {{QStringLiteral("href"), href}, {QStringLiteral("start"), start}, {QStringLiteral("end"), end},
            {QStringLiteral("text"), b.text().mid(start - b.position(), end - start)}};
}

void DocumentController::setLink(int start, int end, const QString &href, const QString &text)
{
    if (!m_doc || m_plain || href.trimmed().isEmpty())
        return;
    QString url = href.trimmed();
    static const QRegularExpression domain(QStringLiteral("^(www\\.|[\\w-]+(\\.[\\w-]+)*\\.[a-z]{2,}(/|$))"), QRegularExpression::CaseInsensitiveOption);
    if (!url.contains(u':') && !url.startsWith(u'/') && !url.startsWith(u'#') && !url.startsWith(u'.') && domain.match(url).hasMatch() && !url.endsWith(QLatin1String(".md")))
        url.prepend(QLatin1String("https://"));
    Busy busy(m_busy);
    QTextCursor c = at(start);
    c.setPosition(clamp(end), QTextCursor::KeepAnchor);
    if (isCode(c.block()))
        return;
    {
        Edit edit(c);
        QTextCharFormat f;
        f.setAnchor(true);
        f.setAnchorHref(url);
        if (c.hasSelection() && (text.isEmpty() || c.selectedText() == text)) {
            c.mergeCharFormat(f);
            c.setPosition(clamp(end));
        } else {
            QTextCharFormat full = c.hasSelection() ? at(start + 1).charFormat() : typingFormat();
            if (full.isImageFormat())
                full = QTextCharFormat();
            full.merge(f);
            c.insertText(text.isEmpty() ? url : text, full);
        }
    }
    finish(c);
}

void DocumentController::removeLink(int position)
{
    const QVariantMap l = linkAt(position);
    if (l.isEmpty())
        return;
    Busy busy(m_busy);
    QTextCursor c = at(position);
    {
        Edit edit(c);
        const QTextBlock b = m_doc->findBlock(l.value(QStringLiteral("start")).toInt());
        QVector<QTextFragment> parts;
        for (auto it = b.begin(); !it.atEnd(); ++it)
            if (it.fragment().position() >= l.value(QStringLiteral("start")).toInt() && it.fragment().position() < l.value(QStringLiteral("end")).toInt())
                parts << it.fragment();
        QVector<QPair<int, int>> ranges;
        for (const auto &f : parts)
            ranges << qMakePair(f.position(), f.length());
        for (const auto &r : ranges) {
            QTextCursor k = at(r.first);
            k.setPosition(r.first + r.second, QTextCursor::KeepAnchor);
            QTextCharFormat f = k.charFormat();
            f.clearProperty(QTextFormat::IsAnchor);
            f.clearProperty(QTextFormat::AnchorHref);
            f.clearProperty(QTextFormat::TextToolTip);
            k.setCharFormat(f);
        }
    }
    finish(c);
}

// ---- images

bool DocumentController::saveImage(const QByteArray &data, const QString &ext, QString *rel)
{
    if (m_assets.isEmpty() || !QDir().mkpath(m_assets)) {
        emit imageFailed(QStringLiteral("The images folder is not available"));
        return false;
    }
    const QString name = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().left(20)) + u'.' + ext;
    const QString path = m_assets + u'/' + name;
    if (!QFile::exists(path)) {
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
            emit imageFailed(QStringLiteral("Could not save the image"));
            return false;
        }
    }
    *rel = QDir(m_folder).relativeFilePath(path);
    return true;
}

void DocumentController::placeImage(const QString &rel)
{
    imageFolder() = m_folder;
    Busy busy(m_busy);
    QTextCursor c = cursor();
    {
        Edit edit(c);
        if (c.hasSelection())
            c.removeSelectedText();
        Span s;
        s.image = true;
        s.src = rel;
        insertSpans(c, {s});
    }
    m_pending = QTextCharFormat();
    m_pendingPos = c.position();
    m_hasPending = true;
    finish(c);
}

bool DocumentController::insertImageFile(const QString &pathOrUrl)
{
    if (!m_doc || m_plain || isCode(cursor().block()))
        return false;
    const QString path = pathOrUrl.startsWith(QLatin1String("file:")) ? QUrl(pathOrUrl).toLocalFile() : pathOrUrl;
    if (!isSafeImage(path)) {
        emit imageFailed(QStringLiteral("Not an image Duxpad can use"));
        return false;
    }
    QImageReader reader(path);
    const QString ext = QString::fromLatin1(reader.format());
    if (ext.isEmpty() || !reader.canRead()) {
        emit imageFailed(QStringLiteral("Not an image Duxpad can read"));
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024 * 1024) {
        emit imageFailed(QStringLiteral("Could not read the image"));
        return false;
    }
    QString rel;
    if (!saveImage(f.readAll(), ext == u"jpeg" ? QStringLiteral("jpg") : ext, &rel))
        return false;
    placeImage(rel);
    return true;
}

QVariantMap DocumentController::imageInfo(int position) const
{
    if (!m_doc || position < 0 || position >= m_doc->characterCount() - 1)
        return {};
    const QTextCharFormat cf = at(position + 1).charFormat();
    if (!cf.isImageFormat() || m_doc->characterAt(position) != QChar::ObjectReplacementCharacter)
        return {};
    const QTextBlock b = m_doc->findBlock(position);
    const QRectF br = m_doc->documentLayout()->blockBoundingRect(b);
    const QTextLayout *l = b.layout();
    const int rel = position - b.position();
    const QTextLine line = l ? l->lineForTextPosition(rel) : QTextLine();
    if (!line.isValid())
        return {};
    const double x0 = line.cursorToX(rel), x1 = line.cursorToX(rel + 1);
    const QTextImageFormat f = cf.toImageFormat();
    const QString src = f.name();
    imageFolder() = m_folder;
    const QString file = imagePath(src);
    const QSize natural = isPlainFile(file) ? QImageReader(file).size() : QSize();
    const double w = std::abs(x1 - x0);
    const double h = natural.isValid() && natural.width() > 0 ? w * natural.height() / natural.width() : line.ascent();
    return {{QStringLiteral("position"), position}, {QStringLiteral("x"), br.x() + l->position().x() * 0 + std::min(x0, x1)},
            {QStringLiteral("y"), br.y() + line.y() + line.ascent() - h}, {QStringLiteral("width"), w}, {QStringLiteral("height"), h},
            {QStringLiteral("naturalWidth"), natural.width()}, {QStringLiteral("src"), src}, {QStringLiteral("remote"), f.hasProperty(P_Src)}};
}

QVariantMap DocumentController::imageAt(double x, double y) const
{
    if (!m_doc || m_plain)
        return {};
    const int pos = m_doc->documentLayout()->hitTest(QPointF(x, y), Qt::FuzzyHit);
    for (int p : {pos, pos - 1}) {
        const QVariantMap i = imageInfo(p);
        if (!i.isEmpty() && QRectF(i[QStringLiteral("x")].toDouble(), i[QStringLiteral("y")].toDouble(), i[QStringLiteral("width")].toDouble(), i[QStringLiteral("height")].toDouble()).contains(x, y))
            return i;
    }
    return {};
}

int DocumentController::checkboxAt(double x, double y) const
{
    if (!m_doc || m_plain)
        return -1;
    const QTextBlock b = m_doc->findBlock(m_doc->documentLayout()->hitTest(QPointF(x, y), Qt::FuzzyHit));
    if (!b.isValid() || !b.textList() || b.blockFormat().marker() == QTextBlockFormat::MarkerType::NoMarker || !b.layout()->lineCount())
        return -1;
    const QTextLine line = b.layout()->lineAt(0);
    const QPointF origin = m_doc->documentLayout()->blockBoundingRect(b).topLeft() + QPointF(line.cursorToX(0), line.y());
    // The box hangs to the left of the text.
    return QRectF(origin.x() - line.height() - 8, origin.y(), line.height() + 8, line.height()).contains(x, y) ? b.position() : -1;
}

void DocumentController::toggleCheckbox(int position)
{
    QTextCursor c = at(position);
    const auto now = c.blockFormat().marker();
    if (!m_doc || m_plain || now == QTextBlockFormat::MarkerType::NoMarker)
        return;
    Busy busy(m_busy);
    {
        Edit edit(c);
        QTextBlockFormat f;
        f.setMarker(now == QTextBlockFormat::MarkerType::Checked ? QTextBlockFormat::MarkerType::Unchecked : QTextBlockFormat::MarkerType::Checked);
        c.mergeBlockFormat(f);
    }
    finish(cursor()); // the caret stays where it was
}

// Qt toggles checkboxes itself, but on 6.12 its clickable area is shifted onto the first letters.
// Clicks on the box are handled here, and Qt is kept from toggling anywhere.
bool DocumentController::eventFilter(QObject *o, QEvent *e)
{
    if (m_ownRelease || m_plain || (e->type() != QEvent::MouseButtonPress && e->type() != QEvent::MouseButtonRelease && e->type() != QEvent::MouseButtonDblClick && e->type() != QEvent::MouseMove))
        return QObject::eventFilter(o, e);
    auto *m = static_cast<QMouseEvent *>(e);
    if (e->type() == QEvent::MouseMove) {
        if (!m_boxPressed)
            return false;
        m->accept();
        return true;
    }
    if (m->button() != Qt::LeftButton)
        return false;
    if (e->type() != QEvent::MouseButtonRelease) {
        const int box = m->modifiers() == Qt::NoModifier ? checkboxAt(m->position().x(), m->position().y()) : -1;
        m_boxPressed = box >= 0;
        if (!m_boxPressed)
            return false;
        if (auto *item = qobject_cast<QQuickItem *>(o))
            item->forceActiveFocus(Qt::MouseFocusReason);
        toggleCheckbox(box);
        m->accept();
        return true;
    }
    if (m_boxPressed) {
        m_boxPressed = false;
        m->accept();
        return true;
    }
    // Qt toggles only if press and release hit the same item, so report the release elsewhere.
    QMouseEvent away(QEvent::MouseButtonRelease, QPointF(-1e5, -1e5), m->scenePosition(), m->globalPosition(), m->button(), m->buttons(), m->modifiers(), m->pointingDevice());
    m_ownRelease = true;
    QCoreApplication::sendEvent(o, &away);
    m_ownRelease = false;
    m->setAccepted(away.isAccepted());
    return true;
}

void DocumentController::setImageWidth(int position, int width)
{
    if (imageInfo(position).isEmpty())
        return;
    Busy busy(m_busy);
    QTextCursor c = at(position);
    c.setPosition(position + 1, QTextCursor::KeepAnchor);
    QTextImageFormat f = c.charFormat().toImageFormat();
    f.clearProperty(QTextFormat::ImageHeight);
    if (width > 0)
        f.setWidth(std::clamp(width, 16, 10000));
    else
        f.clearProperty(QTextFormat::ImageWidth);
    {
        Edit edit(c);
        c.setCharFormat(f);
    }
    emit edited();
    updateState();
}

// ---- clipboard

void DocumentController::copy(bool cut)
{
    QTextCursor c = cursor();
    if (!m_doc || !c.hasSelection())
        return;
    auto *mime = new QMimeData;
    if (m_plain) {
        mime->setText(c.selectedText().replace(QChar::ParagraphSeparator, u'\n').replace(LineSep, u'\n'));
    } else {
        QTextDocument part;
        QTextCursor k(&part);
        k.insertFragment(c.selection());
        const Blocks blocks = fromDocument(&part);
        const QString md = toMarkdown(blocks);
        const bool rich = blocks.size() > 1 || blocks[0].type != Block::Para || std::any_of(blocks[0].spans.begin(), blocks[0].spans.end(), [](const Span &s) {
            return s.flags || s.image || !s.href.isEmpty() || !s.color.isEmpty();
        });
        QString text = c.selectedText();
        text.replace(QChar::ParagraphSeparator, u'\n').replace(LineSep, u'\n').remove(QChar::ObjectReplacementCharacter);
        text.remove(QChar(0xFDD0)).remove(QChar(0xFDD1));
        mime->setText(text);
        if (rich) {
            mime->setData(QLatin1String(OwnMime), md.toUtf8());
            mime->setData(QLatin1String(MarkdownMime), md.toUtf8());
            QTextDocument html;
            html.setMarkdown(md);
            mime->setHtml(html.toHtml());
        }
    }
    QGuiApplication::clipboard()->setMimeData(mime);
    if (cut) {
        Busy busy(m_busy);
        {
            Edit edit(c);
            c.removeSelectedText();
        }
        finish(c);
    }
}

void DocumentController::paste(bool asPlainText) { pasteMime(QGuiApplication::clipboard()->mimeData(), asPlainText); }

// Pasting in the middle of a line keeps the line; anything bigger becomes its own blocks.
void DocumentController::insertContent(QTextCursor &c, const Blocks &in)
{
    imageFolder() = m_folder;
    Blocks blocks = in;
    if (c.currentTable() || isCode(c.block())) {
        const bool code = isCode(c.block());
        QString text;
        for (const Block &b : std::as_const(blocks)) {
            if (!text.isEmpty())
                text += code ? u'\n' : u' ';
            text += b.type == Block::CodeBlock ? b.code : plainText(b.spans);
            for (const auto &r : b.rows)
                for (const auto &s : r)
                    text += plainText(s) + u' ';
        }
        text.remove(QChar::ObjectReplacementCharacter);
        if (!code) {
            if (blocks.size() == 1 && blocks[0].type == Block::Para)
                insertSpans(c, blocks[0].spans);
            else
                c.insertText(text.replace(u'\n', u' ').replace(LineSep, u' '), QTextCharFormat());
            return;
        }
        const QTextBlockFormat f = c.blockFormat();
        const QStringList lines = text.replace(LineSep, u'\n').split(u'\n');
        for (int i = 0; i < lines.size(); i++) {
            if (i)
                c.insertBlock(f, QTextCharFormat());
            c.insertText(lines[i], QTextCharFormat());
        }
        return;
    }
    auto inlineOnly = [](const Block &b) { return b.type == Block::Para && !b.item && !b.level && !b.quote; };
    if (blocks.size() == 1 && inlineOnly(blocks[0])) {
        insertSpans(c, blocks[0].spans);
        return;
    }
    const bool empty = c.block().length() <= 1 && !isListish(c.block());
    if (!empty) {
        if (inlineOnly(blocks[0])) {
            insertSpans(c, blocks[0].spans);
            blocks.removeFirst();
        }
        if (!c.atBlockEnd()) { // the rest of the line continues after the pasted text
            const QTextBlockFormat f = c.blockFormat();
            c.insertBlock(f);
            c.movePosition(QTextCursor::PreviousBlock);
            c.movePosition(QTextCursor::EndOfBlock);
        }
    }
    // List ids are per call, so pasted lists never merge with existing ones by accident.
    dux::insertBlocks(c, blocks, empty);
}

bool DocumentController::pasteMime(const QMimeData *m, bool asPlainText)
{
    if (!m || !m_doc)
        return false;
    QTextCursor c = cursor();
    const bool code = !m_plain && isCode(c.block());
    QString text = m->text();
    text.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(u'\r', u'\n').remove(QChar(0));

    const auto refuse = [this] {
        emit imageFailed(QStringLiteral("That text has paragraphs too long to edit here"));
        return false;
    };
    if (!m_plain && !asPlainText && !code) {
        if (m->hasFormat(QLatin1String(OwnMime))) {
            const Blocks own = fromMarkdown(QString::fromUtf8(m->data(QLatin1String(OwnMime))));
            if (tooHeavy(own))
                return refuse();
            Busy busy(m_busy);
            {
                Edit edit(c);
                c.removeSelectedText();
                insertContent(c, own);
            }
            finish(c);
            return true;
        }
        for (const QUrl &u : m->urls())
            if (u.isLocalFile() && isSafeImage(u.toLocalFile()) && insertImageFile(u.toLocalFile()))
                text.clear();
        if (m->hasUrls() && text.isEmpty())
            return true;
        const bool officeText = m->hasHtml() && !text.trimmed().isEmpty();
        if (m->hasImage() && !officeText) {
            QByteArray data = m->data(QStringLiteral("image/png"));
            if (data.isEmpty()) {
                const QImage image = qvariant_cast<QImage>(m->imageData());
                QBuffer buffer(&data);
                buffer.open(QIODevice::WriteOnly);
                if (image.isNull() || !image.save(&buffer, "PNG")) {
                    emit imageFailed(QStringLiteral("The clipboard image could not be read"));
                    return false;
                }
            }
            QString rel;
            if (!saveImage(data, QStringLiteral("png"), &rel))
                return false;
            placeImage(rel);
            return true;
        }
        static const QRegularExpression url(QStringLiteral("^https?://\\S+$"));
        if (url.match(text.trimmed()).hasMatch()) {
            const bool sel = c.hasSelection() && c.selectedText().indexOf(QChar::ParagraphSeparator) < 0;
            setLink(sel ? m_selStart : m_cursor, sel ? m_selEnd : m_cursor, text.trimmed(), sel ? c.selectedText() : text.trimmed());
            return true;
        }
        if (m->hasHtml() && !tooHeavyHtml(m->html())) {
            ClosedDocument part;
            part.setHtml(m->html());
            Blocks blocks = fromDocument(&part);
            for (Block &b : blocks) {
                if (b.type == Block::Heading)
                    for (Span &s : b.spans)
                        s.flags &= ~Bold;
                for (int &a : b.align) // HTML cells are always "left"; that is the default anyway
                    a = a == 1 ? 0 : a;
            }
            // Reading it back as Markdown leaves only what a note can hold.
            const Blocks clean = fromMarkdown(toMarkdown(blocks));
            if (tooHeavy(clean))
                return refuse();
            Busy busy(m_busy);
            {
                Edit edit(c);
                c.removeSelectedText();
                insertContent(c, clean);
            }
            finish(c);
            return true;
        }
    }
    if (text.isEmpty())
        return false;
    if (longLine(text))
        return refuse();
    Busy busy(m_busy);
    {
        Edit edit(c);
        c.removeSelectedText();
        if (m_plain) {
            c.insertText(text.replace(u'\n', QChar::ParagraphSeparator));
        } else {
            Blocks blocks;
            for (const QString &line : text.split(u'\n')) {
                Block b;
                Span s;
                s.text = line;
                if (!line.isEmpty())
                    b.spans << s;
                blocks << b;
            }
            if (blocks.size() > 1 && blocks.last().spans.isEmpty())
                blocks.removeLast();
            if (!c.currentTable() && !code) { // stay in the current kind of block
                const QTextBlockFormat f = c.blockFormat().headingLevel() ? blockFormat(Block()) : c.blockFormat();
                for (int i = 0; i < blocks.size(); i++) {
                    if (i)
                        c.insertBlock(f, QTextCharFormat());
                    insertSpans(c, blocks[i].spans);
                }
            } else {
                insertContent(c, blocks);
            }
        }
    }
    finish(c);
    return true;
}

// ---- queries for the UI

QVariantList DocumentController::find(const QString &text) const
{
    QVariantList r;
    if (!m_doc || text.isEmpty())
        return r;
    for (QTextBlock b = m_doc->begin(); b.isValid(); b = b.next()) {
        const QString t = b.text();
        for (int i = t.indexOf(text, 0, Qt::CaseInsensitive); i >= 0; i = t.indexOf(text, i + text.size(), Qt::CaseInsensitive))
            r << b.position() + i;
    }
    return r;
}

QVariantList DocumentController::decorations(double top, double bottom) const
{
    QVariantList out;
    if (!m_doc || m_plain)
        return out;
    const auto *layout = m_doc->documentLayout();
    int codeId = 0, codeAt = -1, quoteAt = -1, quote = 0;
    auto grow = [&](int i, double b) {
        QVariantMap m = out[i].toMap();
        m[QStringLiteral("height")] = b - m[QStringLiteral("y")].toDouble();
        out[i] = m;
    };
    auto add = [&](const char *type, const QRectF &r, double x) {
        out << QVariantMap{{QStringLiteral("type"), QLatin1String(type)}, {QStringLiteral("x"), x}, {QStringLiteral("y"), r.top()}, {QStringLiteral("height"), r.height()}};
        return int(out.size()) - 1;
    };
    for (QTextBlock b = m_doc->begin(); b.isValid(); b = b.next()) {
        const QTextBlockFormat f = b.blockFormat();
        const int q = f.intProperty(P_Quote), id = f.intProperty(P_CodeId);
        const bool divider = f.boolProperty(P_Divider) && b.length() <= 1;
        if (!q && !id && !divider) {
            quote = codeId = 0;
            continue;
        }
        const QRectF r = layout->blockBoundingRect(b);
        if (r.top() > bottom)
            break;
        if (r.bottom() < top) {
            quote = codeId = 0;
            continue;
        }
        if (q && q == quote)
            grow(quoteAt, r.bottom());
        else if (q)
            quoteAt = add("quote", r, 16 * (q - 1));
        quote = q;
        if (id && id == codeId)
            grow(codeAt, r.bottom());
        else if (id)
            codeAt = add("code", r, 16 * q + 24 * levelOf(b));
        codeId = id;
        if (divider)
            add("divider", r, 16 * q);
    }
    return out;
}

QString DocumentController::slashQuery() const
{
    if (!m_doc || m_plain || m_selStart != m_selEnd)
        return {};
    const QTextCursor c = at(m_cursor);
    if (isCode(c.block()) || c.currentTable())
        return {};
    static const QRegularExpression re(QStringLiteral("(?:^|\\s)(/[\\w ]{0,20})$"));
    const auto m = re.match(c.block().text().left(c.positionInBlock()));
    return m.hasMatch() ? m.captured(1) : QString();
}

void DocumentController::removeSlash()
{
    const QString q = slashQuery();
    if (q.isEmpty())
        return;
    Busy busy(m_busy);
    QTextCursor c = at(m_cursor);
    c.setPosition(m_cursor - q.size(), QTextCursor::KeepAnchor);
    {
        Edit edit(c);
        c.removeSelectedText();
    }
    finish(c);
}

// Runs once the edit that caused it is closed, so the repair can join its undo step.
void DocumentController::flush()
{
    processTyped();
    if (m_repair)
        repair();
    updateState();
}

void DocumentController::scheduleState()
{
    if (m_statePending)
        return;
    m_statePending = true;
    QMetaObject::invokeMethod(this, &DocumentController::flush, Qt::QueuedConnection);
}

void DocumentController::updateState()
{
    m_statePending = false;
    if (!m_doc)
        return;
    QVariantMap s;
    const QTextCursor c = cursor();
    const QTextBlock b = c.block();
    static const QStringList names{QStringLiteral("bold"), QStringLiteral("italic"), QStringLiteral("underline"), QStringLiteral("strike"), QStringLiteral("code"), QStringLiteral("mark")};
    if (!m_plain) {
        if (c.hasSelection()) {
            for (const QString &n : names)
                s[n] = true;
            bool any = false;
            QString color;
            const int a = c.selectionStart(), e = c.selectionEnd();
            for (QTextBlock k = m_doc->findBlock(a); k.isValid() && k.position() < e; k = k.next())
                for (auto it = k.begin(); !it.atEnd(); ++it) {
                    const QTextFragment f = it.fragment();
                    if (f.position() >= e || f.position() + f.length() <= a || f.charFormat().isImageFormat())
                        continue;
                    any = true;
                    color = f.charFormat().stringProperty(P_Color);
                    for (const QString &n : names)
                        if (!hasChar(f.charFormat(), n))
                            s[n] = false;
                }
            s[QStringLiteral("color")] = color;
            if (!any)
                for (const QString &n : names)
                    s[n] = false;
        } else {
            const QTextCharFormat f = typingFormat();
            for (const QString &n : names)
                s[n] = hasChar(f, n);
            s[QStringLiteral("color")] = f.stringProperty(P_Color);
        }
        s[QStringLiteral("heading")] = b.blockFormat().headingLevel();
        s[QStringLiteral("quote")] = quoteOf(b) > 0;
        s[QStringLiteral("codeBlock")] = isCode(b);
        s[QStringLiteral("table")] = c.currentTable() != nullptr;
        const bool check = b.textList() && b.blockFormat().marker() != QTextBlockFormat::MarkerType::NoMarker;
        s[QStringLiteral("list")] = !b.textList() ? QString() : check ? QStringLiteral("check") : ordered(b.textList()) ? QStringLiteral("number") : QStringLiteral("bullet");
        s[QStringLiteral("link")] = !linkAt(m_cursor).isEmpty();
    }
    s[QStringLiteral("canUndo")] = m_doc->isUndoAvailable();
    s[QStringLiteral("canRedo")] = m_doc->isRedoAvailable();
    if (s != m_state) {
        m_state = s;
        emit stateChanged();
    }
}
