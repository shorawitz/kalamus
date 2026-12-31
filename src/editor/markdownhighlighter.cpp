// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "markdownhighlighter.h"
#include "markdownfence.h"
#include "codehighlighter.h"
#include "markdowntable.h"
#include "mathrenderer.h"
#include "spellchecker.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QScreen>

#include <cmath>
#include <utility>
#include <QPalette>
#include <QRegularExpression>
#include <QTextDocument>

using namespace Qt::StringLiterals;

namespace
{
// Block-level patterns
const QRegularExpression kHeading(uR"(^ {0,3}(#{1,6})(?:[ \t]+|$))"_s);
// The === or --- line under a "setext" heading.
const QRegularExpression kSetextUnderline(uR"(^ {0,3}(=+|-+)[ \t]*$)"_s);
const QRegularExpression kRule(uR"(^ {0,3}([-*_])(?:[ \t]*\1){2,}[ \t]*$)"_s);
const QRegularExpression kQuote(uR"(^ {0,3}(?:>[ \t]?)+)"_s);
// No ^: it is matched with AnchorAtOffsetMatchOption, after a quote's > prefix when there is one.
const QRegularExpression kList(uR"(([ \t]*)([-*+]|\d{1,9}[.)])([ \t]+)(\[[ xX]\][ \t]+)?)"_s);
const QRegularExpression kRefDefinition(uR"(^ {0,3}\[[^\]]+\]:[ \t])"_s);

// Inline patterns. They run on a whole paragraph on a whole paragraph, so a span may cross a line break ([\s\S]).
const QRegularExpression kInlineDisplayMath(uR"((?<![\\$])\$\$(?=\S)([^$\n]+?)(?<=\S)\$\$)"_s);
const QRegularExpression kInlineMath(uR"((?<![\\$])\$(?=\S)([^$\n]+?)(?<=\S)\$(?![\d$]))"_s);
// Destinations may be <in angle brackets> (then they can contain spaces).
// A link destination may hold balanced parentheses, e.g. https://en.wikipedia.org/wiki/C_(language).
#define KALAMUS_DESTINATION R"((?:[^()\s]|\((?:[^()\s]|\([^()\s]*\))*\))*)"
const QRegularExpression kImage(uR"(!\[([^\]\n]*)\]\((<[^>\n]*>|)" KALAMUS_DESTINATION R"()(?:[ \t]+"[^"]*")?\))"_s);
// [![alt](image)](link), as in README badges.
const QRegularExpression kLinkedImage(uR"(\[!\[([^\]\n]*)\]\((<[^>\n]*>|)" KALAMUS_DESTINATION R"()(?:[ \t]+"[^"]*")?\)\]\(()" KALAMUS_DESTINATION R"()(?:[ \t]+"[^"]*")?\))"_s);
const QRegularExpression kLink(uR"((?<!!)\[([^\]]+)\]\(()" KALAMUS_DESTINATION R"()(?:[ \t]+"[^"]*")?\))"_s);
#undef KALAMUS_DESTINATION
// <scheme:...> and <name@example.com> (CommonMark 6.5), and bare web addresses.
const QRegularExpression kAngleAutoLink(
    uR"(<([A-Za-z][A-Za-z0-9+.\-]{1,31}:[^<>\s]*|[A-Za-z0-9.!#$%&'*+/=?^_`{|}~\-]+@[A-Za-z0-9](?:[A-Za-z0-9\-]{0,61}[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9\-]{0,61}[A-Za-z0-9])?)*)>)"_s);
const QRegularExpression kBareLink(uR"(\bhttps?://[^\s<>()]+[^\s<>().,;:!?'")\]])"_s);
// Bold and strike stop at the next same marker, so an unclosed ** cannot swallow the next pair.
const QRegularExpression kCommentStart(uR"(^ {0,3}<!--)"_s);
const QRegularExpression kBoldItalic(uR"((?<![*_])(\*\*\*|___)(?=\S)((?:(?!\1)[\s\S])+?)(?<=\S)\1(?![*_]))"_s);
const QRegularExpression kBold(uR"((\*\*|__)(?=\S)((?:(?!\1)[\s\S])+?)(?<=\S)\1)"_s);
const QRegularExpression kItalic(uR"((?<![*\w])(\*|_)(?=[^\s*_])([\s\S]+?)(?<=[^\s*_])\1(?![*\w]))"_s);
const QRegularExpression kStrike(uR"(~~(?=\S)((?:(?!~~)[\s\S])+?)(?<=\S)~~)"_s);

// Paragraphs: emphasis and code spans may run across the lines of one paragraph.
// How far up and down a line looks for the rest of its paragraph. The lines of a paragraph
// share what one of them found (see highlightParagraphLine), so the reach can be long.
constexpr int kParagraphReach = 1000;
// How many text lines above an === or --- underline may belong to its heading.
constexpr int kSetextReach = 20;

struct LineInfo {
    enum Kind {
        Blank,
        Breaker, ///< a line that is never part of a paragraph (heading, fence, rule, table ...)
        ItemStart, ///< a list item: starts a paragraph that later lines may continue
        Text, ///< plain text: continues the paragraph above, if any
    };
    Kind kind = Text;
    int quoteDepth = 0;
    int contentStart = 0; ///< after any > and list marker
};

/// @p styled: the block's state is up to date (the blocks above the one being styled); a setext
/// heading line then has its own state. @p checkSetext: also look below for an === or ---
/// underline (lines met walking down a paragraph skip it: the line they continue would be
/// part of that heading too).
/// A line as a table row: without the block quote markers in front of it.
QString tableText(const QString &line)
{
    return line.mid(MarkdownTable::quotePrefixLength(line));
}

/// How deep in block quotes a line is (tables only continue at the same depth).
int quoteDepth(const QString &line)
{
    return int(QStringView(line).left(MarkdownTable::quotePrefixLength(line)).count(u'>'));
}

int leadingSpaces(QStringView text)
{
    int n = 0;
    while (n < text.size() && text.at(n) == u' ') {
        ++n;
    }
    return n;
}

/// For a line indented @p indent spaces (after any quote markers): the column where the text
/// of a list item above starts, if the line can belong to that item (at most 3 spaces past
/// it, as a code fence in a nested item is), else -1.
int listContentColumn(const QTextBlock &block, int indent)
{
    int checked = 0;
    for (QTextBlock b = block.previous(); b.isValid() && checked < 200; b = b.previous(), ++checked) {
        const QString text = tableText(b.text());
        if (text.trimmed().isEmpty()) {
            continue;
        }
        if (const auto m = kList.match(text, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption); m.hasMatch()) {
            const int column = int(m.capturedEnd(3)); // after the marker and its spaces
            if (indent >= column && indent - column <= 3) {
                return column;
            }
        }
        if (leadingSpaces(text) == 0 && !kList.match(text, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption).hasMatch()) {
            return -1; // an unindented line that isn't an item: no list above
        }
    }
    return -1;
}

