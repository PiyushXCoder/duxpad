#include "dump.h"
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QTest>
class TstMarkdown : public QObject
{
    Q_OBJECT
    QRandomGenerator g{1};
    int n(int k) { return g.bounded(k); }
    Spans spans(bool oneLine, bool table)
    {
        static const QStringList bits{"a", "b c", " ", "  ", "word", "x_y", "_", "*", "**", "`", "``", "~", "~~", "[", "]", "](", "<", "<b>", "</u>", "&amp;", "&", "|",
            "\\", "\\\\", "#", "# ", "- ", "-", "--- ", "+ ", "1. ", "12)", "=", ">", "!", "!!", "https://x.y/z", "http:", "//", ":", ".", "é", "漢", "😀", "\"", "'", "[ ] ", "[x]", "<br>", "\t", "{", "$", "@", "a@b.c", "www.x.y"};
        Spans r;
        const int count = n(7);
        for (int i = 0; i < count; i++) {
            Span s;
            if (n(14) == 0) {
                s.image = true;
                s.src = n(2) ? "../assets/a.png" : "a (1) b.png";
                s.alt = n(2) ? "alt" : "a]b|c";
                s.width = n(2) ? 0 : 120;
                r << s;
                continue;
            }
            for (int k = 1 + n(3); k; k--) s.text += bits[n(bits.size())];
            if (n(3) == 0) s.flags |= 1 << n(3);
            if (n(5) == 0) s.flags |= 1 << n(6);
            if (n(12) == 0) s.color = "#ff0000";
            if (n(8) == 0) s.href = n(2) ? "https://e.f/g?h=1&i=2" : "a b(c).md";
            if (n(10) == 0 && !(s.flags & Code)) s.text.insert(n(2) ? 0 : s.text.size(), LineSep);
            if (n(10) == 0 && !oneLine && !table && !(s.flags & Code)) { s.flags |= Soft; s.text.prepend(' '); }
            r << s;
        }
        return normalized(r);
    }
    Blocks randomNote()
    {
        Blocks r;
        int ids = 0, codeTexts = 0;
        struct L { int id, num; bool ord; };
        QVector<L> st;
        int quote = 0;
        for (int i = 1 + n(8); i; i--) {
            Block b;
            if (n(4) == 0) { quote = n(3); st.clear(); }
            b.quote = quote;
            const int kind = n(12);
            if (kind == 0) { b.type = Block::Heading; b.heading = 1 + n(6); }
            else if (kind == 1) { b.type = Block::CodeBlock; b.lang = n(2) ? "js" : ""; b.code = QStringList{"", "a", "```\n  x", "\n\n\nq\n", "> z\n\n\n- [ ] ~~~", "\tall:\n\t\tcc \t x\n\t\n  \ty"}[codeTexts++ % 6]; }
            else if (kind == 2) b.type = Block::Divider;
            else if (kind == 3) {
                b.type = Block::Table; st.clear();
                const int c = 1 + n(3);
                for (int k = 0; k < c; k++) b.align << n(4);
                for (int k = 1 + n(3); k; k--) { QVector<Spans> row; for (int q = 0; q < c; q++) { row << spans(true, true); if (plainText(row.last()) == QString(LineSep)) row.last().clear(); } b.rows << row; }
                r << b; continue;
            }
            const int want = n(2) ? 0 : 1 + n(3);
            if (want == 0) st.clear();
            else {
                b.level = qMin(want, int(st.size()) + 1);
                b.item = b.level > st.size() || n(4);
                st.resize(qMin(b.level, int(st.size())));
                if (b.level > st.size()) st << L{++ids, n(2) ? 1 : 1 + n(30), bool(n(2))};
                else if (b.item && n(5) == 0) st.last() = L{++ids, 1 + n(3), bool(n(2))};
                b.listId = st.last().id; b.ordered = st.last().ord;
                if (b.item) { b.number = st.last().num++; if (n(3) == 0 && b.type == Block::Para) b.check = n(2); }
            }
            if (b.type == Block::Para || b.type == Block::Heading) b.spans = spans(b.type == Block::Heading, false);
            // A lone line break is stored the same way as an empty paragraph.
            if (plainText(b.spans) == QString(LineSep)) b.spans.clear();
            r << b;
        }
        return r;
    }
private slots:
    void sample()
    {
        QFile f(QFINDTESTDATA("samples/everything.md"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString src = QString::fromUtf8(f.readAll());
        const Blocks a = fromMarkdown(src);
        const QString md = toMarkdown(a);
        QCOMPARE(dump(fromMarkdown(md)), dump(a));
        QCOMPARE(toMarkdown(fromMarkdown(md)), md);
        for (const char *s : {"a\\|b", "**bold**", "***both***", "<u>under</u>", "#ff8800", "#width=240", "<div class=\"x\">", "\"Tip\"", "<https://example.org>", "    - [x] done"})
            QVERIFY2(md.contains(QLatin1String(s)), qPrintable(QLatin1String(s) + QStringLiteral(" missing in\n") + md));
    }
    void blankLines_data()
    {
        QTest::addColumn<QString>("md"); QTest::addColumn<int>("blocks");
        QTest::newRow("empty") << "" << 1; QTest::newRow("one nl") << "\n" << 2; QTest::newRow("lead") << "\n\na\n" << 3;
        QTest::newRow("mid") << "a\n\n\n\nb\n" << 4; QTest::newRow("trail") << "a\n\n\n" << 3;
    }
    void blankLines()
    {
        QFETCH(QString, md); QFETCH(int, blocks);
        const Blocks b = fromMarkdown(md);
        QCOMPARE(b.size(), blocks);
        QCOMPARE(toMarkdown(b), md);
    }
    void random()
    {
        QElapsedTimer t; t.start();
        int count = 0, bad = 0;
        const int seconds = qEnvironmentVariableIntValue("FUZZ_SECONDS") ?: 5;
        g.seed(qEnvironmentVariableIntValue("FUZZ_SEED") ?: 1);
        for (; t.elapsed() < seconds * 1000; count++) {
            const Blocks a = randomNote();
            const QString md = toMarkdown(a);
            const QStringList x = dump(a), y = dump(fromMarkdown(md));
            if (x != y && bad++ < 6) {
                int i = 0;
                while (i < x.size() && i < y.size() && x[i] == y[i]) i++;
                qWarning().noquote() << "\nwant" << x.value(i) << "\ngot " << y.value(i) << "\n--- md\n" + md;
            }
        }
        qInfo() << count << "notes," << bad << "mismatches";
        QCOMPARE(bad, 0);
    }
};
QTEST_GUILESS_MAIN(TstMarkdown)
#include "tst_markdown.moc"
