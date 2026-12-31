#include <QtMath>
#include <QTextBlock>
#include <sys/stat.h>
// Drives the real editor component with real key presses, then hammers it with random edits.
#include "../src/docio.h"
#include "dump.h"
#include <QClipboard>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QQuickView>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>

class TstEditor : public QObject
{
    Q_OBJECT
    QQuickView *view = nullptr;
    QQuickItem *edit = nullptr;
    QObject *ctl = nullptr;
    QTextDocument *doc = nullptr;
    QTemporaryDir dir;

    void load(const QString &md, bool plain = false) { QVERIFY(QMetaObject::invokeMethod(ctl, "load", Q_ARG(QString, md), Q_ARG(bool, plain))); settle(); }
    QString save() { QString r; QMetaObject::invokeMethod(ctl, "save", Q_RETURN_ARG(QString, r)); return r; }
    void settle() { for (int i = 0; i < 3; i++) QCoreApplication::processEvents(); }
    void key(Qt::Key k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(view, k, m); settle(); }
    void type(const QString &t) { for (QChar c : t) { c == '\n' ? QTest::keyClick(view, Qt::Key_Return) : QTest::sendKeyEvent(QTest::Click, view, Qt::Key(c.toUpper().unicode()), c, Qt::NoModifier); settle(); } }
    void put(const QString &before, int off = -1) // cursor after the given text
    {
        const int i = doc->toRawText().indexOf(before);
        QVERIFY2(i >= 0, qPrintable(before));
        edit->setProperty("cursorPosition", i + (off < 0 ? before.size() : off)); settle();
    }
    void select(const QString &t) { const int i = doc->toRawText().indexOf(t); QVERIFY(i >= 0); QMetaObject::invokeMethod(edit, "select", Q_ARG(int, i), Q_ARG(int, i + int(t.size()))); settle(); }
    void call(const char *m, const QString &a) { QVERIFY(QMetaObject::invokeMethod(ctl, m, Q_ARG(QString, a))); settle(); }
    bool state(const char *n) { settle(); return ctl->property("state").toMap().value(n).toBool(); }