LineInfo classify(const QTextBlock &block, bool styled, bool checkSetext = true)
{
    const QString text = block.text();
    LineInfo info;
    if (text.trimmed().isEmpty()) {
        info.kind = LineInfo::Blank;
        return info;
    }
    if ((styled && block.userState() > 0) || (block.blockNumber() == 0 && text == u"---"_s) || MarkdownFence::opening(text) || MarkdownFence::opening(tableText(text).trimmed()) || kCommentStart.match(text).hasMatch()
        || text.trimmed().startsWith(u"$$"_s) || kHeading.match(text).hasMatch() || kRule.match(text).hasMatch()
        || kRefDefinition.match(text).hasMatch() || kSetextUnderline.match(text).hasMatch()
        || (!styled && checkSetext && MarkdownHighlighter::setextLevel(block) > 0)
        || (text.contains(u'|') && (MarkdownTable::isDelimiterRow(tableText(text)) || MarkdownTable::isDelimiterRow(tableText(block.next().text()))))) {
        info.kind = LineInfo::Breaker;
        return info;
    }
    if (const auto m = kQuote.match(text); m.hasMatch()) {
        info.quoteDepth = int(m.captured(0).count(u'>'));
        info.contentStart = m.capturedEnd(0);
        if (info.contentStart == text.size()) {
            info.kind = LineInfo::Blank; // ">" alone separates paragraphs in a quote
            return info;
        }
        if (kHeading.match(text.mid(info.contentStart)).hasMatch()) {
            info.kind = LineInfo::Breaker; // a heading in the quote is never part of a paragraph
            return info;
        }
    }
    if (const auto m = kList.match(text, info.contentStart, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
        m.hasMatch()) {
        info.kind = LineInfo::ItemStart;
        info.contentStart = m.capturedEnd(0);
    }
    // A continuation line's indent is not part of the text (it would show inside a code span).
    while (info.contentStart < text.size() && (text.at(info.contentStart) == u' ' || text.at(info.contentStart) == u'\t')) {
        ++info.contentStart;
    }
    return info;
}

/// Whether @p lower continues the paragraph of the line above it, @p upper.
bool continues(const LineInfo &upper, const LineInfo &lower)
{
    // A line without > after a quote still belongs to the quote's paragraph ("lazy" continuation).
    return (upper.kind == LineInfo::Text || upper.kind == LineInfo::ItemStart) && lower.kind == LineInfo::Text
        && (lower.quoteDepth == upper.quoteDepth || lower.quoteDepth == 0);
}

/// What other lines of a paragraph can see of this line: its kind and its emphasis and code
/// markers with the characters beside them. Typing ordinary words leaves it unchanged.
size_t paragraphKey(const QString &text, const LineInfo &info)
{
    auto kindOf = [&](qsizetype i) {
        if (i < 0 || i >= text.size() || text.at(i).isSpace()) {
            return u' ';
        }
        return text.at(i).isLetterOrNumber() || text.at(i) == u'_' ? u'w' : u'.';
    };
    QString key = QString::number(int(info.kind)) + QString::number(info.quoteDepth) + QString::number(text.count(u"://"_s));
    for (qsizetype i = info.contentStart; i < text.size(); ++i) {
        if (QStringView(u"*_~`$[]()!<>\\").contains(text.at(i))) {
            key += kindOf(i - 1);
            key += text.at(i);
            key += kindOf(i + 1);
        }
    }
    return qHash(key);
}

/// The first and last line of the paragraph @p block is in (both @p block when it stands alone).
/// @p contentStarts, if given, gets where each line's text starts (after > and list markers).
void paragraphExtent(const QTextBlock &block, QTextBlock *first, QTextBlock *last, QList<int> *contentStarts = nullptr)
{
    *first = *last = block;
    const LineInfo self = classify(block, false);
    if (contentStarts) {
        *contentStarts = {self.contentStart};
    }
    if (self.kind == LineInfo::Blank || self.kind == LineInfo::Breaker) {
        return;
    }
    LineInfo below = self;
    for (int n = 0; n < kParagraphReach; ++n) {
        const QTextBlock above = first->previous();
        if (!above.isValid()) {
            break;
        }
        const LineInfo info = classify(above, true);
        if (!continues(info, below)) {
            break;
        }
        if (contentStarts) {
            contentStarts->prepend(info.contentStart);
        }
        *first = above;
        below = info;
    }
    LineInfo above = self;
    for (int n = 0; n < kParagraphReach; ++n) {
        const QTextBlock next = last->next();
        if (!next.isValid()) {
            break;
        }
        const LineInfo info = classify(next, false, false);
        if (!continues(above, info)) {
            break;
        }
        if (contentStarts) {
            contentStarts->append(info.contentStart);
        }
        *last = next;
        above = info;
    }
}

} // namespace

MarkdownHighlighter::MarkdownHighlighter(QTextDocument *document)
    : QSyntaxHighlighter(document)
{
    refreshStyles();
    m_blockCount = document->blockCount();

    // An edit can change how the other lines of its paragraph look: "**" typed on one line
    // closes a bold opened on another, or a new blank line splits a paragraph in two.
    // QSyntaxHighlighter only re-styles the edited lines, so re-style their paragraphs too.
    // Changes inside a line are caught in flush(); here, line breaks added or removed.
    connect(document, &QTextDocument::contentsChange, this, [this](int position, int, int added) {
        if (this->document()->blockCount() == m_blockCount) {
            return;
        }
        m_blockCount = this->document()->blockCount();
        const QTextBlock first = this->document()->findBlock(position);
        QTextBlock last = this->document()->findBlock(position + added);
        if (!last.isValid()) {
            last = this->document()->lastBlock();
        }
        if (first.isValid()) {
            queueParagraphRestyle(first.previous().isValid() ? first.previous() : first);
            queueParagraphRestyle(last.next().isValid() ? last.next() : last);
        }
    });
}

void MarkdownHighlighter::queueParagraphRestyle(const QTextBlock &block)
{
    m_pendingParagraphs.append(QTextCursor(block));
    if (!m_paragraphRestyleQueued) {
        m_paragraphRestyleQueued = true;
        QMetaObject::invokeMethod(this, &MarkdownHighlighter::restyleEditedParagraphs, Qt::QueuedConnection);
    }
}

void MarkdownHighlighter::restyleEditedParagraphs()
{
    m_paragraphRestyleQueued = false;
    const auto pending = std::exchange(m_pendingParagraphs, {});
    if (pending.isEmpty()) {
        return;
    }
    // From the line before the edit to the line after it, widened to whole paragraphs.
    int from = -1;
    int to = -1;
    for (const QTextCursor &cursor : pending) {
        if (cursor.isNull()) {
            continue;
        }
        QTextBlock first;
        QTextBlock last;
        paragraphExtent(cursor.block(), &first, &last);
        from = from < 0 ? first.blockNumber() : qMin(from, first.blockNumber());
        to = qMax(to, last.blockNumber());
    }
    if (from < 0) {
        return;
    }
    bool changed = false;
    m_restylingParagraphs = true;
    for (QTextBlock b = document()->findBlockByNumber(from); b.isValid() && b.blockNumber() <= to; b = b.next()) {
        const auto before = b.layout()->formats();
        rehighlightBlock(b);
        changed = changed || b.layout()->formats() != before;
    }
    m_restylingParagraphs = false;
    if (changed) {
        Q_EMIT restyled();
    }
}

