// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "markdowneditor.h"
#include "markdownhighlighter.h"
#include "tablelayout.h"

#include <QAbstractTextDocumentLayout>
#include <QFontMetricsF>
#include <QScrollBar>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>

using namespace Qt::StringLiterals;

class TableEditingTest : public QObject
{
    Q_OBJECT

private:
    static void placeCursor(MarkdownEditor &editor, const QString &needle)
    {
        const int pos = editor.markdown().indexOf(needle);
        QVERIFY(pos >= 0);
        QTextCursor c = editor.textCursor();
        c.setPosition(pos);
        editor.setTextCursor(c);
        QCoreApplication::processEvents(); // queued re-highlights
    }

    const QString m_doc = u"Intro\n\n|a|b|\n|-|-|\n|1|2|\n\nAfter\n"_s;

private Q_SLOTS:
    void textAfterALongTableIsLaidOut()
    {
        // Regression: re-styling table rows while Qt was still laying the document out in
        // steps made it stop at the table; everything after was invisible and unscrollable.
        QString doc = u"# Title\n\n| Kind | Name | Notes |\n|---|---|---|\n"_s;
        for (int i = 0; i < 120; ++i) {
            doc += u"| tool/experiment/old | name-%1 | not found in repo root (may be a deploy folder, or by hand) |\n"_s.arg(i);
        }
        for (int i = 0; i < 100; ++i) {
            doc += u"\nParagraph %1 after the table.\n"_s.arg(i);
        }
        MarkdownEditor editor;
        editor.resize(600, 500);
        editor.show();
        editor.loadMarkdown(doc);
        QCoreApplication::processEvents();
        editor.resize(1100, 760); // the window restoring its saved size
        QTest::qWait(300);

        const QTextBlock last = editor.document()->lastBlock();
        QVERIFY(last.layout()->lineCount() > 0);
        auto *layout = editor.document()->documentLayout();
        const qreal tableEnd = layout->blockBoundingRect(editor.document()->findBlockByNumber(124)).top();
        QVERIFY2(layout->blockBoundingRect(last).top() > tableEnd + 100 * 20,
                 qPrintable(u"table ends %1, last line at %2"_s.arg(tableEnd).arg(layout->blockBoundingRect(last).top())));
    }

    void rowsFitWrappedText()
    {
        // A long cell wraps; its row must be as tall as the wrapped text, and the grid row
        // must span from this row's top to the next row's top (Qt adds line spacing there).
        MarkdownEditor editor;
        editor.resize(700, 600);
        editor.show();
        editor.loadMarkdown(u"|a|b|\n|-|-|\n|x|one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen twenty|\n|y|z|\n\nAfter"_s);
        placeCursor(editor, u"After"_s);
        QCoreApplication::processEvents();
        auto *layout = editor.document()->documentLayout();
        const qreal top = layout->blockBoundingRect(editor.document()->findBlockByNumber(2)).top();
        const qreal next = layout->blockBoundingRect(editor.document()->findBlockByNumber(3)).top();
        const qreal oneLine = next - top;
        const qreal shortRow = layout->blockBoundingRect(editor.document()->findBlockByNumber(4)).top() - next;
        QVERIFY2(oneLine > shortRow * 1.6, qPrintable(u"wrapped row %1, short row %2"_s.arg(oneLine).arg(shortRow)));
    }

    // Issue #10: Qt's Markdown importer drops a cell's text after <br>; Kalamus hands it <br/>.
    void breaksInCellsKeepTheirText_data()
    {
        QTest::addColumn<QString>("cell");
        QTest::addColumn<QString>("drawn");
        QTest::newRow("br") << u"first<br>second"_s << u"first<br/>second"_s;
        QTest::newRow("spaces and case") << u"a <BR > b <br /> c"_s << u"a <br/> b <br/> c"_s;
        QTest::newRow("already closed") << u"a<br/>b"_s << u"a<br/>b"_s;
        QTest::newRow("code span stays literal") << u"`x<br>y` and z<br>w"_s << u"`x<br>y` and z<br/>w"_s;
        QTest::newRow("no html") << u"plain **text**"_s << u"plain **text**"_s;
        // Issue #18: in a GFM table \| is a pipe, inside code spans too; Qt handles it outside.
        QTest::newRow("escaped pipe in code") << u"`a\\|b` and c\\|d"_s << u"`a|b` and c\\|d"_s;
    }

