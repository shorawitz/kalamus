// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Bold, italic, strikethrough and code that run across the lines of one paragraph.

#include "markdowneditor.h"
#include "markdownhighlighter.h"
#include "outline.h"

#include <QTest>
#include <QTextBlock>
#include <QTextLayout>

using namespace Qt::StringLiterals;

class ParagraphStylingTest : public QObject
{
    Q_OBJECT

private:
    static QTextCharFormat formatAt(MarkdownEditor &editor, int block, int column)
    {
        QTextCharFormat format;
        for (const auto &range : editor.document()->findBlockByNumber(block).layout()->formats()) {
            if (column >= range.start && column < range.start + range.length) {
                format.merge(range.format);
            }
        }
        return format;
    }

    static bool isBold(MarkdownEditor &editor, int block, int column)
    {
        return formatAt(editor, block, column).fontWeight() >= QFont::Bold;
    }

    static bool isHidden(MarkdownEditor &editor, int block, int column)
    {
        const auto format = formatAt(editor, block, column);
        return format.hasProperty(QTextFormat::ForegroundBrush) && format.foreground().color().alpha() == 0;
    }

    static bool isCode(MarkdownEditor &editor, int block, int column)
    {
        return formatAt(editor, block, column).hasProperty(QTextFormat::BackgroundBrush); // code spans have a background
    }

    /// Loads @p markdown with the cursor on its last line, out of the way.
    static void load(MarkdownEditor &editor, const QString &markdown)
    {
        editor.loadMarkdown(markdown + u"\n\nEnd"_s);
        editor.moveCursor(QTextCursor::End);
        settle();
    }

    static void settle()
    {
        for (int i = 0; i < 20; ++i) {
            QCoreApplication::processEvents();
        }
    }

    static void insert(MarkdownEditor &editor, int block, int column, const QString &text)
    {
        QTextCursor cursor(editor.document()->findBlockByNumber(block));
        cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, column);
        cursor.insertText(text);
        editor.moveCursor(QTextCursor::End);
        settle();
    }