void MarkdownHighlighter::refreshStyles()
{
    clearParagraphCache();
    const QPalette pal = QGuiApplication::palette();
    const QFont base = document()->defaultFont();
    const qreal size = base.pointSizeF() > 0 ? base.pointSizeF() : 11.0;
    const QFont fixed = m_codeFont.family().isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : m_codeFont;
    const QColor dim = pal.color(QPalette::PlaceholderText);

    m_hidden = QTextCharFormat();
    m_hidden.setForeground(Qt::transparent);
    // Hidden markers must take no space: a 1pt font at 1% letter spacing (measured:
    // 18 characters < 0.5px). Don't go below 1pt: a size that rounds to 0px sends Qt
    // through every fallback font, which took seconds per file.
    m_hidden.setFontPointSize(1);
    m_hidden.setFontLetterSpacingType(QFont::PercentageSpacing);
    m_hidden.setFontLetterSpacing(1);

    m_strut = QTextCharFormat();
    m_strut.setForeground(Qt::transparent);

    m_marker = QTextCharFormat();
    m_marker.setForeground(dim);

    static constexpr qreal scale[6] = {1.9, 1.55, 1.3, 1.15, 1.05, 1.0};
    for (int i = 0; i < 6; ++i) {
        m_heading[i] = QTextCharFormat();
        m_heading[i].setFontWeight(QFont::Bold);
        m_heading[i].setFontPointSize(size * scale[i]);
    }
    m_heading[5].setForeground(dim);

    m_bold = QTextCharFormat();
    m_bold.setFontWeight(QFont::Bold);

    m_italic = QTextCharFormat();
    m_italic.setFontItalic(true);

    m_strike = QTextCharFormat();
    m_strike.setFontStrikeOut(true);

    m_code = QTextCharFormat();
    m_code.setFontFamilies({fixed.family()});
    m_code.setBackground(pal.color(QPalette::AlternateBase));

    // Code blocks get a full-width background from the editor, so no per-character one.
    m_codeBlock = QTextCharFormat();
    m_codeBlock.setFontFamilies({fixed.family()});
    CodeHighlighter::instance().setDarkTheme(pal.color(QPalette::Base).lightness() < 128);

    // HTML comments stay visible as dimmed source, as in Typora; they never reach an export.
    m_comment = QTextCharFormat();
    m_comment.setForeground(dim);

    m_fence = QTextCharFormat();
    m_fence.setFontFamilies({fixed.family()});
    m_fence.setForeground(dim);

    m_link = QTextCharFormat();
    m_link.setForeground(pal.color(QPalette::Link));
    m_link.setFontUnderline(true);

    m_image = QTextCharFormat();
    m_image.setForeground(pal.color(QPalette::Link));
    m_image.setFontItalic(true);

    m_imageError = m_image;
    m_imageError.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    m_imageError.setUnderlineColor(QColor(0xda, 0x44, 0x53));

    m_quote = QTextCharFormat();
    m_quote.setForeground(dim);
    m_quote.setFontItalic(true);

    m_listMarker = QTextCharFormat();
    m_listMarker.setForeground(pal.color(QPalette::Highlight));
    m_listMarker.setFontWeight(QFont::Bold);

    m_taskDone = QTextCharFormat();
    m_taskDone.setForeground(dim);
    m_taskDone.setFontStrikeOut(true);

    m_math = QTextCharFormat();
    m_math.setFontFamilies({fixed.family()});
    m_math.setForeground(pal.color(QPalette::LinkVisited));

    m_mathError = m_math;
    m_mathError.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    m_mathError.setUnderlineColor(QColor(0xda, 0x44, 0x53)); // Breeze negative text

    m_table = QTextCharFormat();
    m_table.setFontFamilies({fixed.family()});

    m_tableHeader = m_table;
    m_tableHeader.setFontWeight(QFont::Bold);

    m_misspelled = QTextCharFormat();
    m_misspelled.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
    m_misspelled.setUnderlineColor(QColor(0xda, 0x44, 0x53)); // Breeze "negative" red

    m_meta = QTextCharFormat();
    m_meta.setFontFamilies({fixed.family()});
    m_meta.setForeground(dim);

    rehighlight();
}

void MarkdownHighlighter::setActiveBlock(const QTextBlock &block)
{
    m_cursorBlock = QTextCursor(block);
    updateActiveRange();
}

bool MarkdownHighlighter::isActive(const QTextBlock &block) const
{
    if (m_sourceMode) {
        return true;
    }
    if (m_activeFirst.isNull() || m_activeLast.isNull()) {
        return false;
    }
    const int n = block.blockNumber();
    return n >= m_activeFirst.block().blockNumber() && n <= m_activeLast.block().blockNumber();
}

void MarkdownHighlighter::setSourceMode(bool on)
{
    if (on == m_sourceMode) {
        return;
    }
    m_sourceMode = on;
    clearParagraphCache();
}

bool MarkdownHighlighter::sourceMode() const
{
    return m_sourceMode;
}

bool MarkdownHighlighter::isSetextCandidate(const QString &text)
{
    // Plain paragraph text: not blank, not a list item or quote (those take the underline as their own).
    return !text.trimmed().isEmpty() && !kQuote.match(text).hasMatch() && !kList.match(text, 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption).hasMatch() && !kHeading.match(text).hasMatch()
        && !MarkdownFence::opening(text) && !kCommentStart.match(text).hasMatch() && !kRule.match(text).hasMatch() && !kSetextUnderline.match(text).hasMatch();
}

int MarkdownHighlighter::setextLevel(const QTextBlock &block)
{
    // Every line asks, so first look cheaply for an underline before the next blank line.
    auto underlineLevel = [](const QString &text) {
        int i = 0;
        while (i < text.size() && i < 4 && text.at(i) == u' ') {
            ++i;
        }
        if (i == 4 || i == text.size() || (text.at(i) != u'=' && text.at(i) != u'-')) {
            return 0;
        }
        return kSetextUnderline.match(text).hasMatch() ? (text.at(i) == u'=' ? 1 : 2) : 0;
    };
    QTextBlock underline = block.next();
    int level = 0;
    for (int i = 0; i < kSetextReach && underline.isValid(); ++i, underline = underline.next()) {
        const QString text = underline.text();
        if ((level = underlineLevel(text)) > 0 || text.trimmed().isEmpty()) {
            break;
        }
    }
    if (level == 0) {
        return 0;
    }
    for (QTextBlock b = block; b != underline; b = b.next()) {
        if (!isSetextCandidate(b.text())) {
            return 0;
        }
    }
    return level;
}

void MarkdownHighlighter::updateActiveRange()
{
    if (m_cursorBlock.isNull()) {
        return;
    }
    QTextBlock first = m_cursorBlock.block();
    QTextBlock last = first;
    if (isTableState(first.userState())) {
        while (first.userState() != TableHeader && first.previous().isValid() && isTableState(first.previous().userState())) {
            first = first.previous();
        }
        while (last.next().isValid() && (last.next().userState() == TableDelimiter || last.next().userState() == TableRow)) {
            last = last.next();
        }
    } else if (first.userState() == FencedBacktick || first.userState() == FencedTilde
               || (first.previous().isValid() && (first.previous().userState() == FencedBacktick || first.previous().userState() == FencedTilde))) {
        // A fenced code block shows its fences while the cursor is anywhere in it.
        while (first.previous().isValid() && (first.previous().userState() == FencedBacktick || first.previous().userState() == FencedTilde)) {
            first = first.previous();
        }
        while ((last.userState() == FencedBacktick || last.userState() == FencedTilde) && last.next().isValid()) {
            last = last.next();
        }
    } else if (first.userState() == SetextHeading1 || first.userState() == SetextHeading2 || first.userState() == SetextUnderline) {
        // The underline shows while editing any line of the heading.
        auto isHeading = [](const QTextBlock &b) {
            return b.userState() == SetextHeading1 || b.userState() == SetextHeading2;
        };
        while (first.previous().isValid() && isHeading(first.previous())) {
            first = first.previous();
        }
        while (isHeading(last) && last.next().isValid()) {
            last = last.next();
        }
    } else if (first.userState() == MathBlock || first.userState() == MathBlockEnd) {
        // A $$ block shows as source in full while the cursor is anywhere in it.
        while (first.previous().isValid() && first.previous().userState() == MathBlock) {
            first = first.previous();
        }
        while (last.userState() == MathBlock && last.next().isValid()) {
            last = last.next();
        }
    }

    const QTextBlock oldFirst = m_activeFirst.isNull() ? QTextBlock() : m_activeFirst.block();
    const QTextBlock oldLast = m_activeLast.isNull() ? QTextBlock() : m_activeLast.block();
    if (oldFirst == first && oldLast == last) {
        return;
    }
    m_activeFirst = QTextCursor(first);
    m_activeLast = QTextCursor(last);

    auto restyle = [this](QTextBlock from, const QTextBlock &to) {
        if (!from.isValid() || !to.isValid()) {
            return;
        }
        for (; from.isValid() && from.blockNumber() <= to.blockNumber(); from = from.next()) {
            rehighlightBlock(from);
        }
    };
    restyle(oldFirst, oldLast);
    restyle(first, last);
}