    void breaksInCellsKeepTheirText()
    {
        QFETCH(QString, cell);
        QFETCH(QString, drawn);
        QCOMPARE(TableLayout::cellMarkdown(cell), drawn);
    }

    void rowsGrowForBreaksInCells()
    {
        MarkdownEditor editor;
        editor.resize(700, 600);
        editor.show();
        editor.loadMarkdown(u"|a|b|\n|-|-|\n|x|first<br>second|\n|y|z|\n\nAfter"_s);
        placeCursor(editor, u"After"_s);
        QCoreApplication::processEvents();

        // The cell draws both lines...
        TableLayout layout;
        layout.setFont(editor.font());
        QTextDocument *doc = layout.cell(u"first<br>second"_s, false, 200, Qt::AlignLeft);
        QVERIFY2(doc->toPlainText().contains(u"second"_s), qPrintable(doc->toPlainText()));
        // \| shows as | in code and out of it.
        QCOMPARE(layout.cell(u"`a\\|b` c\\|d"_s, false, 200, Qt::AlignLeft)->toPlainText(), u"a|b c|d"_s);

        // ...and its row is tall enough for them, like a wrapped row.
        auto *docLayout = editor.document()->documentLayout();
        const qreal top = docLayout->blockBoundingRect(editor.document()->findBlockByNumber(2)).top();
        const qreal next = docLayout->blockBoundingRect(editor.document()->findBlockByNumber(3)).top();
        const qreal shortRow = docLayout->blockBoundingRect(editor.document()->findBlockByNumber(4)).top() - next;
        QVERIFY2(next - top > shortRow * 1.6, qPrintable(u"row with <br> %1, short row %2"_s.arg(next - top).arg(shortRow)));
        QCOMPARE(editor.markdown(), u"|a|b|\n|-|-|\n|x|first<br>second|\n|y|z|\n\nAfter"_s); // the file is unchanged
    }

    // Issue #14: a table inside a block quote is a table, drawn and edited like any other.
    void tablesInQuotes()
    {
        MarkdownEditor editor;
        editor.resize(700, 600);
        editor.show();
        editor.loadMarkdown(u"> Quote\n>\n> |a|b|\n> |-|-|\n> |1|2|\n> > |3|4|\n>\n> After\n\nEnd\n"_s);
        placeCursor(editor, u"End"_s);
        auto block = [&](int n) {
            return editor.document()->findBlockByNumber(n);
        };
        QCOMPARE(block(2).userState(), int(MarkdownHighlighter::TableHeader));
        QCOMPARE(block(3).userState(), int(MarkdownHighlighter::TableDelimiter));
        QCOMPARE(block(4).userState(), int(MarkdownHighlighter::TableRow));
        QVERIFY(!MarkdownHighlighter::isTableState(block(5).userState())); // a deeper quote isn't a row
        QVERIFY(!MarkdownHighlighter::isTableState(block(6).userState()));

        // A click in the drawn grid's first cell lands in that cell, after the "> ".
        auto *layout = editor.document()->documentLayout();
        const QRectF header = layout->blockBoundingRect(block(2)).translated(0, -editor.verticalScrollBar()->value());
        const qreal indent = QFontMetricsF(editor.document()->defaultFont()).horizontalAdvance(u"> "_s);
        QTest::mouseClick(editor.viewport(), Qt::LeftButton, {}, QPoint(int(header.left() + indent + 12), int(header.center().y())));
        QCOMPARE(editor.textCursor().block().blockNumber(), 2);
        QCOMPARE(editor.textCursor().positionInBlock(), 4); // after "a" in "> |a|b|"

        // Tab past the last cell adds a row, and the rows keep their "> ".
        editor.loadMarkdown(u"> |a|b|\n> |-|-|\n> |1|2|\n>\n> After\n"_s);
        placeCursor(editor, u"2|"_s);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.markdown(), u"> | a   | b   |\n> | --- | --- |\n> | 1   | 2   |\n> |     |     |\n>\n> After\n"_s);
        QCOMPARE(editor.textCursor().block().blockNumber(), 3);
        QVERIFY(editor.textCursor().positionInBlock() >= 3);

