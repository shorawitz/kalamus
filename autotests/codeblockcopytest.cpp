// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "markdowneditor.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QTest>
#include <QTextBlock>

using namespace Qt::StringLiterals;

/// The copy button on fenced code blocks, and the code it copies.
class CodeBlockCopyTest : public QObject
{
    Q_OBJECT

private:
    static void settle()
    {
        for (int i = 0; i < 20; ++i) {
            QCoreApplication::processEvents();
        }
    }

    static QString textOf(MarkdownEditor &editor, int blockNumber)
    {
        return editor.codeBlockText(editor.document()->findBlockByNumber(blockNumber)).value_or(u"<none>"_s);
    }

private Q_SLOTS:
    void init()
    {
        QGuiApplication::clipboard()->clear();
    }

    // Only the code: no fences, no quote markers, no list indent.
    void codeText()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"Intro\n\n"
                            "```python\n" // 2
                            "def greet():\n"
                            "    print(\"Hi, Alex\")\n"
                            "```\n" // 5
                            "\n"
                            "> ~~~\n" // 7
                            "> one\n"
                            ">\n"
                            ">   two\n"
                            "> ~~~\n" // 11
                            "\n"
                            "- item\n" // 13
                            "  1. sub\n"
                            "     ```bash\n" // 15
                            "     echo example.com\n"
                            "       indented\n"
                            "     ```\n" // 18
                            "\n"
                            "  ```\n" // 20
                            "  a\n"
                            " b\n"
                            "  ```\n" // 23
                            "\n"
                            "```\n" // 25
                            "```\n" // 26
                            "\n"
                            "````\n" // 28
                            "```\n"
                            "````\n" // 30
                            "\n"
                            "```\n" // 32
                            "unclosed\n"
                            "end"_s);
        editor.moveCursor(QTextCursor::End);
        settle();

        const QString python = u"def greet():\n    print(\"Hi, Alex\")"_s;
        QCOMPARE(textOf(editor, 2), python); // the opening fence
        QCOMPARE(textOf(editor, 3), python);
        QCOMPARE(textOf(editor, 5), python); // the closing fence
        QCOMPARE(textOf(editor, 0), u"<none>"_s);
        QCOMPARE(textOf(editor, 6), u"<none>"_s);
        // In a block quote: the "> " goes, a blank quoted line stays as a blank line.
        QCOMPARE(textOf(editor, 8), u"one\n\n  two"_s);
        QCOMPARE(textOf(editor, 11), u"one\n\n  two"_s);
        // In a nested list item: the item's indent goes, deeper indent stays.
        QCOMPARE(textOf(editor, 16), u"echo example.com\n  indented"_s);
        // An indented fence takes as many spaces off each line as it was indented by.
        QCOMPARE(textOf(editor, 21), u"a\nb"_s);
        // An empty block, and a ```` block holding a ``` line.
        QCOMPARE(textOf(editor, 25), QString());
        QCOMPARE(textOf(editor, 29), u"```"_s);
        // Unclosed: runs to the end of the document.
        QCOMPARE(textOf(editor, 33), u"unclosed\nend"_s);
    }

    // A click on a block's button copies its code and leaves the cursor where it was.
    void clickCopies()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"Call 555-0100.\n\n```\nfirst block\n```\n\n```js\nconsole.log(\"second\");\n```\n\nThe end"_s);
        editor.moveCursor(QTextCursor::End);
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        settle();
        const int cursorBefore = editor.textCursor().position();

        const QRectF first = editor.codeBlockCopyButton(editor.document()->findBlockByNumber(3));
        const QRectF second = editor.codeBlockCopyButton(editor.document()->findBlockByNumber(7));
        QVERIFY(!first.isEmpty());
        QVERIFY(!second.isEmpty());
        QVERIFY(first.bottom() < second.top());
        // Every line of a block, the fences included, has the same button.
        QCOMPARE(editor.codeBlockCopyButton(editor.document()->findBlockByNumber(2)), first);
        QCOMPARE(editor.codeBlockCopyButton(editor.document()->findBlockByNumber(4)), first);
        QVERIFY(editor.codeBlockCopyButton(editor.document()->findBlockByNumber(0)).isEmpty());

        QTest::mouseClick(editor.viewport(), Qt::LeftButton, {}, second.center().toPoint());
        QCOMPARE(QGuiApplication::clipboard()->text(), u"console.log(\"second\");"_s);
        QCOMPARE(editor.textCursor().position(), cursorBefore);
        QVERIFY(!editor.textCursor().hasSelection());

        QTest::mouseClick(editor.viewport(), Qt::LeftButton, {}, first.center().toPoint());
        QCOMPARE(QGuiApplication::clipboard()->text(), u"first block"_s);
        QCOMPARE(editor.textCursor().position(), cursorBefore);
        QVERIFY(!editor.document()->isModified());
    }

    // The keyboard way: Copy Code Block copies the block the cursor is in.
    void copyAtCursor()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"Text\n\n> ```\n> alex@example.com\n> ```\n"_s);
        settle();

        QVERIFY(!editor.isInCodeBlock());
        editor.copyCodeBlock(); // nothing to copy here
        QCOMPARE(QGuiApplication::clipboard()->text(), QString());

        editor.goToBlock(3);
        settle();
        QVERIFY(editor.isInCodeBlock());
        editor.copyCodeBlock();
        QCOMPARE(QGuiApplication::clipboard()->text(), u"alex@example.com"_s);
    }
};

QTEST_MAIN(CodeBlockCopyTest)

#include "codeblockcopytest.moc"