void MarkdownHighlighter::followFenceLength()
{
    // A longer or shorter opening fence moves where the block ends, but the lines in between
    // keep their state, so QSyntaxHighlighter wouldn't re-check them: pass it down by hand.
    const auto *before = dynamic_cast<BlockRenderData *>(currentBlock().userData());
    if (before && (before->fenceLength != m_fenceLength || before->fenceQuote != m_fenceQuote || before->fenceIndent != m_fenceIndent)) {
        scheduleRehighlight(currentBlock().next());
    }
}

void MarkdownHighlighter::scheduleRehighlight(const QTextBlock &block)
{
    if (!block.isValid()) {
        return;
    }
    QMetaObject::invokeMethod(
        this,
        [this, tracked = QTextCursor(block)] {
            if (!tracked.isNull()) {
                rehighlightBlock(tracked.block());
                updateActiveRange(); // the block may have just become (or stopped being) a table
                Q_EMIT restyled();
            }
        },
        Qt::QueuedConnection);
}

void MarkdownHighlighter::highlightBlock(const QString &text)
{
    const int prev = qMax(previousBlockState(), 0);
    const bool active = isActive(currentBlock());
    FormatList formats(text.size());

    auto apply = [&](int start, int length, const QTextCharFormat &fmt) {
        const int end = qMin<int>(text.size(), start + length);
        for (int i = qMax(0, start); i < end; ++i) {
            formats[i].merge(fmt);
        }
    };
    auto syntax = [&](int start, int length) {
        apply(start, length, active ? m_marker : m_hidden);
    };

    const int oldState = currentBlockState();
    setCurrentBlockState(Normal);
    m_mathSpans.clear();
    m_imageSpans.clear();
    m_codeLanguage.clear();
    m_codeState = {};
    m_fenceLength = 0;
    m_fenceQuote = 0;
    m_fenceIndent = 0;
    m_fenceOffset = 0;

    // YAML front matter at the very top of the file.
    if (currentBlock().blockNumber() == 0 && text == u"---"_s) {
        apply(0, text.size(), m_meta);
        setCurrentBlockState(FrontMatter);
        return flush(formats);
    }
    if (prev == FrontMatter) {
        apply(0, text.size(), m_meta);
        if (text != u"---"_s && text != u"..."_s) {
            setCurrentBlockState(FrontMatter);
        }
        return flush(formats);
    }

    // Inside a fenced code block.
    const auto *above = dynamic_cast<BlockRenderData *>(currentBlock().previous().userData());
    const int fenceQuote = above ? above->fenceQuote : 0;
    // A code block in a quote ends with the quote, like CommonMark's containers.
    if ((prev == FencedBacktick || prev == FencedTilde) && quoteDepth(text) >= fenceQuote) {
        // Only a fence of the same marker, at least as long as the opening one, closes the
        // block: a ```` block can hold a ``` one. The length travels down from the opening line,
        // with the quote and list indentation its lines sit behind.
        const QChar fenceChar = prev == FencedBacktick ? u'`' : u'~';
        const int fenceLength = above && above->fenceLength > 0 ? above->fenceLength : 3;
        const int fenceIndent = above ? above->fenceIndent : 0;
        const int quote = fenceQuote > 0 ? MarkdownTable::quotePrefixLength(text) : 0;
        const int indent = qMin(fenceIndent, leadingSpaces(QStringView(text).mid(quote)));
        if (MarkdownFence::closes(text.mid(quote + indent), fenceChar, fenceLength)) {
            apply(0, quote, m_marker);
            apply(quote, text.size() - quote, active ? m_fence : m_hidden);
            return flush(formats);
        }
        setCurrentBlockState(prev);
        m_fenceLength = fenceLength;
        m_fenceQuote = fenceQuote;
        m_fenceIndent = fenceIndent;
        followFenceLength();
        apply(0, quote, m_marker);
        apply(quote, text.size() - quote, m_codeBlock);

        // Syntax colours, carrying the highlighter's state from line to line.
        if (above && !above->codeLanguage.isEmpty()) {
            const auto definition = CodeHighlighter::instance().definitionFor(above->codeLanguage);
            if (definition.isValid()) {
                QList<CodeHighlighter::Span> spans;
                m_codeState = CodeHighlighter::instance().highlight(text.mid(quote), above->codeState, definition, &spans);
                m_codeLanguage = above->codeLanguage;
                for (const auto &span : std::as_const(spans)) {
                    apply(quote + span.start, span.length, span.format);
                }
                // A change here (e.g. an unclosed comment) can change every line below, but
                // QSyntaxHighlighter only moves on when the block's int state changes.
                const auto *before = dynamic_cast<BlockRenderData *>(currentBlock().userData());
                const QTextBlock next = currentBlock().next();
                if (before ? !(before->codeState == m_codeState) : next.userData() != nullptr) {
                    scheduleRehighlight(next);
                }
            }
        }
        return flush(formats);
    }

    // Inside a $$ math block.
    if (prev == MathBlock) {
        setCurrentBlockState(text.trimmed().endsWith(u"$$"_s) ? MathBlockEnd : MathBlock);
        // When the opening line shows the rendered formula, the rest of the source collapses.
        QTextBlock opening = currentBlock().previous();
        while (opening.previous().isValid() && opening.previous().userState() == MathBlock) {
            opening = opening.previous();
        }
        const auto *data = dynamic_cast<BlockRenderData *>(opening.userData());
        const bool rendered = !active && data && !data->math.isEmpty() && data->math.first().display;
        apply(0, text.size(), rendered ? m_hidden : m_math);
        return flush(formats);
    }

    // An HTML comment block (CommonMark's HTML block type 2): from a line starting with <!--
    // to the line holding -->, blank lines included. Shown as dimmed source; nothing in it
    // is Markdown, so it holds no headings, lists or emphasis.
    if (prev == HtmlComment || kCommentStart.match(text).hasMatch()) {
        const int searchFrom = prev == HtmlComment ? 0 : int(text.indexOf(u"<!--"_s)) + 2; // <!--> ends at once
        setCurrentBlockState(text.indexOf(u"-->"_s, searchFrom) >= 0 ? HtmlCommentEnd : HtmlComment);
        apply(0, text.size(), m_comment);
        return flush(formats);
    }

    // A table header is decided by looking at the next line, which QSyntaxHighlighter
    // does not re-check when that line changes. Re-style the line above when needed.
    // A table may sit inside a block quote: its rows are read without the "> " in front.
    const int quote = MarkdownTable::quotePrefixLength(text);
    const QString row = text.mid(quote);
    const bool delimiterRow = MarkdownTable::isDelimiterRow(row);
    const QTextBlock previous = currentBlock().previous();
    if (prev == TableHeader && !delimiterRow) {
        scheduleRehighlight(previous);
    } else if (delimiterRow && prev != TableHeader && prev != TableDelimiter && prev != TableRow && tableText(previous.text()).contains(u'|')) {
        scheduleRehighlight(previous);
    }

    // A fence may sit in a quote ("> ```") or in a nested list item, indented to the item's
    // text: it's read from there.
    const int fenceQuoteLength = MarkdownTable::quotePrefixLength(text);
    int fenceIndent = 0;
    if (const int lead = leadingSpaces(QStringView(text).mid(fenceQuoteLength)); lead >= 4) {
        fenceIndent = qMax(0, listContentColumn(currentBlock(), lead));
    }
    if (const auto fence = MarkdownFence::opening(text.mid(fenceQuoteLength + fenceIndent))) {
        const int base = fenceQuoteLength + fenceIndent;
        setCurrentBlockState(fence->marker == u'`' ? FencedBacktick : FencedTilde);
        m_fenceLength = fence->length;
        m_fenceQuote = quoteDepth(text);
        m_fenceIndent = fenceIndent;
        if (base > 0) {
            m_fenceOffset = base + leadingSpaces(QStringView(text).mid(base));
        }
        followFenceLength();
        // ```lang: the lines below are coloured as that language.
        m_codeLanguage = text.mid(base + fence->end).trimmed().section(u' ', 0, 0);
        apply(0, fenceQuoteLength, m_marker);
        apply(fenceQuoteLength, text.size() - fenceQuoteLength, m_fence);
        if (!active) {
            // Only the language name stays, dimmed; a list item's indent stays too.
            const int hideFrom = base > 0 ? m_fenceOffset : 0;
            apply(hideFrom, base + fence->end - hideFrom, m_hidden);
        }
        if (m_codeLanguage.isEmpty()) {
            // No language named: a script's "#!" line can tell us.
            m_codeLanguage = CodeHighlighter::languageFromShebang(currentBlock().next().text());
        }
        if (m_codeLanguage.isEmpty()) {
            m_codeLanguage = u" "_s; // still mark the block, for its background
        }
        return flush(formats);
    }

    if (const QString t = text.trimmed(); t.startsWith(u"$$"_s)) {
        const bool singleLine = t.size() > 4 && t.endsWith(u"$$"_s);
        setCurrentBlockState(singleLine ? MathLine : MathBlock);
        if (!active) {
            int last = -1;
            const QString latex = singleLine ? t.mid(2, t.size() - 4).trimmed() : displayMathSource(currentBlock(), &last);
            if (!latex.isEmpty()) {
                const auto metrics = MathRenderer::instance().measure(latex, true, mathPixelSize(true));
                if (!metrics.ok) {
                    apply(0, text.size(), m_mathError);
                    return flush(formats);
                }
                // Collapse the source to one line tall enough for the formula; the editor paints it.
                constexpr qreal padding = 4;
                apply(0, text.size(), m_hidden);
                formats[0] = mathStrut(metrics.ascent + padding, metrics.descent + padding, 0, text.at(0), true);
                m_mathSpans.append({0, int(text.size()), latex, true});
                return flush(formats);
            }
        }
        apply(0, text.size(), m_math);
        return flush(formats);
    }

    if (const auto m = kHeading.match(text); m.hasMatch()) {
        const int level = m.capturedLength(1);
        apply(0, text.size(), m_heading[level - 1]);
        syntax(0, m.capturedEnd(0));
        highlightInline(text, m.capturedEnd(0), formats, active);
        return flush(formats);
    }

    // The underline of a setext heading. The heading line above decides (it looks at this
    // line); when this line changes, that decision may change too.
    const bool underline = kSetextUnderline.match(text).hasMatch();
    const bool underHeading = prev == SetextHeading1 || prev == SetextHeading2;
    if (underline != underHeading && previous.isValid() && (underHeading || isSetextCandidate(previous.text()))) {
        // Every text line of the heading, not just the nearest one.
        QTextBlock b = previous;
        for (int i = 0; i < kSetextReach && b.isValid() && isSetextCandidate(b.text()); ++i, b = b.previous()) {
            scheduleRehighlight(b);
        }
    }
    if (underline && underHeading) {
        setCurrentBlockState(SetextUnderline);
        apply(0, text.size(), active ? m_marker : m_hidden);
        return flush(formats);
    }

    if (kRule.match(text).hasMatch()) {
        apply(0, text.size(), m_marker);
        return flush(formats);
    }

    if (kRefDefinition.match(text).hasMatch()) {
        apply(0, text.size(), m_marker);
        return flush(formats);
    }

    if (row.contains(u'|')) {
        const int depth = quoteDepth(text);
        int tableState = Normal;
        if (prev == TableHeader && delimiterRow) {
            tableState = TableDelimiter;
        } else if ((prev == TableDelimiter || prev == TableRow) && !row.trimmed().isEmpty() && quoteDepth(previous.text()) == depth) {
            tableState = TableRow;
        } else if (const QTextBlock next = currentBlock().next(); next.isValid() && quoteDepth(next.text()) == depth
                   && MarkdownTable::isDelimiterRow(tableText(next.text()))
                   && MarkdownTable::splitRow(tableText(next.text())).size() == MarkdownTable::splitRow(row).size()) {
            tableState = TableHeader;
        }

        if (tableState != Normal) {
            setCurrentBlockState(tableState);
            if (!active) {
                // The editor paints this table as a grid. Collapse the source; rows keep
                // one invisible full-size character so each grid row gets a line's height.
                // In a quote the "> " stays, and the grid is drawn after it.
                apply(0, text.size(), m_hidden);
                if (tableState != TableDelimiter) {
                    QTextCharFormat marker = m_marker; // full size, not the hidden text's
                    marker.setFontPointSize(document()->defaultFont().pointSizeF());
                    marker.setFontLetterSpacingType(QFont::PercentageSpacing);
                    marker.setFontLetterSpacing(100);
                    for (int i = 0; i < quote; ++i) {
                        formats[i] = marker;
                    }
                    formats[quote] = tableRowStrut(currentBlock());
                }
                return flush(formats);
            }
            apply(0, quote, m_marker);
            apply(quote, text.size() - quote, tableState == TableHeader ? m_tableHeader : m_table);
            if (tableState == TableDelimiter) {
                apply(0, text.size(), m_marker);
                return flush(formats);
            }
            for (int i = quote; i < text.size(); ++i) {
                if (text.at(i) == u'|' && (i == 0 || text.at(i - 1) != u'\\')) {
                    apply(i, 1, m_marker);
                }
            }
            highlightInline(text, quote, formats, active);
            return flush(formats);
        }
    }

    // Heading text underlined with === (level 1) or --- (level 2).
    // A line that stops or starts being part of a heading changes the lines above it too.
    const int wasLevel = oldState == SetextHeading1 ? 1 : oldState == SetextHeading2 ? 2 : 0;
    const int level = setextLevel(currentBlock());
    if (level != wasLevel && previous.isValid() && isSetextCandidate(previous.text())) {
        scheduleRehighlight(previous);
    }
    if (level > 0) {
        setCurrentBlockState(level == 1 ? SetextHeading1 : SetextHeading2);
        apply(0, text.size(), m_heading[level - 1]);
        highlightInline(text, 0, formats, active);
        return flush(formats);
    }

    int offset = 0;
    if (const auto m = kQuote.match(text); m.hasMatch()) {
        offset = m.capturedEnd(0);
        apply(0, offset, m_marker);
        // A heading inside the quote ("> ## Title"): a heading, in the quote's colour.
        if (const auto h = kHeading.match(text.mid(offset)); h.hasMatch()) {
            const int level = h.capturedLength(1);
            QTextCharFormat heading = m_heading[level - 1];
            heading.setForeground(m_quote.foreground());
            apply(offset, text.size() - offset, heading);
            syntax(offset, h.capturedEnd(0));
            highlightInline(text, offset + h.capturedEnd(0), formats, active);
            return flush(formats);
        }
        apply(offset, text.size() - offset, m_quote);
    }

    if (const auto m = kList.match(text, offset, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
        m.hasMatch()) {
        apply(m.capturedStart(2), m.capturedLength(2), m_listMarker);
        if (m.capturedLength(4) > 0) {
            apply(m.capturedStart(4), 3, m_listMarker);
            if (m.captured(4).at(1) != u' ') {
                apply(m.capturedEnd(4), text.size() - m.capturedEnd(4), m_taskDone);
            }
        }
        offset = m.capturedEnd(0);
    }

    highlightParagraphLine(text, offset, formats, active);
    flush(formats);
}

void MarkdownHighlighter::highlightParagraphLine(const QString &text, int offset, FormatList &formats, bool active)
{
    // The other lines of the paragraph are styled right after this one and find the same
    // paragraph; finding it again for each of them made long paragraphs slow. An edit to any
    // of its lines styles that line at once, which finds its text changed and looks again.
    const int number = currentBlock().blockNumber();
    ParagraphExtent &extent = m_paragraphExtent;
    if (!extent.valid || extent.blockCount != document()->blockCount() || number < extent.first
        || number >= extent.first + extent.texts.size() || extent.texts.at(number - extent.first) != text) {
        QTextBlock first;
        QTextBlock last;
        paragraphExtent(currentBlock(), &first, &last, &extent.contentStarts);
        extent.valid = true;
        extent.blockCount = document()->blockCount();
        extent.first = first.blockNumber();
        extent.texts.clear();
        for (QTextBlock b = first;; b = b.next()) {
            extent.texts.append(b.text());
            if (b == last) {
                break;
            }
        }
        // The paragraph's text (markers like > and - left out), styled as one.
        extent.paragraph.clear();
        extent.lineStarts.clear();
        for (int index = 0; index < extent.texts.size(); ++index) {
            if (index > 0) {
                extent.paragraph += u'\n';
            }
            extent.lineStarts.append(int(extent.paragraph.size()));
            extent.paragraph += QStringView(extent.texts.at(index)).mid(extent.contentStarts.at(index));
        }
        queueParagraphCacheClear();
    }
    if (extent.texts.size() == 1) {
        highlightInline(text, offset, formats, active);
        return;
    }

    // Style the whole paragraph, then keep this line's part.
    const int index = number - extent.first;
    const QString &paragraph = extent.paragraph;
    const int contentStart = extent.contentStarts.at(index);
    offset = qMax(offset, contentStart);
    const int lineStart = extent.lineStarts.at(index) + (offset - contentStart);
    const int length = int(text.size()) - offset;
    const InlineStyles &styles = paragraphStyles(paragraph, active);
    applyStyles(styles, lineStart, formats, offset, length);
    spellCheck(paragraph, lineStart, lineStart + length, styles.taken, formats, offset - lineStart);

    // Formulas and images never cross a line; keep this line's, at this line's offsets.
    auto keepOwn = [&](const auto &spans, auto &own) {
        for (auto span : spans) {
            if (span.start >= lineStart && span.start + span.length <= lineStart + length) {
                span.start += offset - lineStart;
                own.append(span);
            }
        }
    };
    keepOwn(styles.math, m_mathSpans);
    keepOwn(styles.images, m_imageSpans);
}

namespace
{
/// The characters a backslash can escape (CommonMark 2.4).
bool isAsciiPunctuation(QChar c)
{
    return c.unicode() < 128 && QStringView(u"!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~").contains(c);
}
} // namespace

MarkdownHighlighter::InlineStyles MarkdownHighlighter::inlineStyles(const QString &text, int from, bool active) const
{
    InlineStyles result;
    result.formats.resize(text.size());
    result.replaced.resize(text.size(), false);
    result.taken.resize(text.size(), false);
    FormatList &formats = result.formats;
    QList<bool> &taken = result.taken;
    auto replace = [&](int at, const QTextCharFormat &fmt) {
        formats[at] = fmt;
        result.replaced[at] = true;
    };

    auto apply = [&](int start, int length, const QTextCharFormat &fmt) {
        const int end = qMin<int>(text.size(), start + length);
        for (int i = qMax(0, start); i < end; ++i) {
            formats[i].merge(fmt);
        }
    };
    auto syntax = [&](int start, int length) {
        apply(start, length, active ? m_marker : m_hidden);
    };
    auto isFree = [&](int start, int length) {
        for (int i = start; i < start + length; ++i) {
            if (taken[i]) {
                return false;
            }
        }
        return true;
    };
    auto take = [&](int start, int length) {
        for (int i = start; i < start + length; ++i) {
            taken[i] = true;
        }
    };

    // Code spans and backslash escapes first, in one pass from left to right, as CommonMark
    // reads them: an escaped backtick can't open a code span, and inside a code span a
    // backslash is just a backslash. Nothing inside a code span is Markdown, and an escaped
    // character is never a marker.
    const int n = text.size();
    QList<int> escapes;
    for (int i = from; i < n;) {
        if (text.at(i) == u'\\' && i + 1 < n && isAsciiPunctuation(text.at(i + 1))) {
            escapes.append(i); // the backslash hides like a marker; the character shows as itself
            take(i, 2);
            i += 2;
            continue;
        }
        if (text.at(i) == u'<' && QStringView(text).mid(i).startsWith(u"<!--")) {
            // An inline HTML comment: <!-->, <!---> or <!-- ... -->. Dimmed, never Markdown.
            int end = -1;
            if (QStringView(text).mid(i).startsWith(u"<!-->")) {
                end = i + 5;
            } else if (QStringView(text).mid(i).startsWith(u"<!--->")) {
                end = i + 6;
            } else if (const int close = int(text.indexOf(u"-->"_s, i + 4)); close >= 0) {
                end = close + 3;
            }
            if (end > 0) {
                apply(i, end - i, m_comment);
                take(i, end - i);
                i = end;
                continue;
            }
        }
        if (text.at(i) != u'`') {
            ++i;
            continue;
        }
        int ticks = 0;
        while (i + ticks < n && text.at(i + ticks) == u'`') {
            ++ticks;
        }
        // The span ends at the next run of exactly as many backticks.
        int close = -1;
        for (int j = i + ticks; j < n;) {
            if (text.at(j) != u'`') {
                ++j;
                continue;
            }
            int run = 0;
            while (j + run < n && text.at(j + run) == u'`') {
                ++run;
            }
            if (run == ticks) {
                close = j;
                break;
            }
            j += run;
        }
        if (close < 0) {
            i += ticks; // no closing run: the backticks are just text
            continue;
        }
        syntax(i, ticks);
        apply(i + ticks, close - i - ticks, m_code);
        syntax(close, ticks);
        take(i, close + ticks - i);
        i = close + ticks;
    }

    // $$...$$ inside a paragraph renders in display style but stays in the line.
    for (const auto *pattern : {&kInlineDisplayMath, &kInlineMath}) {
        const bool displayStyle = pattern == &kInlineDisplayMath;
        for (auto it = pattern->globalMatch(text, from); it.hasNext();) {
            const auto m = it.next();
            if (!isFree(m.capturedStart(0), m.capturedLength(0))) {
                continue;
            }
            const int start = m.capturedStart(0);
            const int length = m.capturedLength(0);
            take(start, length);
            if (active) {
                apply(start, length, m_math);
                continue;
            }
            const QString latex = (displayStyle ? u"\\displaystyle "_s : QString()) + m.captured(1);
            const auto metrics = MathRenderer::instance().measure(latex, false, mathPixelSize(false));
            if (!metrics.ok) {
                apply(start, length, m_mathError);
                continue;
            }
            // Hide the source; its first character reserves the formula's width and height.
            apply(start, length, m_hidden);
            replace(start, mathStrut(metrics.ascent, metrics.descent, metrics.width, text.at(start)));
            result.math.append({start, length, latex, false});
        }
    }

    // Images: drawn in place when the cursor is elsewhere and the image has loaded.
    // Their hidden source reserves the image's width and height on the line.
    auto renderImage = [&](int start, int length, const QString &destination) {
        if (active || !m_imageCache) {
            return false;
        }
        const QUrl url = m_imageCache->resolve(destination);
        if (m_imageCache->status(url) != ImageCache::Status::Ready) {
            return false;
        }
        const QImage image = m_imageCache->image(url);
        QSizeF size = QSizeF(image.size()) / image.devicePixelRatio();
        // A few pixels short of the full width: Qt's text layout rounds advances, and an
        // overflow of even one pixel would make the page scroll sideways.
        const qreal maxWidth = m_contentWidth - 4;
        if (m_contentWidth > 0 && size.width() > maxWidth) {
            size = size.scaled(maxWidth, size.height() * maxWidth / size.width(), Qt::KeepAspectRatio);
        }
        // Small images (badges, icons) sit on the baseline like text. Taller ones get a line
        // exactly their height and sit on its bottom, so no gap opens up below them.
        const QFontMetricsF metrics(document()->defaultFont());
        const bool tall = size.height() > metrics.ascent() + metrics.descent();
        apply(start, length, m_hidden);
        replace(start, mathStrut(size.height(), 0, size.width(), text.at(start), tall));
        result.images.append({start, length, url, size, tall});
        take(start, length);
        return true;
    };
    auto imageFailed = [&](const QString &destination) {
        return !active && m_imageCache && m_imageCache->status(m_imageCache->resolve(destination)) == ImageCache::Status::Failed;
    };

    for (auto it = kLinkedImage.globalMatch(text, from); it.hasNext();) {
        const auto m = it.next();
        if (!isFree(m.capturedStart(0), m.capturedLength(0))) {
            continue;
        }
        renderImage(m.capturedStart(0), m.capturedLength(0), m.captured(2));
    }

    for (auto it = kImage.globalMatch(text, from); it.hasNext();) {
        const auto m = it.next();
        if (!isFree(m.capturedStart(0), m.capturedLength(0))) {
            continue;
        }
        if (renderImage(m.capturedStart(0), m.capturedLength(0), m.captured(2))) {
            continue;
        }
        syntax(m.capturedStart(0), 2); // ![
        apply(m.capturedStart(1), m.capturedLength(1), imageFailed(m.captured(2)) ? m_imageError : m_image);
        syntax(m.capturedEnd(1), m.capturedEnd(0) - m.capturedEnd(1)); // ](url)
        take(m.capturedStart(0), m.capturedLength(0));
    }

    for (auto it = kLink.globalMatch(text, from); it.hasNext();) {
        const auto m = it.next();
        // The brackets and the URL must be real markers; the link text may hold escapes or code.
        if (!isFree(m.capturedStart(0), 1) || !isFree(m.capturedEnd(1), m.capturedEnd(0) - m.capturedEnd(1))) {
            continue;
        }
        syntax(m.capturedStart(0), 1); // [
        apply(m.capturedStart(1), m.capturedLength(1), m_link);
        syntax(m.capturedEnd(1), m.capturedEnd(0) - m.capturedEnd(1)); // ](url)
        // The link text may still carry emphasis, so only the URL part is taken.
        take(m.capturedEnd(1), m.capturedEnd(0) - m.capturedEnd(1));
    }

    for (auto it = kAngleAutoLink.globalMatch(text, from); it.hasNext();) {
        const auto m = it.next();
        if (!isFree(m.capturedStart(0), m.capturedLength(0))) {
            continue;
        }
        syntax(m.capturedStart(0), 1); // <
        apply(m.capturedStart(1), m.capturedLength(1), m_link);
        syntax(m.capturedEnd(1), 1); // >
        take(m.capturedStart(0), m.capturedLength(0));
    }
    for (auto it = kBareLink.globalMatch(text, from); it.hasNext();) {
        const auto m = it.next();
        if (!isFree(m.capturedStart(0), m.capturedLength(0))) {
            continue;
        }
        apply(m.capturedStart(0), m.capturedLength(0), m_link);
        take(m.capturedStart(0), m.capturedLength(0));
    }

    struct Emphasis {
        const QRegularExpression *pattern;
        const QTextCharFormat *format;
        int markerGroup; // capture group holding the opening marker, 0 = fixed width
        int fixedMarker;
        int contentGroup;
    };
    QTextCharFormat boldItalic = m_bold;
    boldItalic.merge(m_italic);
    const Emphasis emphasis[] = {
        {&kBoldItalic, &boldItalic, 1, 0, 2}, // ***both***, before ** takes two of its stars
        {&kBold, &m_bold, 1, 0, 2},
        {&kStrike, &m_strike, 0, 2, 1},
        {&kItalic, &m_italic, 1, 0, 2},
    };
    for (const auto &e : emphasis) {
        // Markers already used (and code, escapes, URLs) look like ordinary text to the next
        // pattern, so ***a** b* still finds its italic around the bold.
        QString masked = text;
        for (int i = from; i < n; ++i) {
            if (taken[i]) {
                masked[i] = QChar(0x1);
            }
        }
        for (auto it = e.pattern->globalMatch(masked, from); it.hasNext();) {
            const auto m = it.next();
            const int marker = e.markerGroup ? m.capturedLength(e.markerGroup) : e.fixedMarker;
            if (!isFree(m.capturedStart(0), marker) || !isFree(m.capturedEnd(0) - marker, marker)) {
                continue;
            }
            syntax(m.capturedStart(0), marker);
            apply(m.capturedStart(e.contentGroup), m.capturedLength(e.contentGroup), *e.format);
            syntax(m.capturedEnd(0) - marker, marker);
            take(m.capturedStart(0), marker);
            take(m.capturedEnd(0) - marker, marker);
        }
    }
    // Last, so a link's colour around an escape doesn't show its backslash again.
    for (int at : std::as_const(escapes)) {
        syntax(at, 1);
    }
    return result;
}

void MarkdownHighlighter::applyStyles(const InlineStyles &styles, int styleFrom, FormatList &formats, int formatFrom, int length)
{
    for (int i = 0; i < length; ++i) {
        const int s = styleFrom + i;
        QTextCharFormat &target = formats[formatFrom + i];
        if (styles.replaced[s]) {
            target = styles.formats[s];
        } else {
            target.merge(styles.formats[s]); // merging the merged result equals merging each in turn
        }
    }
}

void MarkdownHighlighter::spellCheck(const QString &text, int from, int to, const QList<bool> &taken, FormatList &formats, int formatsOffset) const
{
    if (!m_spellChecker || !m_spellChecker->isEnabled()) {
        return;
    }
    // Code, math and link targets that start on another line of the paragraph are not
    // visible to wordsToCheck() here, but they are "taken".
    const QString line = text.mid(from, to - from);
    const auto words = SpellChecker::wordsToCheck(line, 0);
    for (const auto &word : words) {
        const int start = from + word.start;
        if (taken[start]) {
            continue;
        }
        if (m_spellChecker->isMisspelled(line.mid(word.start, word.length))) {
            for (int i = start; i < start + word.length; ++i) {
                QTextCharFormat &format = formats[i + formatsOffset];
                format.clearProperty(QTextFormat::FontUnderline); // a link's underline would hide the wave
                format.merge(m_misspelled);
            }
        }
    }
}

void MarkdownHighlighter::highlightInline(const QString &text, int from, FormatList &formats, bool active, int checkFrom, int checkTo)
{
    const InlineStyles styles = inlineStyles(text, from, active);
    applyStyles(styles, from, formats, from, int(text.size()) - from);
    m_mathSpans.append(styles.math);
    m_imageSpans.append(styles.images);
    spellCheck(text, qMax(from, checkFrom), checkTo < 0 ? int(text.size()) : checkTo, styles.taken, formats, 0);
}

const MarkdownHighlighter::InlineStyles &MarkdownHighlighter::paragraphStyles(const QString &paragraph, bool active)
{
    ParagraphCache &cache = m_paragraphCache[active ? 1 : 0];
    if (!cache.valid || (cache.text.constData() != paragraph.constData() && cache.text != paragraph)) {
        cache.styles = inlineStyles(paragraph, 0, active);
        cache.text = paragraph;
        cache.valid = true;
        queueParagraphCacheClear();
    }
    return cache.styles;
}

void MarkdownHighlighter::queueParagraphCacheClear()
{
    // Only for the lines styled now: images load, fonts and widths change between events.
    if (!m_paragraphCacheClearQueued) {
        m_paragraphCacheClearQueued = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                m_paragraphCacheClearQueued = false;
                clearParagraphCache();
            },
            Qt::QueuedConnection);
    }
}

