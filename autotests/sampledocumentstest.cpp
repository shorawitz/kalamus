// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Real-world sample documents (autotests/samples): they open, every line can be edited
// in turn, and the file comes back exactly as it was.

#include "exporter.h"
#include "markdowneditor.h"
#include "markdownhighlighter.h"

#include <KLocalizedString>
#include <QElapsedTimer>
#include <QFile>
#include <QTest>
#include <QTextBlock>

using namespace Qt::StringLiterals;

class SampleDocumentsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        KLocalizedString::setApplicationDomain("kalamus");
    }

    void opens_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QList<int>>("codeLines");
        QTest::addColumn<QList<int>>("proseLines");
        // A ```` block holding a ``` block (257-261); the sections after it are prose.
        QTest::newRow("ejemplo-markdown-completo") << u"ejemplo-markdown-completo.md"_s << QList<int>{257, 258, 259, 260, 371, 372, 93, 94, 142, 143, 502, 503} << QList<int>{261, 265, 269, 300, 373, 375, 95, 96, 144, 508};
        // ```inline ``code``...``` is a code span (84); the real blocks below still work.
        QTest::newRow("velotype-test") << u"velotype-test.md"_s << QList<int>{160, 161, 207, 208, 216, 217, 195, 196, 534, 535, 561, 562, 688, 689}
                                       << QList<int>{84, 86, 104, 136, 214, 220, 199, 536, 563, 565, 690};
    }

    void opens()
    {
        QFETCH(QString, name);
        QFile file(QStringLiteral(KALAMUS_SAMPLES_DIR) + u'/' + name);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.errorString()));
        const QString markdown = QString::fromUtf8(file.readAll());

        MarkdownEditor editor;
        editor.setLoadRemoteImages(false); // no network in tests
        editor.resize(900, 700);
        editor.show();

        QElapsedTimer timer;
        timer.start();
        editor.loadMarkdown(markdown);
        QCoreApplication::processEvents();

        // Visit every line, as someone moving through the document would: each one shows
        // its markers while the cursor is on it and hides them again after.
        for (QTextBlock block = editor.document()->firstBlock(); block.isValid(); block = block.next()) {
            QTextCursor cursor(block);
            editor.setTextCursor(cursor);
            QCoreApplication::processEvents();
        }
        editor.moveCursor(QTextCursor::End);
        QCoreApplication::processEvents();
        const qint64 elapsed = timer.elapsed();
        QVERIFY2(elapsed < 30000, qPrintable(u"%1 ms to open and visit every line"_s.arg(elapsed)));

        // Issue #9: code fences end where CommonMark says. Every line listed is (or isn't) code.
        QFETCH(QList<int>, codeLines);
        QFETCH(QList<int>, proseLines);
        auto fenced = [&](int line) { // 1-based, as in the file
            const int state = editor.document()->findBlockByNumber(line - 1).userState();
            return state == MarkdownHighlighter::FencedBacktick || state == MarkdownHighlighter::FencedTilde;
        };
        for (int line : std::as_const(codeLines)) {
            QVERIFY2(fenced(line), qPrintable(u"line %1 should be code"_s.arg(line)));
        }
        for (int line : std::as_const(proseLines)) {
            QVERIFY2(!fenced(line), qPrintable(u"line %1 should not be code"_s.arg(line)));
        }

        // Your file is the truth: styling never changes the Markdown.
        QCOMPARE(editor.markdown(), markdown);

        QVERIFY(Exporter::textStats(markdown).words > 100);
        QVERIFY(Exporter::toHtmlFragment(markdown).contains(u"<table>"_s));
    }
};

QTEST_MAIN(SampleDocumentsTest)
#include "sampledocumentstest.moc"
