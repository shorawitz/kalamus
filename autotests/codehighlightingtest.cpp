// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "codehighlighter.h"
#include "markdowneditor.h"
#include "markdownhighlighter.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QTest>
#include <QTextBlock>

using namespace Qt::StringLiterals;

class CodeHighlightingTest : public QObject
{
    Q_OBJECT

private:
    /// The foreground colour at @p column of block @p number, or an invalid colour.
    static QColor colorAt(MarkdownEditor &editor, int number, int column)
    {
        const auto formats = editor.document()->findBlockByNumber(number).layout()->formats();
        QColor color;
        for (const auto &range : formats) {
            if (column >= range.start && column < range.start + range.length && range.format.hasProperty(QTextFormat::ForegroundBrush)) {
                color = range.format.foreground().color();
            }
        }
        return color;
    }

    static void settle()
    {
        for (int i = 0; i < 20; ++i) {
            QCoreApplication::processEvents();
        }
    }

private Q_SLOTS:
    // Issue #15: code blocks inside block quotes and nested list items.
    void codeInQuotesAndLists()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"> ```python\n> s = \"hi\"\n> ```\n>\n> After\n\n> ```\n> code\nPlain\n\n"
                            "- a\n  1. b\n     ```bash\n     echo hi\n     ```\n  2. c\n\nPara\n\n     ```\n     x\n\nEnd"_s);
        editor.moveCursor(QTextCursor::End);
        settle();
        auto fenced = [&](int n) {
            const int state = editor.document()->findBlockByNumber(n).userState();
            return state == MarkdownHighlighter::FencedBacktick || state == MarkdownHighlighter::FencedTilde;
        };
        const QColor text = editor.palette().color(QPalette::Text);
        // In a quote: coloured, the > kept, closed by "> ```"; the quote's text after is prose.
        QVERIFY(fenced(0));
        QVERIFY(fenced(1));
        QVERIFY(!fenced(2));
        QVERIFY(!fenced(4));
        const QColor string = colorAt(editor, 1, 7); // "hi"
        QVERIFY2(string.isValid() && string != text, qPrintable(string.name()));
        QVERIFY(colorAt(editor, 1, 0).alpha() > 0); // the > shows
        // A quote that ends takes its code block with it.
        QVERIFY(fenced(7));
        QVERIFY(!fenced(8)); // "Plain"
        // Two list levels deep, indented to the item's text.
        QVERIFY(fenced(12));
        QVERIFY(fenced(13));
        QVERIFY(!fenced(14));
        QVERIFY(!fenced(15)); // "2. c"
        const QColor echo = colorAt(editor, 13, 5);
        QVERIFY2(echo.isValid() && echo != text, qPrintable(echo.name()));
        // Indented that far with no list above, it's not a fence.
        QVERIFY(!fenced(19));
        QVERIFY(!fenced(20));
    }

    // Issue #9: fences follow CommonMark (https://spec.commonmark.org/0.31.2/#fenced-code-blocks).
    void fencesFollowCommonMark()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"Intro\n\n````markdown\n```python\nprint(\"x\")\n```\n````\n\nAfter\n\n```inline ``code`` span```\n\n"
                            "~~~\n```\nstill code\n~~~~~\n\nEnd"_s);
        editor.moveCursor(QTextCursor::End);
        settle();
        auto state = [&](int block) {
            return editor.document()->findBlockByNumber(block).userState();
        };
        auto fenced = [&](int block) {
            return state(block) == MarkdownHighlighter::FencedBacktick || state(block) == MarkdownHighlighter::FencedTilde;
        };
        // A ```` block holds a ``` block: the inner fences are code, the ```` closes it.
        QVERIFY(fenced(2));
        QVERIFY(fenced(3));
        QVERIFY(fenced(5));
        QVERIFY(!fenced(6));
        QVERIFY(!fenced(8)); // "After"
        // Backticks in the info string: an inline code span, not a fence.
        QVERIFY(!fenced(10));
        QVERIFY(!fenced(11));
        // A ~~~ block isn't closed by backticks, and a longer ~~~~~ closes it.
        QCOMPARE(state(12), int(MarkdownHighlighter::FencedTilde));
        QCOMPARE(state(13), int(MarkdownHighlighter::FencedTilde)); // ``` inside ~~~
        QCOMPARE(state(14), int(MarkdownHighlighter::FencedTilde));
        QVERIFY(!fenced(15)); // ~~~~~
        QVERIFY(!fenced(17)); // "End"

        // Shortening the opening fence to ``` makes the inner ``` close it instead...
        QTextCursor cursor(editor.document()->findBlockByNumber(2));
        cursor.deleteChar();
        settle();
        QCOMPARE(editor.document()->findBlockByNumber(2).text(), u"```markdown"_s);
        QVERIFY(fenced(4));
        QVERIFY(!fenced(5)); // now the closing fence
        QVERIFY(fenced(6)); // and the old ```` opens a new block
        // ...and lengthening it again puts everything back.
        cursor.insertText(u"`"_s);
        settle();
        QVERIFY(fenced(5));
        QVERIFY(!fenced(6));
        QVERIFY(!fenced(8));
    }

    void pasteYamlIntoYamlBlock()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        editor.loadMarkdown(u"Intro\n\n```yaml\n\n```\n\nAfter"_s);
        QTextCursor cursor(editor.document()->findBlockByNumber(3));
        editor.setTextCursor(cursor);
        QMimeData mime;
        mime.setText(u"# config\nserver:\n  host: example.org   # inline comment\n  ports: [80, 443]\n  tls: true\n"
                     "list:\n  - name: \"a: b\"\n    value: |\n      multi\n      line\n---\nanchors: &base\n  x: 1\nother:\n  <<: *base\n"_s);
        QGuiApplication::clipboard()->setMimeData(new QMimeData);
        QGuiApplication::clipboard()->setText(mime.text());
        editor.paste();
        settle();
        QVERIFY(editor.markdown().contains(u"ports: [80, 443]"_s));
        // Moving the cursor out and back re-styles the block both ways.
        editor.moveCursor(QTextCursor::End);
        settle();
        editor.moveCursor(QTextCursor::Start);
        settle();
        QVERIFY(colorAt(editor, 4, 0).isValid()); // "server:" is coloured as YAML
    }

    void languageNames_data()
    {
        QTest::addColumn<QString>("fence");
        QTest::addColumn<QString>("expected");
        QTest::newRow("cpp") << u"cpp"_s << u"C++"_s;
        QTest::newRow("c++") << u"c++"_s << u"C++"_s;
        QTest::newRow("py") << u"py"_s << u"Python"_s;
        QTest::newRow("Python") << u"Python"_s << u"Python"_s;
        QTest::newRow("sh") << u"sh"_s << u"Bash"_s;
        QTest::newRow("bash") << u"bash"_s << u"Bash"_s;
        QTest::newRow("js") << u"js"_s << u"JavaScript"_s;
        QTest::newRow("yml") << u"yml"_s << u"YAML"_s;
        QTest::newRow("json") << u"json"_s << u"JSON"_s;
        // Issue #19: GitHub's name for C# isn't the syntax's name or a file extension.
        QTest::newRow("csharp") << u"csharp"_s << u"C#"_s;
        QTest::newRow("c#") << u"c#"_s << u"C#"_s;
        QTest::newRow("cs") << u"cs"_s << u"C#"_s;
        QTest::newRow("unknown") << u"unknownlang"_s << QString();
        QTest::newRow("text") << u"text"_s << QString();
    }

    void languageNames()
    {
        QFETCH(QString, fence);
        QFETCH(QString, expected);
        const auto definition = CodeHighlighter::instance().definitionFor(fence);
        QCOMPARE(definition.isValid() ? definition.name() : QString(), expected);
    }

    void shebangs_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("language");
        QTest::newRow("env python3") << u"#!/usr/bin/env python3"_s << u"python"_s;
        QTest::newRow("bash") << u"#!/bin/bash"_s << u"bash"_s;
        QTest::newRow("env -S node") << u"#!/usr/bin/env -S node --flag"_s << u"javascript"_s;
        QTest::newRow("python3.12") << u"#!/usr/local/bin/python3.12"_s << u"python"_s;
        QTest::newRow("not a shebang") << u"import os"_s << QString();
    }

    void shebangs()
    {
        QFETCH(QString, line);
        QFETCH(QString, language);
        QCOMPARE(CodeHighlighter::languageFromShebang(line), language);
    }

    void unnamedScriptIsColouredFromItsShebang()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"```\n#!/usr/bin/env python3\ndef f():\n    return 1\n```\n\nEnd"_s);
        settle();
        QVERIFY(colorAt(editor, 3, 11).isValid()); // the number in "    return 1"
    }

    void codeBlockWrapsSelectedLines()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"Intro\nimport os\nprint(os.name)\nAfter"_s);
        QTextCursor c = editor.textCursor();
        c.setPosition(editor.markdown().indexOf(u"port os"_s)); // mid-line start
        c.setPosition(editor.markdown().indexOf(u"name"_s), QTextCursor::KeepAnchor);
        editor.setTextCursor(c);
        QVERIFY(editor.selectionSpansLines());
        editor.insertCodeBlock(u"python"_s);
        QCOMPARE(editor.markdown(), u"Intro\n```python\nimport os\nprint(os.name)\n```\nAfter"_s);
        settle();
        QVERIFY(colorAt(editor, 2, 0).isValid()); // "import" is coloured
        editor.undo();
        QCOMPARE(editor.markdown(), u"Intro\nimport os\nprint(os.name)\nAfter"_s); // one undo step
    }

    void emptyCodeBlock()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"Text"_s);
        QTextCursor c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        editor.insertCodeBlock(u"bash"_s);
        QCOMPARE(editor.markdown(), u"Text\n```bash\n\n```"_s);
        QCOMPARE(editor.textCursor().blockNumber(), 2);
    }

    void keywordsAreColoured()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"Intro\n\n```cpp\nint x = 42;\n```\n"_s);
        settle();
        QVERIFY(colorAt(editor, 3, 0).isValid()); // "int"
        QVERIFY(colorAt(editor, 3, 8).isValid()); // "42"
        QVERIFY(colorAt(editor, 3, 0) != colorAt(editor, 3, 8));
    }

    void stateCarriesAcrossLines()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"```cpp\n/* open\nstill a comment\n*/ int x;\n```\n\nEnd"_s);
        settle();
        const QColor comment = colorAt(editor, 1, 0);
        QVERIFY(comment.isValid());
        QCOMPARE(colorAt(editor, 2, 0), comment);

        // Remove the "/*": the line below stops being a comment, though it wasn't edited.
        QTextCursor c(editor.document()->findBlockByNumber(1));
        c.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, 2);
        c.removeSelectedText();
        settle();
        QVERIFY(colorAt(editor, 2, 0) != comment);
    }

    void fencesHideWhenTheCursorIsOutside()
    {
        MarkdownEditor editor;
        editor.loadMarkdown(u"```cpp\nint x;\n```\n\nEnd"_s);
        QTextCursor c = editor.textCursor();
        c.movePosition(QTextCursor::End);
        editor.setTextCursor(c);
        settle();
        auto fenceHidden = [&](int block) {
            for (const auto &range : editor.document()->findBlockByNumber(block).layout()->formats()) {
                if (range.start == 0 && range.format.hasProperty(QTextFormat::FontLetterSpacing) && range.format.fontLetterSpacing() < 5) {
                    return true;
                }
            }
            return false;
        };
        QVERIFY(fenceHidden(0));
        QVERIFY(fenceHidden(2));

        // Cursor inside the code: both fences show.
        editor.setTextCursor(QTextCursor(editor.document()->findBlockByNumber(1)));
        settle();
        QVERIFY(!fenceHidden(0));
        QVERIFY(!fenceHidden(2));
    }
};

QTEST_MAIN(CodeHighlightingTest)
#include "codehighlightingtest.moc"