void MarkdownHighlighter::clearParagraphCache()
{
    for (ParagraphCache &cache : m_paragraphCache) {
        cache = {};
    }
    m_paragraphExtent = {};
}

void MarkdownHighlighter::setCodeFont(const QFont &font)
{
    m_codeFont = font;
    clearParagraphCache();
}

void MarkdownHighlighter::setSpellChecker(SpellChecker *checker)
{
    m_spellChecker = checker;
}

qreal MarkdownHighlighter::mathPixelSize(bool display) const
{
    const QScreen *screen = QGuiApplication::primaryScreen();
    const qreal dpi = screen ? screen->logicalDotsPerInchY() : 96.0;
    const qreal points = document()->defaultFont().pointSizeF() > 0 ? document()->defaultFont().pointSizeF() : 11.0;
    Q_UNUSED(display) // display formulas get bigger operators from \displaystyle, not a bigger font
    return MathRenderer::instance().matchingPixelSize(document()->defaultFont(), points * dpi / 72.0);
}

void MarkdownHighlighter::setTableLayout(TableLayout *layout)
{
    m_tableLayout = layout;
}

void MarkdownHighlighter::setImageCache(ImageCache *cache)
{
    m_imageCache = cache;
    clearParagraphCache();
}

bool MarkdownHighlighter::setContentWidth(qreal width)
{
    width = std::floor(width);
    if (qFuzzyCompare(width, m_contentWidth)) {
        return false;
    }
    m_contentWidth = width;
    clearParagraphCache();
    return true;
}

