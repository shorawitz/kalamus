// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "exporter.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QPrinter>
#include <QTest>
#include <QTextBlock>
#include <QTextDocument>

using namespace Qt::StringLiterals;

class ExporterTest : public QObject
{
    Q_OBJECT

private:
    const QString m_markdown = u"# Title\n\n**bold** ~~gone~~\n\n- [x] done\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\n$E = mc^2$\n"_s;

private Q_SLOTS:
    void textStats_data()
    {
        QTest::addColumn<QString>("markdown");
        QTest::addColumn<int>("words");
        QTest::addColumn<int>("characters");
        QTest::newRow("empty") << QString() << 0 << 0;
        QTest::newRow("plain") << u"One two three."_s << 3 << 14;
        QTest::newRow("markers don't count") << u"# Title\n\n**bold** and *it* ~~gone~~ `code`\n\n- item\n> quote"_s << 8 << 35;
        QTest::newRow("list numbers don't count") << u"1. first\n2. second"_s << 2 << 11;
        QTest::newRow("link text, not the address") << u"See [the docs](https://example.com/a/b) now"_s << 4 << 16;
        QTest::newRow("image doesn't count") << u"![a photo](images/photo-1.png) Caption"_s << 1 << 8;
        QTest::newRow("raw HTML doesn't count") << u"<br> Hi <b>there</b>"_s << 2 << 9; // the space after <br> is text
        QTest::newRow("contractions and hyphens") << u"Don't stop: well-known e-mail"_s << 4 << 29;
        QTest::newRow("numbers") << u"Version 2.5 has 1,000 fixes. End.Next"_s << 7 << 37;
        QTest::newRow("table cells") << u"| Name | Age |\n|---|---|\n| Ann | 30 |"_s << 4 << 12;
        QTest::newRow("code block") << u"```python\nprint(x)\n```"_s << 2 << 8;
        QTest::newRow("lines of a paragraph join with a space") << u"one\ntwo"_s << 2 << 7;
        QTest::newRow("other scripts") << u"Café naïve Ελληνικά"_s << 3 << 19;
        QTest::newRow("accents and emoji are one character") << u"e\u0301 \U0001F44D\U0001F3FD"_s << 1 << 3;
    }

    void textStats()
    {
        QFETCH(QString, markdown);
        QFETCH(int, words);
        QFETCH(int, characters);
        const auto stats = Exporter::textStats(markdown);
        QCOMPARE(stats.words, words);
        QCOMPARE(stats.characters, characters);
    }

    void htmlHasGfmFeatures()
    {
        const QString html = Exporter::toHtmlFragment(m_markdown);
        QVERIFY(html.contains(u"<h1>Title</h1>"_s));
        QVERIFY(html.contains(u"<strong>bold</strong>"_s));
        QVERIFY(html.contains(u"<del>gone</del>"_s));
        QVERIFY(html.contains(u"<table>"_s));
        QVERIFY(html.contains(u"checkbox"_s));
        QVERIFY(html.contains(u"$E = mc^2$"_s)); // left for KaTeX
    }

    void htmlKeepsLatexIntact()
    {
        const QString md = u"Set $\\{x \\mid x > 0\\}$ and `$code$`.\n\n$$\n\\frac{a}{b} \\\\ c\n$$\n\nTwo: $a$ and $b$.\n"_s;
        const QString html = Exporter::toHtmlDocument(md, u"t"_s);
        QVERIFY2(html.contains(u"<span class=\"math\">$\\{x \\mid x &gt; 0\\}$</span>"_s), qPrintable(html));
        QVERIFY(html.contains(u"<div class=\"math\">$$\\frac{a}{b} \\\\ c$$</div>"_s));
        QVERIFY(html.contains(u"<code>$code$</code>"_s));
        QVERIFY(html.contains(u"<span class=\"math\">$a$</span> and <span class=\"math\">$b$</span>"_s));
        QVERIFY(!html.contains(u"KALAMUSMATH"_s));
    }

    // Issue #9: a ```` block holding a ``` block is code to the end, so its $...$ stays literal.
    void longerFencesHoldShorterOnes()
    {
        const QString md = u"````\n```\n$x$\n```\n````\n\nAfter $y$.\n"_s;
        const QString html = Exporter::toHtmlDocument(md, u"t"_s);
        QVERIFY2(!html.contains(u"<span class=\"math\">$x$"_s), qPrintable(html));
        QVERIFY(html.contains(u"$x$"_s));
        QVERIFY(html.contains(u"<span class=\"math\">$y$</span>"_s));
    }