        // Enter on that empty row leaves the table, and the quote goes on.
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.markdown(), u"> | a   | b   |\n> | --- | --- |\n> | 1   | 2   |\n>\n> \n>\n> After\n"_s);
        QCOMPARE(editor.textCursor().block().text(), u"> "_s);
    }

    void blockStates()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(m_doc);
        QCoreApplication::processEvents();
        const QTextDocument *doc = editor.document();
        QCOMPARE(doc->findBlockByNumber(2).userState(), int(MarkdownHighlighter::TableHeader));
        QCOMPARE(doc->findBlockByNumber(3).userState(), int(MarkdownHighlighter::TableDelimiter));
        QCOMPARE(doc->findBlockByNumber(4).userState(), int(MarkdownHighlighter::TableRow));
        QCOMPARE(doc->findBlockByNumber(5).userState(), int(MarkdownHighlighter::Normal));
    }

    void typingADelimiterMakesATable()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"| a | b |\n"_s);
        QTextCursor c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        QTest::keyClicks(&editor, u"|---|---|"_s);
        QCoreApplication::processEvents();
        QCOMPARE(editor.document()->firstBlock().userState(), int(MarkdownHighlighter::TableHeader));
        QVERIFY(editor.isInTable());
    }

    void tabMovesAndFormats()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(m_doc);
        placeCursor(editor, u"1|"_s);
        QVERIFY(editor.isInTable());

        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.markdown(), u"Intro\n\n| a   | b   |\n| --- | --- |\n| 1   | 2   |\n\nAfter\n"_s);
        QCOMPARE(editor.textCursor().selectedText(), u"2"_s);

        // Tab past the last cell adds a row.
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.markdown(), u"Intro\n\n| a   | b   |\n| --- | --- |\n| 1   | 2   |\n|     |     |\n\nAfter\n"_s);
        QCOMPARE(editor.textCursor().block().blockNumber(), 5);

        QTest::keyClicks(&editor, u"x"_s);
        QTest::keyClick(&editor, Qt::Key_Backtab);
        QCOMPARE(editor.textCursor().selectedText(), u"2"_s);

        // Undo takes back one step at a time.
        editor.undo();
        QVERIFY(editor.markdown().contains(u"| x"_s));
    }

    void enterAddsRowThenLeaves()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(m_doc);
        placeCursor(editor, u"2|"_s);

        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.markdown(), u"Intro\n\n| a   | b   |\n| --- | --- |\n| 1   | 2   |\n|     |     |\n\nAfter\n"_s);

        QTest::keyClick(&editor, Qt::Key_Return); // empty last row: leave the table
        QCOMPARE(editor.markdown(), u"Intro\n\n| a   | b   |\n| --- | --- |\n| 1   | 2   |\n\n\n\nAfter\n"_s);
        QVERIFY(!editor.isInTable());
        QCOMPARE(editor.textCursor().block().blockNumber(), 6);
    }

    void insertTable()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"Text"_s);
        QTextCursor c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        editor.insertTable(2, 1);
        QCOMPARE(editor.markdown(), u"Text\n\n| Column 1 | Column 2 |\n| -------- | -------- |\n|          |          |"_s);
        QCOMPARE(editor.textCursor().selectedText(), u"Column 1"_s);
        QVERIFY(editor.isInTable());
    }

    void columnOperations()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(m_doc);
        placeCursor(editor, u"1|"_s);
        editor.insertTableColumnAfter();
        QVERIFY(editor.markdown().contains(u"| a   |     | b   |"_s));
        editor.setTableColumnAlignment(MarkdownTable::Align::Right);
        QVERIFY(editor.markdown().contains(u"| --- | --: | --- |"_s));
        editor.deleteTableColumn();
        QVERIFY(editor.markdown().contains(u"| a   | b   |"_s));
    }

    void cursorOutsideHidesSource()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(m_doc);
        placeCursor(editor, u"After"_s);
        const QTextBlock header = editor.document()->findBlockByNumber(2);
        // Collapsed: everything after the first character uses the hidden (zero-width) format.
        bool hidden = false;
        for (const auto &range : header.layout()->formats()) {
            if (range.start > 0 && range.format.hasProperty(QTextFormat::FontLetterSpacing) && range.format.fontLetterSpacing() < 5) {
                hidden = true;
            }
        }
        QVERIFY(hidden);
    }
};

QTEST_MAIN(TableEditingTest)
#include "tableeditingtest.moc"