qreal MarkdownHighlighter::contentWidth() const
{
    return m_contentWidth;
}

qreal MarkdownHighlighter::tableIndent(const QString &quotePrefix) const
{
    return quotePrefix.isEmpty() ? 0 : QFontMetricsF(document()->defaultFont()).horizontalAdvance(quotePrefix);
}

qreal MarkdownHighlighter::tableWidth(const QString &quotePrefix) const
{
    return m_contentWidth > 0 ? qMax<qreal>(1, m_contentWidth - tableIndent(quotePrefix)) : m_contentWidth;
}

qreal MarkdownHighlighter::pointSizeForLineHeight(qreal height) const
{
    const QFont base = document()->defaultFont();
    const QFontMetricsF metrics(base);
    const qreal lineHeight = (metrics.ascent() + metrics.descent()) * LineHeightPercent / 100.0;
    return qMax<qreal>(1.0, base.pointSizeF() * height / lineHeight);
}

QTextCharFormat MarkdownHighlighter::tableRowStrut(const QTextBlock &block) const
{
    QTextCharFormat format = m_strut;
    if (!m_tableLayout) {
        return format;
    }
    // Find the header, then read the table from the text (states below may be stale).
    QTextBlock header = block;
    while (header.userState() != TableHeader && header.previous().isValid() && isTableState(header.previous().userState())) {
        header = header.previous();
    }
    QStringList lines;
    int row = -1;
    int index = 0;
    for (QTextBlock b = header; b.isValid(); b = b.next(), ++index) {
        const QString text = tableText(b.text());
        if (index >= 2 && (text.trimmed().isEmpty() || !text.contains(u'|'))) {
            break;
        }
        lines.append(text);
        if (b == block) {
            row = index == 0 ? 0 : index - 1;
        }
    }
    const auto table = MarkdownTable::parse(lines);
    if (!table || row < 0) {
        return format;
    }
    const QString quote = header.text().left(MarkdownTable::quotePrefixLength(header.text()));
    const auto layout = m_tableLayout->compute(*table, tableWidth(quote));
    if (row < layout.rowHeights.size()) {
        format.setFontPointSize(pointSizeForLineHeight(layout.rowHeights.at(row)));
    }
    return format;
}