    void codeBlocksAreColored()
    {
        const QString html = Exporter::toHtmlDocument(u"```cpp\nif (a < b && c) { return \"x\"; }\n```\n"_s, u"t"_s);
        QVERIFY(html.contains(u"<pre lang=\"cpp\"><code>"_s));
        QVERIFY(html.contains(u"<span class=\"hl"_s));
        QVERIFY(html.contains(u"@media (prefers-color-scheme: dark)"_s));
        // The code reads the same once the colour spans are taken out.
        QString text = html.section(u"<code>"_s, 1).section(u"</code>"_s, 0, 0);
        text.remove(QRegularExpression(u"<[^>]+>"_s));
        QCOMPARE(text, u"if (a &lt; b &amp;&amp; c) { return &quot;x&quot;; }\n"_s);
    }

    void unknownLanguagesStayPlain()
    {
        const QString md = u"```nosuchlanguage\nx = 1\n```\n\n```\nplain\n```\n"_s;
        QCOMPARE(Exporter::toHtmlDocument(md, u"t"_s).count(u"<span class=\"hl"_s), 0);
    }

    void shebangPicksTheLanguage()
    {
        const QString html = Exporter::toHtmlDocument(u"```\n#!/usr/bin/env python3\nimport os\n```\n"_s, u"t"_s);
        QVERIFY(html.contains(u"<span class=\"hl"_s));
    }

    void pdfWithMath()
    {
        QTemporaryDir dir;
        QString error;
        const QString plain = dir.filePath(u"plain.pdf"_s);
        const QString math = dir.filePath(u"math.pdf"_s);
        QVERIFY(Exporter::exportPdf(u"Text E = mc2\n"_s, dir.path(), plain, &error));
        QVERIFY2(Exporter::exportPdf(u"Text $E = mc^2$\n\n$$\\int_0^1 x\\,dx$$\n"_s, dir.path(), math, &error), qPrintable(error));
        QVERIFY(QFileInfo(math).size() > QFileInfo(plain).size()); // images embedded
        if (const QString keep = qEnvironmentVariable("KALAMUS_KEEP_EXPORTS"); !keep.isEmpty()) {
            QFile::copy(math, keep + u"/math.pdf"_s); // for looking at the result by eye
        }
    }

    void pdfFitsLargeImages()
    {
        QTemporaryDir dir;
        QImage image(3000, 500, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(dir.filePath(u"wide pic.png"_s)));
        const QString out = dir.filePath(u"images.pdf"_s);
        QString error;
        const QString plain = dir.filePath(u"plain.pdf"_s);
        QVERIFY(Exporter::exportPdf(u"Before\n\nAfter\n"_s, dir.path(), plain, &error));
        QVERIFY2(Exporter::exportPdf(u"Before\n\n![wide](<wide pic.png>)\n\n![web](https://example.com/x.png)\n\nAfter\n"_s, dir.path(), out, &error),
                 qPrintable(error));
        QVERIFY(QFileInfo(out).size() > QFileInfo(plain).size() + 1000); // the picture is embedded
        if (const QString keep = qEnvironmentVariable("KALAMUS_KEEP_EXPORTS"); !keep.isEmpty()) {
            QFile::copy(out, keep + u"/images.pdf"_s);
        }
    }

    void pdfFitsImagesInTableColumns()
    {
        QTemporaryDir dir;
        QImage image(3000, 500, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(dir.filePath(u"wide.png"_s)));
        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        QTextDocument doc;
        Exporter::buildPrintDocument(u"| Name | Notes | Picture |\n|---|---|---|\n| a | b | ![](wide.png) |\n\n![](wide.png)\n"_s, dir.path(), printer, doc);

        QList<qreal> widths; // of the images, in document order
        for (QTextBlock block = doc.begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                if (const QTextFormat f = it.fragment().charFormat(); f.isImageFormat()) {
                    widths.append(f.toImageFormat().width());
                }
            }
        }
        QCOMPARE(widths.size(), 2);
        // In a 3-column table the image gets at most a third of the width it gets on its own,
        // so the table stays on the page (Qt cuts off what sticks out).
        QVERIFY2(widths.at(0) <= widths.at(1) / 3, qPrintable(u"%1 vs %2"_s.arg(widths.at(0)).arg(widths.at(1))));
        QVERIFY(widths.at(0) > 50);
    }

    void pdfIsWritten()
    {
        QTemporaryDir dir;
        const QString out = dir.filePath(u"out.pdf"_s);
        QString error;
        QVERIFY2(Exporter::exportPdf(m_markdown, dir.path(), out, &error), qPrintable(error));
        QVERIFY(QFileInfo(out).size() > 1000);
    }

    void pandocDocx()
    {
        if (!Exporter::pandocAvailable()) {
            QSKIP("pandoc not installed");
        }
        QTemporaryDir dir;
        const QString out = dir.filePath(u"out.docx"_s);
        QString error;
        QVERIFY2(Exporter::exportWithPandoc(m_markdown, u"docx"_s, dir.path(), out, &error), qPrintable(error));
        QVERIFY(QFileInfo(out).size() > 1000);
    }
};

QTEST_MAIN(ExporterTest)
#include "exportertest.moc"
