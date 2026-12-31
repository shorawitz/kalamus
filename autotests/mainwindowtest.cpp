// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"
#include "kalamussettings.h"
#include "markdowneditor.h"
#include "settingsdialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFontComboBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTextBlock>
#include <QTextLayout>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <KToolBar>
#include <KColorSchemeManager>
#include <QAbstractItemModel>
#include <QStatusBar>
#include <QLabel>
#include <QToolButton>
#include <KXMLGUIFactory>
#include <QMenu>

#include <KActionCollection>
#include <KLocalizedString>
#include <KRecentFilesAction>
#include <KSharedConfig>

using namespace Qt::StringLiterals;

class MainWindowTest : public QObject
{
    Q_OBJECT

private:
    // Not under /tmp: KDE keeps temporary files off the recent list on purpose.
    std::unique_ptr<QTemporaryDir> m_dir;

    QString write(const QString &name, const QString &text)
    {
        const QString path = m_dir->filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) {
            return {};
        }
        file.write(text.toUtf8());
        return path;
    }

    static QStringList recent(MainWindow &window)
    {
        auto *action = qobject_cast<KRecentFilesAction *>(window.actionCollection()->action(u"file_open_recent"_s));
        QStringList out;
        if (action) {
            for (const QUrl &url : action->urls()) {
                out.append(QFileInfo(url.toLocalFile()).fileName());
            }
        }
        return out;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true); // a scratch config, not the user's
        QCoreApplication::setApplicationName(u"kalamus"_s); // so the window finds kalamusui.rc
        KLocalizedString::setApplicationDomain("kalamus");
        KSharedConfig::openConfig()->deleteGroup(u"Recent Files"_s);
        KalamusSettings::self()->setDefaults(); // a clean start, whatever an earlier run left
        KalamusSettings::self()->save();
        const QString scratch = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        QDir().mkpath(scratch);
        m_dir = std::make_unique<QTemporaryDir>(scratch + u"/kalamus-test-XXXXXX"_s);
        QVERIFY(m_dir->isValid());
    }

    void openedAndSavedFilesAreRecent()
    {
        const QString a = write(u"a.md"_s, u"# A"_s);
        const QString b = write(u"b.md"_s, u"# B"_s);
        {
            MainWindow window;
            window.openPath(a);
            window.openPath(b);
            QVERIFY(recent(window).size() >= 2);
            QVERIFY(recent(window).contains(u"a.md"_s) && recent(window).contains(u"b.md"_s));
            QVERIFY(window.actionCollection()->action(u"file_open_recent"_s)->isEnabled());
        }
        // A new window (the next run) still has them.
        MainWindow again;
        QVERIFY(recent(again).contains(u"a.md"_s));
        QVERIFY(recent(again).contains(u"b.md"_s));
    }

    void openedFileWrapsInsideTheWindow()
    {
        // The file is opened before the window shows, with the cursor on the first line (so
        // its "# " shows). Every line must fit; the end of the first one used to be cut off.
        const QString path = write(u"wrap.md"_s, u"# Reusable workflow design for the stage pipeline and the DevOps team accounts\n\nText\n"_s);
        MainWindow window;
        window.openPath(path);
        window.resize(1521, 1188);
        window.show();
        for (int i = 0; i < 50; ++i) {
            QCoreApplication::processEvents();
        }
        auto *editor = window.findChild<MarkdownEditor *>();
        QVERIFY2(editor->document()->textWidth() <= editor->viewport()->width(),
                 qPrintable(u"laid out for %1, shown in %2"_s.arg(editor->document()->textWidth()).arg(editor->viewport()->width())));
        const qreal width = editor->document()->textWidth() - 2 * editor->document()->documentMargin();
        for (QTextBlock block = editor->document()->firstBlock(); block.isValid(); block = block.next()) {
            for (int i = 0; i < block.layout()->lineCount(); ++i) {
                const qreal line = block.layout()->lineAt(i).naturalTextWidth();
                QVERIFY2(line <= width + 1, qPrintable(u"line %1 of block %2: %3 > %4"_s.arg(i).arg(block.blockNumber()).arg(line).arg(width)));
            }
        }
    }

    void pickingARecentFileOpensIt()
    {
        const QString c = write(u"c.md"_s, u"Hello from C"_s);
        MainWindow window;
        window.openPath(c);
        window.openPath(write(u"d.md"_s, u"D"_s));
        auto *action = qobject_cast<KRecentFilesAction *>(window.actionCollection()->action(u"file_open_recent"_s));
        Q_EMIT action->urlSelected(QUrl::fromLocalFile(c));
        QCOMPARE(window.findChild<MarkdownEditor *>()->markdown(), u"Hello from C"_s);
    }

    void aMissingFileIsDropped()
    {
        const QString gone = write(u"gone.md"_s, u"x"_s);
        MainWindow window;
        window.openPath(gone);
        window.openPath(write(u"e.md"_s, u"E"_s));
        QVERIFY(recent(window).contains(u"gone.md"_s));
        QFile::remove(gone);

        // Dismiss the "is no longer there" message.
        bool told = false;
        QTimer::singleShot(200, this, [&told] {
            if (QWidget *box = QApplication::activeModalWidget()) {
                told = true;
                box->close();
            }
        });
        auto *action = qobject_cast<KRecentFilesAction *>(window.actionCollection()->action(u"file_open_recent"_s));
        Q_EMIT action->urlSelected(QUrl::fromLocalFile(gone));
        QVERIFY(told);
        QVERIFY(!recent(window).contains(u"gone.md"_s));
    }

    void closeLeavesAnEmptyDocument()
    {
        const QString path = write(u"close.md"_s, u"# Close me"_s);
        MainWindow window;
        window.openPath(path);
        auto *editor = window.findChild<MarkdownEditor *>();
        QCOMPARE(editor->markdown(), u"# Close me"_s);

        QAction *close = window.actionCollection()->action(u"file_close"_s);
        QVERIFY(close);
        QCOMPARE(close->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_W));
        auto *file = qobject_cast<QMenu *>(window.guiFactory()->container(u"file"_s, &window));
        QVERIFY(file && file->actions().contains(close)); // in the File menu

        // Unsaved changes: cancelling the question keeps the document.
        editor->insertPlainText(u"more "_s);
        bool asked = false;
        QTimer::singleShot(200, this, [&asked] {
            if (QWidget *box = QApplication::activeModalWidget()) {
                asked = true;
                box->close(); // Cancel
            }
        });
        close->trigger();
        QVERIFY(asked);
        QVERIFY(editor->markdown().contains(u"Close me"_s));

        editor->document()->setModified(false);
        close->trigger();
        QCOMPARE(editor->markdown(), QString());
        QVERIFY(!window.windowTitle().contains(u"close.md"_s));
        QVERIFY(!editor->document()->isModified());

        // The next start doesn't reopen it.
        MainWindow again;
        again.restoreSession();
        QCOMPARE(again.findChild<MarkdownEditor *>()->markdown(), QString());
    }

    void darkModeSwitch()
    {
        MainWindow window;
        window.show();
        QAction *dark = window.actionCollection()->action(u"view_dark_mode"_s);
        QVERIFY(dark && dark->isCheckable());
        auto *button = window.statusBar()->findChild<QToolButton *>(u"darkModeButton"_s);
        QVERIFY(button);
        QCOMPARE(button->defaultAction(), dark);
        auto *view = qobject_cast<QMenu *>(window.guiFactory()->container(u"view"_s, &window));
        QVERIFY(view && view->actions().contains(dark));

        auto baseIsDark = [] {
            return QApplication::palette().color(QPalette::Base).lightness() < 128;
        };
        const bool wasDark = baseIsDark();
        QCOMPARE(dark->isChecked(), wasDark);

        dark->trigger(); // flips
        QCoreApplication::processEvents();
        QCOMPARE(baseIsDark(), !wasDark);
        QCOMPARE(dark->isChecked(), !wasDark);
        QCOMPARE(KColorSchemeManager::instance()->activeSchemeId(), wasDark ? u"BreezeLight"_s : u"BreezeDark"_s);

        dark->trigger(); // and back
        QCoreApplication::processEvents();
        QCOMPARE(baseIsDark(), wasDark);
        QCOMPARE(dark->isChecked(), wasDark);

        // Back to following the system, as the other tests expect.
        KColorSchemeManager::instance()->activateScheme(KColorSchemeManager::instance()->model()->index(0, 0));
    }

    void wordAndCharacterCountInTheStatusBar()
    {
        const QString path = write(u"words.md"_s, u"# Hello world\n\nThree [more](https://example.com) words here."_s);
        MainWindow window;
        window.openPath(path);
        auto *label = window.statusBar()->findChild<QLabel *>(u"wordCount"_s);
        QVERIFY(label);
        QTRY_COMPARE(label->text(), u"6 words · 33 characters"_s);

        auto *editor = window.findChild<MarkdownEditor *>();
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText(u" And one"_s);
        QTRY_COMPARE(label->text(), u"8 words · 41 characters"_s);

        QTextCursor cursor(editor->document());
        cursor.movePosition(QTextCursor::Start);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor); // "# Hello world"
        editor->setTextCursor(cursor);
        QCOMPARE(label->text(), u"2 of 8 words · 11 of 41 characters"_s);

        editor->moveCursor(QTextCursor::End);
        QCOMPARE(label->text(), u"8 words · 41 characters"_s);
    }

    void clearListIsRemembered()
    {
        {
            MainWindow window;
            window.openPath(write(u"f.md"_s, u"F"_s));
            auto *action = qobject_cast<KRecentFilesAction *>(window.actionCollection()->action(u"file_open_recent"_s));
            action->clear();
        }
        MainWindow again;
        QCOMPARE(recent(again), QStringList());
    }

    void settingsDialogAppliesToTheEditor()
    {
        MainWindow window;
        window.openPath(write(u"s.md"_s, u"Text with `code` in it."_s));
        auto *editor = window.findChild<MarkdownEditor *>();
        QCOMPARE(editor->readableWidth(), MarkdownEditor::DefaultReadableWidth);

        SettingsDialog dialog(&window);
        QObject::connect(&dialog, &KConfigDialog::settingsChanged, &window, [&window] {
            QMetaObject::invokeMethod(&window, "applySettings");
        });
        auto *width = dialog.findChild<QSpinBox *>(u"kcfg_ReadableWidth"_s);
        auto *limit = dialog.findChild<QCheckBox *>(u"kcfg_LimitLineWidth"_s);
        auto *spelling = dialog.findChild<QCheckBox *>(u"kcfg_Enabled"_s);
        auto *remote = dialog.findChild<QCheckBox *>(u"kcfg_LoadRemoteImages"_s);
        auto *codeFont = dialog.findChild<QFontComboBox *>(u"kcfg_CodeFont"_s);
        QVERIFY(width && limit && spelling && remote && codeFont);
        QVERIFY(limit->isChecked());

        width->setValue(80);
        spelling->setChecked(false);
        remote->setChecked(false);
        QFont mono(u"DejaVu Sans Mono"_s);
        codeFont->setCurrentFont(mono);
        QPushButton *apply = dialog.button(QDialogButtonBox::Apply);
        QVERIFY(apply->isEnabled());
        apply->click();

        QCOMPARE(KalamusSettings::readableWidth(), 80);
        QCOMPARE(editor->readableWidth(), 80);
        QVERIFY(!editor->spellCheckingEnabled());
        QVERIFY(!editor->loadRemoteImages());
        // The Tools menu switch follows the dialog.
        QVERIFY(!window.actionCollection()->action(u"tools_spelling_auto"_s)->isChecked());

        // Code spans use the chosen family.
        const auto formats = editor->document()->firstBlock().layout()->formats();
        bool found = false;
        for (const auto &range : formats) {
            if (editor->document()->firstBlock().text().mid(range.start, range.length) == u"code"_s) {
                found = range.format.fontFamilies().toStringList().contains(codeFont->currentFont().family());
            }
        }
        QVERIFY(found);

        // Defaults puts everything back.
        dialog.button(QDialogButtonBox::RestoreDefaults)->click();
        QCoreApplication::processEvents(); // the dialog updates its buttons on the next pass
        apply->click();
        QCOMPARE(editor->readableWidth(), MarkdownEditor::DefaultReadableWidth);
        QVERIFY(editor->spellCheckingEnabled());
        QVERIFY(editor->loadRemoteImages());
    }

    void menuSwitchesSaveSettings()
    {
        MainWindow window;
        QAction *limit = window.actionCollection()->action(u"view_limit_line_width"_s);
        QVERIFY(limit->isChecked());
        limit->trigger();
        QVERIFY(!KalamusSettings::limitLineWidth());
        QVERIFY(!window.findChild<MarkdownEditor *>()->limitLineWidth());
        limit->trigger();
        QVERIFY(KalamusSettings::limitLineWidth());
    }

    // View > WYSIWYG Editing: on by default, saved, and shown in Configure Kalamus.
    void wysiwygSwitch()
    {
        {
            MainWindow window;
            QAction *wysiwyg = window.actionCollection()->action(u"view_wysiwyg"_s);
            QVERIFY(wysiwyg);
            QVERIFY(wysiwyg->isCheckable());
            QVERIFY(wysiwyg->isChecked());
            QCOMPARE(wysiwyg->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Slash));
            auto *editor = window.findChild<MarkdownEditor *>();
            QVERIFY(editor->isWysiwyg());
            wysiwyg->trigger();
            QVERIFY(!KalamusSettings::wysiwyg());
            QVERIFY(!editor->isWysiwyg());
        }
        // The next window starts in Markdown source, and the dialog agrees.
        MainWindow window;
        QVERIFY(!window.findChild<MarkdownEditor *>()->isWysiwyg());
        QVERIFY(!window.actionCollection()->action(u"view_wysiwyg"_s)->isChecked());
        {
            SettingsDialog dialog(&window);
            auto *box = dialog.findChild<QCheckBox *>(u"kcfg_Wysiwyg"_s);
            QVERIFY(box);
            QVERIFY(!box->isChecked());
        }
        window.actionCollection()->action(u"view_wysiwyg"_s)->trigger();
        QVERIFY(KalamusSettings::wysiwyg());
        QVERIFY(window.findChild<MarkdownEditor *>()->isWysiwyg());
    }

    void settingsActionExists()
    {
        MainWindow window;
        QVERIFY(window.actionCollection()->action(u"options_configure"_s));
    }

    void toolbarOrder()
    {
        MainWindow window;
        QStringList names;
        for (QAction *action : window.toolBar(u"mainToolBar"_s)->actions()) {
            names.append(action->isSeparator() ? u"|"_s : action->objectName());
        }
        QCOMPARE(names.join(u' '),
                 u"file_new file_open file_open_folder file_save file_save_as | edit_undo edit_redo | edit_cut edit_copy edit_paste | "
                 "format_bold format_italic format_strikethrough format_code format_code_block format_link insert_image table_insert"_s);
    }
};

QTEST_MAIN(MainWindowTest)
#include "mainwindowtest.moc"