QTextCharFormat MarkdownHighlighter::mathStrut(qreal ascent, qreal descent, qreal width, QChar character, bool fitTotalHeight) const
{
    const QFont base = document()->defaultFont();
    const QFontMetricsF metrics(base);
    // Inline formulas sit on the baseline: the line needs their ascent, and their descent
    // may use the extra line spacing below the text. Display formulas are centered, so
    // only the total height matters (width == 0).
    const qreal fontHeight = metrics.ascent() + metrics.descent();
    const qreal below = metrics.descent() + fontHeight * (LineHeightPercent - 100) / 100.0;
    // In total-height mode the object also covers the line spacing Qt adds below the line,
    // so the line plus its spacing is exactly the object's height.
    const qreal scale = (width > 0 && !fitTotalHeight)
        ? qMax<qreal>(1.0, qMax(ascent / metrics.ascent(), descent / below))
        : qMax<qreal>(1.0, (ascent + descent) / (fontHeight * LineHeightPercent / 100.0));
    QFont font = base;
    font.setPointSizeF(base.pointSizeF() * scale);

    QTextCharFormat format;
    format.setForeground(Qt::transparent);
    format.setFontPointSize(font.pointSizeF());
    if (width > 0) {
        format.setFontLetterSpacingType(QFont::AbsoluteSpacing);
        format.setFontLetterSpacing(width - QFontMetricsF(font).horizontalAdvance(character));
    }
    return format;
}