    void stepBack(bool redo)
    {
        if (qEnvironmentVariableIsSet("FUZZ_TRACE")) {
            QMetaObject::invokeMethod(ctl, redo ? "redo" : "undo");
            fprintf(stderr, "%s\n%s\n", redo ? "REDO" : "UNDO", qPrintable(doc->toRawText().replace(QChar(0xfdd0), '{').replace(QChar(0xfdd1), '}').replace(QChar(0x2029), '\n')));
            for (QTextBlock q = doc->begin(); q.isValid(); q = q.next())
                if (q.layout()->lineCount() == 0) fprintf(stderr, "NOLINES block %d list %d table %d\n", q.blockNumber(), q.textList() != nullptr, QTextCursor(q).currentTable() != nullptr);
            settle();
            return;
        }
        key(Qt::Key_Z, redo ? Qt::ControlModifier | Qt::ShiftModifier : Qt::KeyboardModifiers(Qt::ControlModifier));
    }

private slots:
    void initTestCase()
    {
        view = new QQuickView;
        view->setResizeMode(QQuickView::SizeRootObjectToView);
        view->resize(480, 700);
        view->setSource(QUrl::fromLocalFile(QStringLiteral(STAGE "/ScrollView.qml")));
        QVERIFY2(view->status() == QQuickView::Ready, qPrintable(view->errors().value(0).toString()));
        edit = view->rootObject()->property("editor").value<QQuickItem *>();
        ctl = edit->property("controller").value<QObject *>();
        doc = edit->property("textDocument").value<QQuickTextDocument *>()->textDocument();
        edit->setProperty("folder", dir.path() + "/notes");
        edit->setProperty("assetsFolder", dir.path() + "/assets");
        view->show();
        view->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(view));
        edit->forceActiveFocus();
    }
    void cleanupTestCase() { delete view; }

    void sampleRoundTrip()
    {
        QFile f(QFINDTESTDATA("samples/everything.md"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString src = QString::fromUtf8(f.readAll());
        load(src);
        QCOMPARE(dump(fromDocument(doc)), dump(fromMarkdown(src)));
        QCOMPARE(save(), toMarkdown(fromMarkdown(src)));
    }
    void typing_data()
    {
        QTest::addColumn<QString>("typed"); QTest::addColumn<QString>("md");
        QTest::newRow("heading") << "# Hi\nyo" << "# Hi\n\nyo\n";
        QTest::newRow("bullets") << "- a\nb\n\nc" << "- a\n- b\n\nc\n";
        QTest::newRow("numbers") << "3. a\nb" << "3. a\n4. b\n";
        QTest::newRow("checks") << "[] a\nb" << "- [ ] a\n- [ ] b\n";
        QTest::newRow("bullet to check") << "- [x] a" << "- [x] a\n";
        QTest::newRow("quote") << "> a\nb\n\nc" << "> a\n>\n> b\n\nc\n";
        QTest::newRow("bold") << "x **b c** d" << "x **b c** d\n";
        QTest::newRow("italic") << "x *b* d" << "x *b* d\n";
        QTest::newRow("strike") << "~~b~~ d" << "~~b~~ d\n";
        QTest::newRow("code") << "`a*b` d" << "`a*b` d\n";
        QTest::newRow("not bold") << "2 * 3 * 4" << "2 \\* 3 \\* 4\n";
        QTest::newRow("fence") << "```js\nlet a\n  b\nc\n\n\nout" << "```js\nlet a\n  b\n  c\n```\n\nout\n";
        QTest::newRow("divider") << "---\na" << "***\n\na\n";
        QTest::newRow("auto link") << "see https://a.b/c now" << "see <https://a.b/c> now\n";
        QTest::newRow("empty lines") << "a\n\nb" << "a\n\n\nb\n";
    }
    void typing()
    {
        QFETCH(QString, typed); QFETCH(QString, md);
        load("");
        type(typed);
        QCOMPARE(save(), md);
    }
    void shortcutUndo()
    {
        load(""); type("# "); QCOMPARE(save(), "#\n"); key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(doc->toRawText(), "# ");
        load(""); type("**b**"); QCOMPARE(save(), "**b**\n"); key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(doc->toRawText(), "**b**"); QVERIFY(save().contains("\\*"));
    }
    void formats_data() { QTest::addColumn<QString>("name"); QTest::addColumn<QString>("md");
        QTest::newRow("bold") << "bold" << "one **two** three\n"; QTest::newRow("italic") << "italic" << "one *two* three\n"; QTest::newRow("underline") << "underline" << "one <u>two</u> three\n";
        QTest::newRow("strike") << "strike" << "one ~~two~~ three\n"; QTest::newRow("code") << "code" << "one `two` three\n"; QTest::newRow("mark") << "mark" << "one <mark>two</mark> three\n"; }
    void formats()
    {
        QFETCH(QString, name); QFETCH(QString, md);
        load("one two three\n"); select("two"); call("toggleFormat", name); QCOMPARE(save(), md); QVERIFY(state(name.toUtf8()));
    }
    void formatsOff()
    {
        for (const char *n : {"bold", "italic", "underline", "strike", "code", "mark"}) {
            load("one two three\n"); select("two"); call("toggleFormat", n); call("toggleFormat", n); QCOMPARE(save(), "one two three\n");
            key(Qt::Key_Z, Qt::ControlModifier); key(Qt::Key_Z, Qt::ControlModifier); QCOMPARE(save(), "one two three\n");
        }
        load("one two three\n"); select("two"); call("setColor", "#ff0000"); QCOMPARE(save(), "one <span style=\"color:#ff0000\">two</span> three\n");
        select("two"); call("setColor", ""); QCOMPARE(save(), "one two three\n");
    }
    void formatWhileTyping()
    {
        load(""); type("a "); key(Qt::Key_B, Qt::ControlModifier); type("bc"); key(Qt::Key_B, Qt::ControlModifier); type(" d");
        QCOMPARE(save(), "a **bc** d\n");
        load("[l](https://x.y)\n"); put("l"); type("m"); QCOMPARE(save(), "[l](https://x.y)m\n");
    }
    void blocks()
    {
        const QList<QPair<QString, QString>> kinds{{"h1", "# t\n"}, {"h2", "## t\n"}, {"h3", "### t\n"}, {"quote", "> t\n"}, {"code", "```\nt\n```\n"}, {"bullet", "- t\n"}, {"number", "1. t\n"}, {"check", "- [ ] t\n"}};
        for (const auto &k : kinds) {
            load("t\n"); call("setBlock", k.first); QCOMPARE(save(), k.second); call("setBlock", k.first); QCOMPARE(save(), "t\n");
            key(Qt::Key_Z, Qt::ControlModifier); QCOMPARE(save(), k.second); key(Qt::Key_Z, Qt::ControlModifier); QCOMPARE(save(), "t\n");
        }
        load("a\n\nb\n\nc\n"); QMetaObject::invokeMethod(edit, "selectAll"); settle(); call("setBlock", "bullet"); QCOMPARE(save(), "- a\n- b\n- c\n");
        call("setBlock", "check"); QCOMPARE(save(), "- [ ] a\n- [ ] b\n- [ ] c\n");
    }
    void nesting()
    {
        load(""); type("- a\nb"); key(Qt::Key_Tab); type("\nc"); key(Qt::Key_Tab); QCOMPARE(save(), "- a\n  - b\n    - c\n");
        put("b"); key(Qt::Key_Backtab); QCOMPARE(save(), "- a\n- b\n  - c\n");
        put("b", 0); key(Qt::Key_Backspace); QCOMPARE(save().trimmed().startsWith("- a\n\nb"), true);
        load("1. a\n"); put("a"); key(Qt::Key_Tab); QCOMPARE(save(), "1. a\n");
        load("- a\n"); put("a"); type("\n"); key(Qt::Key_Tab); type("x\n\n\nout"); QCOMPARE(save(), "- a\n  - x\n\nout\n");
    }
    void hostileContent() // pipes, SVG and web addresses are never opened, and survive saving
    {
        QTemporaryDir d; const QString pipe = d.path() + "/pipe.png"; QCOMPARE(::mkfifo(QFile::encodeName(pipe).constData(), 0600), 0);
        QFile svg(d.path() + "/a.svg"); QVERIFY(svg.open(QIODevice::WriteOnly)); svg.write("<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'/>"); svg.close();
        const QString note = QStringLiteral("![](%1)\n\n![](%2)\n\n![](/dev/zero)\n\n![](http://127.0.0.1:9/x.png)\n").arg(pipe, svg.fileName());
        load(note); view->grabWindow(); QCOMPARE(save(), note);
        load("");
        auto *m = new QMimeData; m->setHtml(QStringLiteral("<style>@import url(file://%1);</style><img src=\"file://%1\"><p>safe</p>").arg(pipe)); QGuiApplication::clipboard()->setMimeData(m);
        key(Qt::Key_V, Qt::ControlModifier); QVERIFY(save().contains("safe"));
        load(""); m = new QMimeData; m->setText(QString(200000, u'x')); QGuiApplication::clipboard()->setMimeData(m); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(save().trimmed(), QString());
    }
    void bigImagesAreShrunk() // in memory only: same size on screen, same note, same file
    {
        QTemporaryDir d; QImage big(4000, 3000, QImage::Format_RGB32); big.fill(Qt::red);
        for (int y = 0; y < 3000; y++) for (int x = 2000; x < 4000; x++) big.setPixel(x, y, 0xff0000ff);
        const QString path = d.path() + "/big one (1).png"; QVERIFY(big.save(path)); big.scaled(400, 300).save(d.path() + "/small.png");
        const QVariant folder = edit->property("folder"); edit->setProperty("folder", d.path());
        const QString note = "![](<big one (1).png>)\n\n![](small.png)\n"; load(note); const QString saved = save(); const QImage shot = view->grabWindow(); load(saved); QCOMPARE(save(), saved);
        auto *doc = edit->property("textDocument").value<QQuickTextDocument *>()->textDocument(); int seen = 0;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) for (auto it = b.begin(); !it.atEnd(); ++it) if (it.fragment().charFormat().isImageFormat()) {
            const QImage i = doc->resource(QTextDocument::ImageResource, doc->baseUrl().resolved(QUrl(it.fragment().charFormat().toImageFormat().name()))).value<QImage>();
            if (seen++ == 0) { QCOMPARE(i.width(), qCeil(960 * qGuiApp->devicePixelRatio())); QCOMPARE(qRound(i.width() / i.devicePixelRatio()), 4000); QCOMPARE(qRound(i.height() / i.devicePixelRatio()), 3000); } }
        QCOMPARE(seen, 2);
        int red = 0, blue = 0; for (int x = 0; x < shot.width(); x++) { const QRgb p = shot.pixel(x, 40); red += qRed(p) > 200 && qBlue(p) < 60; blue += qBlue(p) > 200 && qRed(p) < 60; }
        QVERIFY2(red > 100 && qAbs(red - blue) <= 2, qPrintable(QString("%1 %2").arg(red).arg(blue))); // all of it is drawn
        edit->setProperty("folder", folder); load("");
    }
    void checkboxClick() // on the drawn box, not on the text
    {
        load("- [ ] todo\n- [x] done\n  - [ ] deep\n- plain\n");
        auto rect = [&](const char *word) { put(word); return edit->property("cursorRectangle").toRectF(); };
        auto click = [&](double x, double y) { QTest::mouseClick(view, Qt::LeftButton, {}, QPoint(int(x), int(y))); settle(); QTest::qWait(10); };
        const QRectF todo = rect("todo"), done = rect("done"), deep = rect("deep"), plain = rect("plain");
        const double left = 24; // indent of one level
        // Find the pixels of the drawn box so the test follows what the user sees.
        const QImage shot = view->grabWindow(); const double d = shot.devicePixelRatio(); int lo = 9999, hi = -1;
        for (int x = 0; x < int((left - 1) * d); x++) if (qGray(shot.pixel(x, int(todo.center().y() * d))) < 160) { lo = qMin(lo, x); hi = qMax(hi, x); }
        QVERIFY2(hi > lo, "no box found"); const double box = (lo + hi) / 2 / d;
        put("todo"); const int caret = edit->property("cursorPosition").toInt();
        for (double x : {lo / d + 1, box, hi / d - 1}) { click(x, todo.center().y()); QVERIFY2(save().startsWith("- [x] todo"), qPrintable(QString::number(x))); click(x, todo.center().y()); QVERIFY(save().startsWith("- [ ] todo")); }
        QCOMPARE(edit->property("cursorPosition").toInt(), caret);
        click(box, done.center().y()); QVERIFY(save().contains("- [ ] done")); click(box + left, deep.center().y()); QVERIFY(save().contains("- [x] deep"));
        const QString s = save();
        for (int x = int(left) + 1; x < 90; x += 3) { click(x, todo.center().y()); click(x, plain.center().y()); QTest::qWait(1); }
        click(box, plain.center().y()); QCOMPARE(save(), s); // text clicks never toggle
        key(Qt::Key_Z, Qt::ControlModifier); QVERIFY(save().contains("- [ ] deep"));
        // Selecting by dragging still works.
        QTest::mousePress(view, Qt::LeftButton, {}, QPoint(int(left) + 1, int(todo.center().y()))); for (int x = 30; x < 70; x += 4) QTest::mouseMove(view, QPoint(x, int(todo.center().y()))); QTest::mouseRelease(view, Qt::LeftButton, {}, QPoint(66, int(todo.center().y()))); settle();
        QVERIFY(edit->property("selectedText").toString().startsWith("to")); QTest::mouseMove(view, QPoint(200, 150)); QVERIFY(edit->property("selectedText").toString().size() <= 4);
    }
    void tables()
    {
        load(""); QMetaObject::invokeMethod(ctl, "insertTable", Q_ARG(int, 2), Q_ARG(int, 2)); settle();
        type("a"); key(Qt::Key_Tab); type("b"); key(Qt::Key_Tab); type("c"); key(Qt::Key_Tab); type("d|e"); key(Qt::Key_Tab); type("f");
        QCOMPARE(save(), "| a | b |\n|---|---|\n| c | d\\|e |\n| f |  |\n");
        QVERIFY(state("table"));
        key(Qt::Key_Return); type("after"); QCOMPARE(save(), "| a | b |\n|---|---|\n| c | d\\|e |\n| f |  |\n\nafter\n");
        put("a"); key(Qt::Key_Return); type("X"); QVERIFY2(save().contains("| cX |"), qPrintable(save()));
        put("d|e"); call("tableAction", "center"); QVERIFY2(save().contains("|---|:-:|"), qPrintable(save()));
        call("tableAction", "rowAbove"); call("tableAction", "columnRight"); QCOMPARE(save(), "| a | b |  |\n|---|:-:|---|\n|  |  |  |\n| cX | d\\|e |  |\n| f |  |  |\n\nafter\n");
        call("tableAction", "removeColumn"); call("tableAction", "removeRow"); QCOMPARE(save(), "| a | b |\n|---|:-:|\n| cX | d\\|e |\n| f |  |\n\nafter\n");
        const QString before = save(); call("tableAction", "remove"); QVERIFY(!save().contains("|")); QVERIFY(save().contains("after"));
        key(Qt::Key_Z, Qt::ControlModifier); QCOMPARE(save(), before);
        // keys at the edges must not break it
        put("after", 0); key(Qt::Key_Backspace); QCOMPARE(save(), before); put("a", 0); key(Qt::Key_Backspace); QCOMPARE(save(), before);
        put("b"); key(Qt::Key_Delete); QCOMPARE(save(), before);
        load("top\n\n| a |\n|---|\n| b |\n"); put("top"); key(Qt::Key_Delete); QCOMPARE(save(), "top\n\n| a |\n|---|\n| b |\n");
        QGuiApplication::clipboard()->setText("x\ny | z\n\nw"); put("b"); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(save(), "top\n\n| a |\n|---|\n| bx y \\| z  w |\n");
    }
    void tableTheme() // borders follow the theme without touching the undo history
    {
        auto line = [&] { return QTextCursor(doc->findBlock(doc->toRawText().indexOf("aa"))).currentTable()->format().borderBrush().color(); };
        auto look = [&](const char *c) { edit->setProperty("look", QVariantMap{{"line", QColor(c)}}); settle(); };
        const QString md = "text\n\n| aa | bb |\n| --- | --- |\n| cc | dd |\n";
        look("#ff0000"); load(md); QCOMPARE(line(), QColor("#ff0000")); const QString saved = save();
        look("#00ff00"); QCOMPARE(line(), QColor("#00ff00")); QVERIFY(!state("canUndo")); QCOMPARE(save(), saved);
        put("text"); type("x"); const QString typed = save();
        look("#0000ff"); QCOMPARE(save(), typed); QVERIFY(state("canUndo")); // history is kept
        stepBack(false); QCOMPARE(save(), saved); QVERIFY(!state("canUndo")); QVERIFY(state("canRedo"));
        look("#ff00ff"); QVERIFY(state("canRedo")); stepBack(true); QCOMPARE(save(), typed);
        load(typed); QCOMPARE(line(), QColor("#ff00ff"));
        look("#80808080");
    }
    void links()
    {
        load("go here now\n"); const int i = 3;
        QMetaObject::invokeMethod(ctl, "setLink", Q_ARG(int, i), Q_ARG(int, i + 4), Q_ARG(QString, "example.com"), Q_ARG(QString, "")); settle(); QCOMPARE(save(), "go [here](https://example.com) now\n");
        QVariantMap l; QMetaObject::invokeMethod(ctl, "linkAt", Q_RETURN_ARG(QVariantMap, l), Q_ARG(int, 4)); QCOMPARE(l["text"].toString(), "here");
        QMetaObject::invokeMethod(ctl, "setLink", Q_ARG(int, l["start"].toInt()), Q_ARG(int, l["end"].toInt()), Q_ARG(QString, "https://b.c"), Q_ARG(QString, "there")); settle(); QCOMPARE(save(), "go [there](https://b.c) now\n");
        QMetaObject::invokeMethod(ctl, "removeLink", Q_ARG(int, 5)); settle(); QCOMPARE(save(), "go there now\n");
        QGuiApplication::clipboard()->setText("https://p.q"); select("there"); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(save(), "go [there](https://p.q) now\n");
    }
    void images()
    {
        load("a\n"); put("a"); QImage im(200, 100, QImage::Format_RGB32); im.fill(Qt::red); auto *m = new QMimeData; m->setImageData(im); QGuiApplication::clipboard()->setMimeData(m);
        key(Qt::Key_V, Qt::ControlModifier); const QString md = save(); QVERIFY2(md.startsWith("a![](../assets/") && md.endsWith(".png)\n"), qPrintable(md));
        QCOMPARE(QDir(dir.path() + "/assets").entryList(QDir::Files).size(), 1); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(QDir(dir.path() + "/assets").entryList(QDir::Files).size(), 1);
        QVariantMap info; QMetaObject::invokeMethod(ctl, "imageInfo", Q_RETURN_ARG(QVariantMap, info), Q_ARG(int, 1)); QCOMPARE(info["width"].toInt(), 200); QCOMPARE(info["height"].toInt(), 100);
        QMetaObject::invokeMethod(ctl, "setImageWidth", Q_ARG(int, 1), Q_ARG(int, 80)); settle(); QVERIFY(save().contains("#width=80)")); QVERIFY(save().contains(".png)"));
        const QString s = save(); load(s); QCOMPARE(save(), s);
        QMetaObject::invokeMethod(ctl, "imageInfo", Q_RETURN_ARG(QVariantMap, info), Q_ARG(int, 1)); QCOMPARE(info["width"].toInt(), 80);
        QMetaObject::invokeMethod(ctl, "setImageWidth", Q_ARG(int, 1), Q_ARG(int, 5000)); settle(); QMetaObject::invokeMethod(ctl, "imageInfo", Q_RETURN_ARG(QVariantMap, info), Q_ARG(int, 1)); QVERIFY(info["width"].toInt() <= 480);
        load("![x](https://evil.example/t.png)\n"); QCOMPARE(save(), "![x](https://evil.example/t.png)\n");
    }
    void equalImages() // both copies must be drawn
    {
        QImage im(60, 40, QImage::Format_RGB32); im.fill(Qt::blue); load("");
        for (int i = 0; i < 2; i++) { auto *m = new QMimeData; m->setImageData(im); QGuiApplication::clipboard()->setMimeData(m); key(Qt::Key_V, Qt::ControlModifier); }
        QTest::qWait(60); const QImage shot = view->grabWindow(); const double d = shot.devicePixelRatio();
        QCOMPARE(shot.pixelColor(int(30 * d), int(20 * d)), QColor(Qt::blue)); QCOMPARE(shot.pixelColor(int(90 * d), int(20 * d)), QColor(Qt::blue));
    }
    void resizeGrip()
    {
        load(""); QImage im(200, 100, QImage::Format_RGB32); im.fill(Qt::blue); auto *m = new QMimeData; m->setImageData(im); QGuiApplication::clipboard()->setMimeData(m); key(Qt::Key_V, Qt::ControlModifier);
        QTest::mouseClick(view, Qt::LeftButton, {}, QPoint(60, 50)); QTRY_COMPARE(edit->property("selectedImage").toInt(), 0); QTest::qWait(30);
        QTest::mousePress(view, Qt::LeftButton, {}, QPoint(200, 102)); for (int x = 195; x >= 120; x -= 5) QTest::mouseMove(view, QPoint(x, 90)); QTest::mouseRelease(view, Qt::LeftButton, {}, QPoint(120, 90)); settle();
        QVERIFY2(QRegularExpression("#width=1[12]\\d\\)").match(save()).hasMatch(), qPrintable(save()));
    }
    void copyPaste()
    {
        load("- a **b**\n- c\n\n| x |\n|---|\n| y |\n\nend\n"); QMetaObject::invokeMethod(edit, "selectAll"); settle(); key(Qt::Key_C, Qt::ControlModifier); const QString s = save();
        load(""); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(save(), s);
        auto *m = new QMimeData; m->setHtml("<h2>T</h2><p>a <b>b</b> <a href='https://x.y'>l</a></p><ul><li>i</li></ul><table><tr><td>q</td></tr></table>"); m->setText("T"); QGuiApplication::clipboard()->setMimeData(m);
        load(""); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(save(), "## T\n\na **b** [l](https://x.y)\n\n- i\n\n| q |\n|---|\n");
        QGuiApplication::clipboard()->setText("*x*\n# y"); load(""); key(Qt::Key_V, Qt::ControlModifier); QCOMPARE(save(), "\\*x\\*\n\n\\# y\n");
    }
    void frontMatterAndCrlf()
    {
        load("---\ntitle: a\n---\nhello\n"); QCOMPARE(save(), "---\ntitle: a\n---\nhello\n"); QCOMPARE(doc->toRawText(), "hello");
        load("a\r\n\r\nb\r\n"); QCOMPARE(save(), "a\r\n\r\nb\r\n");
        for (const char *t : {"", "a", "a\n", "\ta  b \n\n\n*x* | \xc2\xa0 y", "a\r\nb\r\n"}) { load(QString::fromUtf8(t), true); QCOMPARE(save(), QString::fromUtf8(t)); }
        load("x\n", true); put("x"); type("# **a** "); QCOMPARE(save(), "x# **a** \n");
    }
    void slash()
    {
        load(""); type("a /tab"); QString q; QMetaObject::invokeMethod(ctl, "slashQuery", Q_RETURN_ARG(QString, q)); QCOMPARE(q, "/tab"); QMetaObject::invokeMethod(ctl, "removeSlash"); settle(); QCOMPARE(doc->toRawText(), "a ");
    }

    void longNote()
    {
        QString md = "# Long\n";
        for (int i = 0; i < (qEnvironmentVariableIntValue("LONG") ?: 1250); i++) md += QStringLiteral("\nParagraph %1 with **bold**, `code` and a [link](https://a.b).\n\n- item\n- [ ] task\n\n> quote\n").arg(i);
        QElapsedTimer t; t.start(); load(md); const qint64 loading = t.elapsed();
        qInfo() << "load" << loading;
        QList<double> ms;
        for (const char *where : {"Paragraph 2 ", "Paragraph 700 ", "Paragraph 1249 "}) {
            put(where); QTest::qWait(60);
            for (int i = 0; i < 40; i++) { QElapsedTimer k; k.start(); QTest::sendKeyEvent(QTest::Click, view, Qt::Key_A, 'a', {}); settle(); view->grabWindow(); ms << k.nsecsElapsed() / 1e6; }
        }
        std::sort(ms.begin(), ms.end());
        t.restart(); const int size = save().size(); const qint64 saving = t.elapsed();
        qInfo() << "load" << loading << "ms; key press median" << ms[ms.size() / 2] << "ms, worst" << ms.last() << "ms; save" << saving << "ms," << size / 1024 << "KB";
        QVERIFY(ms[ms.size() / 2] < 16);
        // Far-away text must still appear after scrolling there.
        put("Paragraph 1249 "); QTest::qWait(60); const QImage end = view->grabWindow(); int ink = 0;
        for (int y = 0; y < end.height(); y += 2) for (int x = 0; x < end.width(); x += 2) ink += qGray(end.pixel(x, y)) < 128;
        QVERIFY2(ink > 200, qPrintable(QString::number(ink)));
    }

    void randomEdits()
    {
        QRandomGenerator g(qEnvironmentVariableIntValue("FUZZ_SEED") ?: 1);
        const int seconds = qEnvironmentVariableIntValue("FUZZ_SECONDS") ?: 5;
        QFile f(QFINDTESTDATA("samples/everything.md")); QVERIFY(f.open(QIODevice::ReadOnly)); const QString sample = QString::fromUtf8(f.readAll());
        QElapsedTimer t; t.start(); int edits = 0, notes = 0;
        const QStringList kinds{"h1", "h2", "quote", "code", "bullet", "number", "check", "text"}, fmts{"bold", "italic", "underline", "strike", "code", "mark"},
            acts{"rowAbove", "rowBelow", "columnLeft", "columnRight", "removeRow", "removeColumn", "remove", "left", "center", "right"},
            texts{"a", " ", "# ", "- ", "1. ", "[] ", "> ", "**b**", "`c`", "https://a.b ", "|", "```\n", "---\n", "/"};
        while (t.elapsed() < seconds * 1000) {
            load(g.bounded(3) ? sample : QString()); notes++; QStringList log;
            for (int i = 0; i < 40; i++, edits++) {
                const int len = doc->characterCount();
                if (g.bounded(2)) edit->setProperty("cursorPosition", int(g.bounded(len)));
                if (g.bounded(4) == 0) QMetaObject::invokeMethod(edit, "select", Q_ARG(int, int(g.bounded(len))), Q_ARG(int, int(g.bounded(len))));
                settle();
                const int op = g.bounded(16); QString what;
                switch (op) {
                case 0: case 1: case 2: what = texts[g.bounded(texts.size())]; type(what); break;
                case 3: case 4: key(Qt::Key_Return); break;
                case 5: case 6: key(Qt::Key_Backspace); break;
                case 7: key(Qt::Key_Delete); break;
                case 8: key(g.bounded(2) ? Qt::Key_Tab : Qt::Key_Backtab); break;
                case 9: call("setBlock", what = kinds[g.bounded(kinds.size())]); break;
                case 10: call("toggleFormat", what = fmts[g.bounded(fmts.size())]); break;
                case 11: call("tableAction", what = acts[g.bounded(acts.size())]); break;
                case 12: QMetaObject::invokeMethod(ctl, "insertTable", Q_ARG(int, 2), Q_ARG(int, 2)); break;
                case 13: key(Qt::Key_C, Qt::ControlModifier); break;
                case 14: key(Qt::Key_V, Qt::ControlModifier); break;
                case 15: key(Qt::Key_Z, g.bounded(3) ? Qt::ControlModifier : Qt::ControlModifier | Qt::ShiftModifier); break;
                }
                settle();
                log << QStringLiteral("%1:%2@%3").arg(op).arg(what.simplified()).arg(edit->property("cursorPosition").toInt());
                const Blocks b = fromDocument(doc); const QString md = save();
                // A reload must show exactly what is on screen, and saving again must settle.
                const Blocks back = fromMarkdown(md);
                const QStringList x = dump(b, false), y = dump(back, false);
                int k = 0; while (k < x.size() && k < y.size() && x[k] == y[k]) k++;
                // (Right after an undo a list item may sit too deep; repairing it then would cost the redo history.)
                if (x != y && op != 15 && op != 13) QFAIL(qPrintable("reload differs after " + log.mid(qMax(0, int(log.size()) - 6)).join(' ') + "\nshown " + x.value(k - 1) + "\n      " + x.value(k) + "\nsaved " + y.value(k) + "\n--- md\n" + md));
                const QString second = toMarkdown(back);
                if (toMarkdown(fromMarkdown(second)) != second) QFAIL(qPrintable("never settles:\n" + second));
            }
            const QString final = save(); int undos = 0; while (doc->isUndoAvailable() && undos++ < 500) stepBack(false);
            int redos = 0; while (redos < undos && redos++ < 500) stepBack(true);
            settle();
            const QString now = save();
            if (now != final) {
                const QStringList p = final.split('\n'), q = now.split('\n');
                int k = 0;
                while (k < p.size() && k < q.size() && p[k] == q[k]) k++;
                const QString why = QStringLiteral("undo/redo differs at line %1 (%2 undos, %3 redos)\nbefore: ").arg(k).arg(undos).arg(redos) + p.mid(k, 6).join(" / ") + "\nafter:  " + q.mid(k, 6).join(" / ") + "\nops " + log.join(' ');
                QFAIL(qPrintable(why));
            }
        }
        qInfo() << notes << "notes," << edits << "random edits";
    }
};
QTEST_MAIN(TstEditor)
#include "tst_editor.moc"