private Q_SLOTS:
    // Issue #17: parentheses in URLs, autolinks and email autolinks.
    void links()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        const QString line = u"[the page](https://example.com/a_(b)c) end <https://example.com> <someone@example.com> <mailto:a@b.org> https://kde.org <not a link>"_s;
        load(editor, line);
        auto at = [&](const QString &needle, int offset = 0) {
            return int(line.indexOf(needle)) + offset;
        };
        auto underlined = [&](int column) {
            return formatAt(editor, 0, column).fontUnderline();
        };
        // The whole (…(b)c) destination is the link's: hidden, with nothing left over.
        QVERIFY(underlined(at(u"page"_s))); // (a word the spell checker knows: its underline would replace the link's)
        QVERIFY(isHidden(editor, 0, at(u"c) end"_s)));
        QVERIFY(isHidden(editor, 0, at(u"c) end"_s, 1)));
        QVERIFY(!underlined(at(u" end"_s, 1)));
        // <url>, <email> and <mailto:…>: brackets hidden, the inside a link.
        for (const QString &link : {u"<https://example.com>"_s, u"<someone@example.com>"_s, u"<mailto:a@b.org>"_s}) {
            const int start = at(link);
            QVERIFY2(isHidden(editor, 0, start), qPrintable(link));
            QVERIFY2(underlined(start + 1), qPrintable(link));
            QVERIFY2(isHidden(editor, 0, start + int(link.size()) - 1), qPrintable(link));
        }
        QVERIFY(underlined(at(u"https://kde.org"_s))); // a bare address
        // Angle brackets around anything else are just text.
        QVERIFY(!isHidden(editor, 0, at(u"<not"_s)));
        QVERIFY(!underlined(at(u"not a link"_s)));

        // On the cursor's line the brackets show.
        editor.setTextCursor(QTextCursor(editor.document()->firstBlock()));
        settle();
        QVERIFY(!isHidden(editor, 0, at(u"<someone"_s)));
    }

    // Issue #16: a heading inside a block quote.
    void headingsInQuotes()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        load(editor, u"> ### Heading in a *quote*\n> text *after*\n\nPlain"_s);
        const qreal plain = formatAt(editor, 3, 0).fontPointSize();
        QVERIFY(formatAt(editor, 0, 6).fontPointSize() > plain); // "Heading" is larger
        QVERIFY(isBold(editor, 0, 6));
        QVERIFY(!isHidden(editor, 0, 0)); // the > stays
        QVERIFY(isHidden(editor, 0, 2)); // the ### hides
        QVERIFY(formatAt(editor, 0, 20).fontItalic()); // emphasis in the heading
        QVERIFY(isHidden(editor, 0, 19));
        // The quote text below is its own paragraph, styled as usual.
        QCOMPARE(formatAt(editor, 1, 2).fontPointSize(), plain);
        QVERIFY(formatAt(editor, 1, 8).fontItalic());
        QVERIFY(isHidden(editor, 1, 7));

        // On the cursor's line the ### shows.
        editor.setTextCursor(QTextCursor(editor.document()->firstBlock()));
        settle();
        QVERIFY(!isHidden(editor, 0, 2));
    }

    // Issue #13: HTML comments are dimmed source, with no Markdown inside.
    void htmlComments()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        load(editor, u"# Notes\n\n<!--\nDraft: **check** the dates\n# not a heading\n\n- not a list\n-->\n\nVisible **bold**. <!-- inline **note** --> More *text*.\n\n"
                     "<!-- one line -->\nAfter it\n\n`<!-- code -->`\n\n```\n<!-- in a fence\n```"_s);
        auto block = [&](int n) {
            return editor.document()->findBlockByNumber(n);
        };
        // The block, blank line included, runs from <!-- to -->.
        for (int n = 2; n <= 6; ++n) {
            QCOMPARE(block(n).userState(), int(MarkdownHighlighter::HtmlComment));
        }
        QCOMPARE(block(7).userState(), int(MarkdownHighlighter::HtmlCommentEnd));
        // Nothing inside is Markdown: no bold, no heading, and the markers stay as text.
        QVERIFY(!isBold(editor, 3, 9)); // "check"
        QVERIFY(!isHidden(editor, 3, 7)); // its **
        QVERIFY(!isHidden(editor, 4, 0)); // the # of "not a heading"
        QCOMPARE(formatAt(editor, 4, 4).fontPointSize(), formatAt(editor, 9, 0).fontPointSize());
        const QColor text = editor.palette().color(QPalette::Text);
        QVERIFY(formatAt(editor, 3, 0).foreground().color() != text); // dimmed
        QCOMPARE(Outline::headings(editor.document()).size(), 1); // just "Notes"

        // After it, Markdown works again; an inline comment is dimmed and plain inside.
        const QString line = block(9).text();
        QVERIFY(isBold(editor, 9, int(line.indexOf(u"bold"_s))));
        QVERIFY(!isBold(editor, 9, int(line.indexOf(u"note"_s))));
        QVERIFY(formatAt(editor, 9, int(line.indexOf(u"note"_s))).foreground().color() != text);
        QVERIFY(formatAt(editor, 9, int(line.indexOf(u"text"_s))).fontItalic());

        // A one-line comment ends on its own line.
        QCOMPARE(block(11).userState(), int(MarkdownHighlighter::HtmlCommentEnd));
        QCOMPARE(block(12).userState(), int(MarkdownHighlighter::Normal));
        // In code, <!-- is just text.
        QVERIFY(isCode(editor, 14, 2));
        QCOMPARE(block(17).userState(), int(MarkdownHighlighter::FencedBacktick));

        // Enter on a list-like line inside a comment doesn't start a list item.
        QTextCursor cursor(block(6));
        cursor.movePosition(QTextCursor::EndOfBlock);
        editor.setTextCursor(cursor);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.textCursor().block().text(), QString());
    }

    // Issue #12: ***bold italic*** and its mixed nestings.
    void boldItalic_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QString>("boldItalic"); // text that must be bold and italic
        QTest::addColumn<QString>("boldOnly");
        QTest::addColumn<QString>("italicOnly");
        QTest::newRow("triple stars") << u"***bold italic*** here"_s << u"bold italic"_s << QString() << QString();
        QTest::newRow("triple underscores") << u"___bold italic___ here"_s << u"bold italic"_s << QString() << QString();
        QTest::newRow("italic around bold start") << u"***a** b*"_s << u"a"_s << QString() << u" b"_s;
        QTest::newRow("bold around italic start") << u"***a* b**"_s << u"a"_s << u" b"_s << QString();
        QTest::newRow("italic inside bold") << u"**x *y* z**"_s << u"y"_s << u"x "_s << QString();
        QTest::newRow("bold inside italic") << u"*x **y** z*"_s << u"y"_s << QString() << u"x "_s;
    }

    void boldItalic()
    {
        QFETCH(QString, line);
        QFETCH(QString, boldItalic);
        QFETCH(QString, boldOnly);
        QFETCH(QString, italicOnly);
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        load(editor, line);
        auto check = [&](const QString &part, bool bold, bool italic) {
            if (part.isEmpty()) {
                return;
            }
            const int start = int(line.indexOf(part));
            for (int i = start; i < start + part.size(); ++i) {
                QVERIFY2(isBold(editor, 0, i) == bold, qPrintable(u"column %1 bold"_s.arg(i)));
                QVERIFY2(formatAt(editor, 0, i).fontItalic() == italic, qPrintable(u"column %1 italic"_s.arg(i)));
            }
        };
        check(boldItalic, true, true);
        check(boldOnly, true, false);
        check(italicOnly, false, true);
        // Every * and _ marker is hidden: none is left over as text.
        for (int i = 0; i < line.size(); ++i) {
            if (line.at(i) == u'*' || line.at(i) == u'_') {
                QVERIFY2(isHidden(editor, 0, i), qPrintable(u"marker at column %1 shows"_s.arg(i)));
            }
        }
    }

    // Issue #11: backslash escapes (https://spec.commonmark.org/0.31.2/#backslash-escapes).
    void backslashEscapes()
    {
        MarkdownEditor editor;
        editor.resize(900, 600);
        editor.show();
        const QString line = u"A \\*not italic\\* \\`not code\\` \\\\*real italic* `a\\*b` [x\\*y](https://example.com)"_s;
        load(editor, line);
        auto at = [&](const QString &needle, int offset = 0) {
            return int(line.indexOf(needle)) + offset;
        };
        // \* : the backslash hides, the asterisk shows, and nothing turns italic.
        QVERIFY(isHidden(editor, 0, at(u"\\*not"_s)));
        QVERIFY(!isHidden(editor, 0, at(u"\\*not"_s, 1)));
        QVERIFY(!formatAt(editor, 0, at(u"not italic"_s)).fontItalic());
        // \` : no code span.
        QVERIFY(isHidden(editor, 0, at(u"\\`not"_s)));
        QVERIFY(!isCode(editor, 0, at(u"not code"_s)));
        // \\ : an escaped backslash shows once, and the * after it is a real marker.
        QVERIFY(isHidden(editor, 0, at(u"\\\\*real"_s)));
        QVERIFY(!isHidden(editor, 0, at(u"\\\\*real"_s, 1)));
        QVERIFY(formatAt(editor, 0, at(u"real italic"_s)).fontItalic());
        // Inside a code span a backslash is literal.
        QVERIFY(isCode(editor, 0, at(u"a\\*b"_s, 1)));
        QVERIFY(!isHidden(editor, 0, at(u"a\\*b"_s, 1)));
        // An escape in link text doesn't stop the link.
        QVERIFY(formatAt(editor, 0, at(u"x\\*y"_s)).fontUnderline());
        QVERIFY(isHidden(editor, 0, at(u"x\\*y"_s, 1)));

        // On the cursor's line the backslash shows, like other markers.
        editor.setTextCursor(QTextCursor(editor.document()->firstBlock()));
        settle();
        QVERIFY(!isHidden(editor, 0, at(u"\\*not"_s)));
        QCOMPARE(editor.document()->firstBlock().text(), line); // the file is unchanged
    }

    void boldAcrossLines()
    {
        MarkdownEditor editor;
        load(editor, u"Start **bold\ntext** end"_s);
        QVERIFY(!isBold(editor, 0, 0)); // Start
        QVERIFY(isBold(editor, 0, 8)); // bold
        QVERIFY(isBold(editor, 1, 0)); // text
        QVERIFY(!isBold(editor, 1, 8)); // end
        QVERIFY(isHidden(editor, 0, 6)); // **
        QVERIFY(isHidden(editor, 1, 4)); // **
    }

    void italicStrikeAndCodeAcrossLines()
    {
        MarkdownEditor editor;
        load(editor, u"An *italic\nphrase* and ~~struck\nout~~ and `some\ncode` here"_s);
        QVERIFY(formatAt(editor, 1, 0).fontItalic()); // phrase
        QVERIFY(formatAt(editor, 2, 0).fontStrikeOut()); // out
        QVERIFY(isCode(editor, 2, 12)); // some
        QVERIFY(isCode(editor, 3, 0)); // code
        QVERIFY(!isCode(editor, 3, 6)); // here
    }

    void closingOnAnotherLineRestylesTheOpeningLine()
    {
        MarkdownEditor editor;
        load(editor, u"Start **bold\ntext end"_s);
        QVERIFY(!isBold(editor, 0, 8));

        insert(editor, 1, 4, u"**"_s); // "text** end"
        QVERIFY(isBold(editor, 0, 8)); // the line above was not edited, yet turns bold
        QVERIFY(isBold(editor, 1, 0));

        // A blank line splits the paragraph: neither half is bold any more.
        insert(editor, 0, 12, u"\n"_s);
        QVERIFY(!isBold(editor, 0, 8));
        QVERIFY(!isBold(editor, 2, 0));
    }

    void spansLongerThanTwentyLines()
    {
        MarkdownEditor editor;
        QStringList lines{u"Start **bold"_s};
        for (int i = 0; i < 40; ++i) {
            lines << u"middle line"_s;
        }
        lines << u"end** after"_s << u"and `code"_s;
        for (int i = 0; i < 30; ++i) {
            lines << u"inside"_s;
        }
        lines << u"code` done"_s;
        load(editor, lines.join(u'\n'));
        QVERIFY(isBold(editor, 0, 8)); // bold
        QVERIFY(isBold(editor, 20, 0)); // the middle, 20 lines from both ends
        QVERIFY(isBold(editor, 41, 0)); // end
        QVERIFY(!isBold(editor, 41, 6)); // after
        QVERIFY(isHidden(editor, 0, 6)); // the opening ** is 41 lines above its partner
        QVERIFY(isCode(editor, 58, 0)); // inside
        QVERIFY(!isCode(editor, 73, 6)); // done

        // Closing a long span restyles its first line, 40 lines up.
        MarkdownEditor second;
        lines = QStringList{u"Open **here"_s};
        for (int i = 0; i < 40; ++i) {
            lines << u"filler"_s;
        }
        lines << u"close here"_s;
        load(second, lines.join(u'\n'));
        QVERIFY(!isBold(second, 0, 8));
        insert(second, 41, 5, u"**"_s);
        QVERIFY(isBold(second, 0, 8));
        QVERIFY(isBold(second, 20, 0));
    }

    void separateParagraphsDoNotJoin()
    {
        MarkdownEditor editor;
        load(editor, u"One **a\n\nb** two"_s);
        QVERIFY(!isBold(editor, 0, 6));
        QVERIFY(!isBold(editor, 2, 0));
    }

    void headingsAndListItemsStartTheirOwnParagraph()
    {
        MarkdownEditor editor;
        load(editor, u"# Head **a\nb** text\n\n- one **c\n- two d** e"_s);
        QVERIFY(!isBold(editor, 1, 0));
        QVERIFY(!isBold(editor, 4, 6));
    }

    void listAndQuoteContinuationsJoin()
    {
        MarkdownEditor editor;
        load(editor, u"- item **a\n  b** rest\n\n> quote **c\n> d** rest"_s);
        QVERIFY(isBold(editor, 0, 9)); // a
        QVERIFY(isBold(editor, 1, 2)); // b
        QVERIFY(!isBold(editor, 1, 7)); // rest
        QVERIFY(isBold(editor, 3, 10)); // c
        QVERIFY(isBold(editor, 4, 2)); // d
    }

    void continuationIndentStaysOutOfCode()
    {
        MarkdownEditor editor;
        load(editor, u"- item `code\n  continued` rest"_s);
        QVERIFY(!isCode(editor, 1, 0)); // the indent
        QVERIFY(isCode(editor, 1, 2)); // continued
    }

    void unclosedMarkerDoesNotSwallowTheNextPair()
    {
        MarkdownEditor editor;
        load(editor, u"Stray **star\nthen **real** bold"_s);
        QVERIFY(!isBold(editor, 0, 8));
        QVERIFY(!isBold(editor, 1, 0)); // then
        QVERIFY(isBold(editor, 1, 7)); // real
    }

    void setextHeadings()
    {
        MarkdownEditor editor;
        load(editor, u"Title\n=====\n\nSection\n-------\n\nAfter a **break\n\n---\n\nrule** above"_s);
        const qreal body = formatAt(editor, 11, 0).fontPointSize();
        QVERIFY(formatAt(editor, 0, 0).fontPointSize() > formatAt(editor, 3, 0).fontPointSize()); // H1 > H2
        QVERIFY(formatAt(editor, 3, 0).fontPointSize() > body || body == 0);
        QVERIFY(isHidden(editor, 1, 0)); // the underlines hide
        QVERIFY(isHidden(editor, 4, 0));
        QVERIFY(!isHidden(editor, 9, 0)); // a --- after a blank line is a rule, still shown

        // Typing the underline turns the line above into a heading; deleting it turns it back.
        MarkdownEditor second;
        load(second, u"Plain line\nnext"_s);
        QTextCursor cursor(second.document()->findBlockByNumber(1));
        cursor.select(QTextCursor::BlockUnderCursor);
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.insertText(u"==="_s);
        second.moveCursor(QTextCursor::End);
        settle();
        QCOMPARE(second.document()->firstBlock().userState(), int(MarkdownHighlighter::SetextHeading1));
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.insertText(u"next"_s);
        settle();
        QCOMPARE(second.document()->firstBlock().userState(), int(MarkdownHighlighter::Normal));
    }

    void multiLineSetextHeadings()
    {
        MarkdownEditor editor;
        load(editor, u"Before\n\nFirst line\nsecond line\n===\n\nAfter"_s);
        const qreal body = formatAt(editor, 0, 0).fontPointSize();
        const qreal heading = formatAt(editor, 3, 0).fontPointSize();
        QVERIFY(heading > body);
        QCOMPARE(formatAt(editor, 2, 0).fontPointSize(), heading); // the first line is part of the heading too
        QVERIFY(isHidden(editor, 4, 0));

        // Turning the middle of the run into a list item ends the heading above it.
        MarkdownEditor second;
        load(second, u"One\ntwo\nthree\n---"_s);
        auto state = [&](int block) {
            return second.document()->findBlockByNumber(block).userState();
        };
        QCOMPARE(state(0), int(MarkdownHighlighter::SetextHeading2));
        insert(second, 1, 0, u"- "_s);
        QCOMPARE(state(0), int(MarkdownHighlighter::Normal));

        // Typing the underline under the last line turns every line above into the heading.
        MarkdownEditor third;
        load(third, u"Alpha\nbeta\ngamma"_s);
        insert(third, 2, 5, u"\n==="_s);
        for (int b = 0; b < 3; ++b) {
            QCOMPARE(third.document()->findBlockByNumber(b).userState(), int(MarkdownHighlighter::SetextHeading1));
        }
    }

    void headingActionJoinsMultiLineSetextHeadings()
    {
        MarkdownEditor editor;
        load(editor, u"Long\nheading\n===\n\nText"_s);
        editor.setTextCursor(QTextCursor(editor.document()->findBlockByNumber(1)));
        editor.setHeading(2);
        QVERIFY(editor.markdown().startsWith(u"## Long heading\n\nText"_s));
    }

    void headingActionConvertsSetextHeadings()
    {
        MarkdownEditor editor;
        load(editor, u"Title\n---\n\nText"_s);
        editor.setTextCursor(QTextCursor(editor.document()->firstBlock()));
        editor.setHeading(1);
        QVERIFY(editor.markdown().startsWith(u"# Title\n\nText"_s));
    }

    void listsInsideQuotes()
    {
        MarkdownEditor editor;
        load(editor, u"- plain\n\n> - first **a\n> - second b** c\n> 1. one"_s);
        const QColor marker = formatAt(editor, 0, 0).foreground().color();
        QCOMPARE(formatAt(editor, 2, 2).foreground().color(), marker); // the - after >
        QCOMPARE(formatAt(editor, 4, 2).foreground().color(), marker); // 1.
        QVERIFY(!isBold(editor, 3, 4)); // each item is its own paragraph: no bold across items

        // Enter continues the list inside the quote; Enter on an empty item leaves just the quote.
        MarkdownEditor typing;
        typing.show();
        typing.loadMarkdown(u"> - first"_s);
        typing.moveCursor(QTextCursor::End);
        QTest::keyClick(&typing, Qt::Key_Return);
        QCOMPARE(typing.document()->lastBlock().text(), u"> - "_s);
        QTest::keyClick(&typing, Qt::Key_Return);
        QCOMPARE(typing.document()->lastBlock().text(), u"> "_s);

        // Tab indents the item after the quote's prefix.
        typing.loadMarkdown(u"> - first\n> - second"_s);
        typing.moveCursor(QTextCursor::End);
        QTest::keyClick(&typing, Qt::Key_Tab);
        QCOMPARE(typing.document()->lastBlock().text(), u">   - second"_s);
        QTest::keyClick(&typing, Qt::Key_Backtab);
        QCOMPARE(typing.document()->lastBlock().text(), u"> - second"_s);
    }

    void activeLineShowsItsOwnMarkers()
    {
        MarkdownEditor editor;
        load(editor, u"Start **bold\ntext** end"_s);
        editor.setTextCursor(QTextCursor(editor.document()->findBlockByNumber(0)));
        settle();
        QVERIFY(!isHidden(editor, 0, 6)); // ** on the cursor's line shows
        QVERIFY(isHidden(editor, 1, 4)); // ** on the other line stays hidden
        QVERIFY(isBold(editor, 1, 0));
    }
};

QTEST_MAIN(ParagraphStylingTest)

#include "paragraphstylingtest.moc"
