// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Real-world sample documents (autotests/samples): they open, every line can be edited
// in turn, and the file comes back exactly as it was.

#include "exporter.h"
#include "markdowneditor.h"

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
        QTest::newRow("ejemplo-markdown-completo") << u"ejemplo-markdown-completo.md"_s;
        QTest::newRow("velotype-test") << u"velotype-test.md"_s;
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

        // Your file is the truth: styling never changes the Markdown.
        QCOMPARE(editor.markdown(), markdown);

        QVERIFY(Exporter::textStats(markdown).words > 100);
        QVERIFY(Exporter::toHtmlFragment(markdown).contains(u"<table>"_s));
    }
};

QTEST_MAIN(SampleDocumentsTest)
#include "sampledocumentstest.moc"
