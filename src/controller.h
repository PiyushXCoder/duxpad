// Everything the editor UI can do to the document behind a QML TextEdit.
#pragma once
#include "docio.h"
#include "styler.h"
#include <QObject>
#include <QPointer>
#include <QQuickTextDocument>
#include <QRectF>
#include <QVariantMap>

class QMimeData;

class DocumentController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QQuickTextDocument *textDocument READ textDocument WRITE setTextDocument NOTIFY textDocumentChanged)
    Q_PROPERTY(int cursorPosition READ cursorPosition WRITE setCursorPosition NOTIFY cursorMoved)
    Q_PROPERTY(int selectionStart MEMBER m_selStart WRITE setSelStart NOTIFY cursorMoved)
    Q_PROPERTY(int selectionEnd MEMBER m_selEnd WRITE setSelEnd NOTIFY cursorMoved)
    Q_PROPERTY(bool plain READ plain NOTIFY loaded)
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap look WRITE setLook READ look NOTIFY lookChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged)
    Q_PROPERTY(QString folder MEMBER m_folder NOTIFY folderChanged)
    Q_PROPERTY(QString assetsFolder MEMBER m_assets NOTIFY folderChanged)

public:
    using QObject::QObject;

    QQuickTextDocument *textDocument() const { return m_quick; }
    void setTextDocument(QQuickTextDocument *d);
    int cursorPosition() const { return m_cursor; }
    void setCursorPosition(int p);
    void setSelStart(int p);
    void setSelEnd(int p);
    bool plain() const { return m_plain; }
    QVariantMap state() const { return m_state; }
    QVariantMap look() const { return m_look; }
    void setLook(const QVariantMap &l);
    QString query() const;
    void setQuery(const QString &q);

    Q_INVOKABLE void load(const QString &text, bool plain);
    Q_INVOKABLE QString save();
    Q_INVOKABLE QString title() const; // first heading, else first line

    Q_INVOKABLE bool handleKey(int key, int modifiers);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    Q_INVOKABLE void toggleFormat(const QString &name); // bold italic underline strike code mark
    Q_INVOKABLE void setColor(const QString &color);    // empty clears
    Q_INVOKABLE void clearFormat();
    Q_INVOKABLE void setBlock(const QString &kind); // text h1 h2 h3 quote code bullet number check
    Q_INVOKABLE void indentList(int by);
    Q_INVOKABLE void insertDivider();

    Q_INVOKABLE void insertTable(int rows, int columns);
    Q_INVOKABLE void tableAction(const QString &action); // rowAbove rowBelow columnLeft columnRight removeRow removeColumn remove left center right

    Q_INVOKABLE QVariantMap linkAt(int position) const;
    Q_INVOKABLE void setLink(int start, int end, const QString &href, const QString &text);
    Q_INVOKABLE void removeLink(int position);

    Q_INVOKABLE bool insertImageFile(const QString &path);
    Q_INVOKABLE QVariantMap imageAt(double x, double y) const;
    Q_INVOKABLE int checkboxAt(double x, double y) const; // position of its block, or -1
    Q_INVOKABLE void toggleCheckbox(int position);
    Q_INVOKABLE QVariantMap imageInfo(int position) const;
    Q_INVOKABLE void setImageWidth(int position, int width);

    Q_INVOKABLE void copy(bool cut);
    Q_INVOKABLE void paste(bool asPlainText);

    Q_INVOKABLE QVariantList find(const QString &text) const;
    Q_INVOKABLE QVariantList decorations(double top, double bottom) const;
    Q_INVOKABLE QString slashQuery() const; // text after a "/" being typed, or null
    Q_INVOKABLE void removeSlash();

signals:
    void textDocumentChanged();
    void cursorMoved();
    void loaded();
    void edited(); // the user changed the document
    void stateChanged();
    void lookChanged();
    void queryChanged();
    void folderChanged();
    void cursorRequested(int position);
    void selectionRequested(int start, int end);
    void imageFailed(const QString &reason);

public:
    bool pasteMime(const QMimeData *m, bool asPlainText); // public for tests
    QTextDocument *doc() const { return m_doc; }

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Typed { int pos, len; bool hasFormat; QTextCharFormat format; bool dropLink, dropMarks; };

    QTextCursor cursor() const;
    QTextCursor at(int pos) const;
    void finish(const QTextCursor &c);
    void onContentsChange(int pos, int removed, int added);
    void processTyped();
    void repair();
    void flush();
    void ensureLayout();
    bool typedShortcut(int end);
    bool inlineShortcut(int end);
    void autoLink(int end);
    void updateState();
    void scheduleState();
    QVector<QTextBlock> selectedBlocks() const;
    bool canStyleBlocks(const QTextBlock &b) const;
    void plainBlock(const QTextBlock &b, bool keepQuote = true);
    void joinList(const QTextBlock &b, bool ordered, int level, int check);
    bool enter(QTextCursor c, bool shift, bool ctrl);
    bool backspace(QTextCursor c);
    bool tab(QTextCursor c, bool back);
    QTextCharFormat typingFormat() const;
    void insertContent(QTextCursor &c, const dux::Blocks &blocks);
    bool saveImage(const QByteArray &data, const QString &ext, QString *rel);
    void placeImage(const QString &rel);
    int clamp(int p) const;

    QPointer<QQuickTextDocument> m_quick;
    QPointer<QTextDocument> m_doc;
    QPointer<dux::Styler> m_styler;
    int m_cursor = 0, m_selStart = 0, m_selEnd = 0;
    void recolorTables();
    int m_busy = 0;
    bool m_plain = false, m_crlf = false, m_statePending = false, m_repair = false, m_layoutCheck = false, m_boxPressed = false, m_ownRelease = false;
    QString m_front; // YAML front matter, kept verbatim
    bool m_hasPending = false;
    int m_pendingPos = -1;
    QTextCharFormat m_pending;
    QVector<Typed> m_typed;
    QVariantMap m_state, m_look;
    QString m_folder, m_assets;
};