QString MarkdownHighlighter::displayMathSource(const QTextBlock &opening, int *lastBlock) const
{
    QString latex = opening.text().trimmed().mid(2);
    for (QTextBlock b = opening.next(); b.isValid(); b = b.next()) {
        const QString t = b.text().trimmed();
        if (t.endsWith(u"$$"_s)) {
            latex += u'\n' + t.chopped(2);
            *lastBlock = b.blockNumber();
            return latex.trimmed();
        }
        latex += u'\n' + b.text();
    }
    return {}; // never closed: leave it as source
}

void MarkdownHighlighter::flush(const FormatList &formats)
{
    // When this line changes what the other lines of its paragraph see (a ** added, the line
    // turned into a heading), re-style the paragraph around it once this edit is done.
    const QString text = currentBlock().text();
    const size_t key = paragraphKey(text, classify(currentBlock(), false));
    const auto *old = dynamic_cast<BlockRenderData *>(currentBlockUserData());
    if (old && old->paragraphKey != key && !m_restylingParagraphs) {
        // The lines above and below too: a line that stops being part of the paragraph
        // (say, becomes a heading) leaves its old neighbours to be re-styled without it.
        const QTextBlock block = currentBlock();
        queueParagraphRestyle(block.previous().isValid() ? block.previous() : block);
        queueParagraphRestyle(block);
        queueParagraphRestyle(block.next().isValid() ? block.next() : block);
    }

    auto *data = new BlockRenderData;
    data->math = m_mathSpans;
    data->images = m_imageSpans;
    data->codeLanguage = m_codeLanguage;
    data->codeState = m_codeState;
    data->fenceLength = m_fenceLength;
    data->fenceQuote = m_fenceQuote;
    data->fenceIndent = m_fenceIndent;
    data->fenceOffset = m_fenceOffset;
    data->paragraphKey = key;
    setCurrentBlockUserData(data);

    const int n = formats.size();
    int i = 0;
    while (i < n) {
        int j = i + 1;
        while (j < n && formats[j] == formats[i]) {
            ++j;
        }
        if (formats[i] != QTextCharFormat()) {
            setFormat(i, j - i, formats[i]);
        }
        i = j;
    }
}
