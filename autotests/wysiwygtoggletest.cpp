// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "markdowneditor.h"

#include <QAbstractTextDocumentLayout>
#include <QTest>
#include <QTextBlock>
#include <QTextLayout>

using namespace Qt::StringLiterals;

/// Turning WYSIWYG editing off shows every line's Markdown source.
class WysiwygToggleTest : public QObject
{
    Q_OBJECT

private:
    static void settle()
    {
        for (int i = 0; i < 20; ++i) {
            QCoreApplication::processEvents();
        }
    }

    /// Whether the character at @p column of line @p block is hidden (drawn transparent).
    static bool isHidden(MarkdownEditor &editor, int block, int column)
    {
        const auto formats = editor.document()->findBlockByNumber(block).layout()->formats();
        bool hidden = false;
        for (const auto &range : formats) {
            if (column >= range.start && column < range.start + range.length && range.format.hasProperty(QTextFormat::ForegroundBrush)) {
                hidden = range.format.foreground().color().alpha() == 0;
            }
        }
        return hidden;
    }

    static int lineHeight(MarkdownEditor &editor, int block)
    {
        return int(editor.document()->documentLayout()->blockBoundingRect(editor.document()->findBlockByNumber(block)).height());
    }

private Q_SLOTS:
    void sourceShowsEverywhere()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"Cursor here\n\n"
                            "# Alex Example\n" // 2
                            "\n"
                            "Some **bold** and a [link](https://example.com).\n" // 4
                            "\n"
                            "| Name | Phone |\n" // 6
                            "| --- | --- |\n"
                            "| Alex | 555-0100 |\n" // 8
                            "\n"
                            "$$x^2$$\n" // 10
                            "\n"
                            "```\n" // 12
                            "code\n"
                            "```"_s);
        settle();
        QVERIFY(editor.isWysiwyg());
        // WYSIWYG: markers away from the cursor hide.
        QVERIFY(isHidden(editor, 2, 0)); // #
        QVERIFY(isHidden(editor, 4, 5)); // **
        QVERIFY(isHidden(editor, 4, 20)); // [
        QVERIFY(isHidden(editor, 12, 0)); // ```
        const int mathHeight = lineHeight(editor, 10);

        editor.setWysiwyg(false);
        settle();
        QVERIFY(!editor.isWysiwyg());
        QVERIFY(!isHidden(editor, 2, 0));
        QVERIFY(!isHidden(editor, 4, 5));
        QVERIFY(!isHidden(editor, 4, 20));
        QVERIFY(!isHidden(editor, 4, 26)); // the address
        QVERIFY(!isHidden(editor, 12, 0));
        for (int column = 0; column < 4; ++column) {
            QVERIFY(!isHidden(editor, 10, column)); // $$x^ as text, not a rendered formula
        }
        // A table is text, not a drawn grid: its pipes show.
        QVERIFY(!isHidden(editor, 6, 0));
        QVERIFY(!isHidden(editor, 8, 0));
        // The text didn't change, and the source mode survives moving the cursor.
        QVERIFY(!editor.document()->isModified());
        editor.moveCursor(QTextCursor::End);
        settle();
        QVERIFY(!isHidden(editor, 2, 0));
        QVERIFY(!isHidden(editor, 4, 5));

        // Back on: hidden again (the cursor is now in the code block, so it shows there).
        editor.setWysiwyg(true);
        settle();
        QVERIFY(isHidden(editor, 2, 0));
        QVERIFY(isHidden(editor, 4, 5));
        QVERIFY(!isHidden(editor, 12, 0));
        QCOMPARE(lineHeight(editor, 10), mathHeight);
    }
};

QTEST_MAIN(WysiwygToggleTest)

#include "wysiwygtoggletest.moc"
