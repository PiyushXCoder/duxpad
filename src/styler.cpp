#include "styler.h"
#include "docio.h"

namespace dux {

void Styler::highlightBlock(const QString &text)
{
    const QTextBlock b = currentBlock();
    if (!plain) {
        const int h = b.blockFormat().headingLevel();
        const bool code = isCode(b), done = b.blockFormat().marker() == QTextBlockFormat::MarkerType::Checked;
        QTextCursor at(b);
        const QTextTable *t = at.currentTable();
        const bool head = t && t->cellAt(at).row() == 0;
        for (auto it = b.begin(); !it.atEnd(); ++it) {
            const QTextFragment fr = it.fragment();
            const QTextCharFormat f = fr.charFormat();
            if (f.isImageFormat())
                continue;
            QTextCharFormat v;
            bool any = false;
            if (h) {
                static const double scale[] = {1, 1.6, 1.35, 1.18, 1.08, 1, 0.95};
                v.setProperty(QTextFormat::FontPixelSize, qRound(look.size * scale[std::min(h, 6)]));
                any = true;
            }
            if (h || head) {
                v.setFontWeight(QFont::Bold);
                any = true;
            }
            if (code || f.boolProperty(P_CodeSpan)) {
                v.setFontFamilies({look.mono});
                v.setForeground(look.codeText);
                if (!code)
                    v.setBackground(look.codeBg);
                any = true;
            }
            if (f.boolProperty(P_Raw)) {
                v.setForeground(look.dim);
                any = true;
            }
            if (f.hasProperty(P_Color)) {
                v.setForeground(QColor(f.stringProperty(P_Color)));
                any = true;
            }
            if (f.boolProperty(P_Mark)) {
                v.setBackground(look.mark);
                any = true;
            }
            if (f.isAnchor()) {
                v.setForeground(look.link);
                v.setFontUnderline(true);
                any = true;
            }
            if (done) {
                v.setForeground(look.dim);
                v.setFontStrikeOut(true);
                any = true;
            }
            if (any)
                setFormat(fr.position() - b.position(), fr.length(), v);
        }
    }
    if (!query.isEmpty()) {
        for (int i = text.indexOf(query, 0, Qt::CaseInsensitive); i >= 0; i = text.indexOf(query, i + query.size(), Qt::CaseInsensitive)) {
            for (int k = i; k < i + query.size(); k++) {
                QTextCharFormat v = format(k);
                v.setBackground(look.found);
                setFormat(k, 1, v);
            }
        }
    }
}

}
