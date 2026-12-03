// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Fenced code blocks in MarkdownEditor: the background behind each block, and the
// copy button in its top-right corner that puts the block's code on the clipboard.

#include "markdowneditor.h"
#include "markdownfence.h"
#include "markdownhighlighter.h"

#include <KLocalizedString>

#include <QAbstractTextDocumentLayout>
#include <QClipboard>
#include <QGuiApplication>
#include <QHelpEvent>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTextLayout>
#include <QTimer>
#include <QToolTip>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal ButtonSize = 26;
constexpr qreal ButtonInset = 6;
constexpr int IconSize = 16;
constexpr int CopiedFeedbackMs = 1500;

bool fenced(const QTextBlock &block)
{
    return block.isValid() && (block.userState() == MarkdownHighlighter::FencedBacktick || block.userState() == MarkdownHighlighter::FencedTilde);
}

const BlockRenderData *renderData(const QTextBlock &block)
{
    return dynamic_cast<const BlockRenderData *>(block.userData());
}

int leadingSpaces(QStringView text)
{
    int n = 0;
    while (n < text.size() && text.at(n) == u' ') {
        ++n;
    }
    return n;
}

/// Whether @p block is the closing fence of the code block whose last line is just above it.
bool isClosingFence(const QTextBlock &block)
{
    const QTextBlock above = block.previous();
    const auto *data = renderData(above);
    if (!block.isValid() || !fenced(above) || !data) {
        return false;
    }
    const QString text = block.text();
    const int quote = data->fenceQuote > 0 ? MarkdownTable::quotePrefixLength(text) : 0;
    const QChar marker = above.userState() == MarkdownHighlighter::FencedBacktick ? u'`' : u'~';
    return MarkdownFence::closes(text.mid(quote).trimmed(), marker, data->fenceLength > 0 ? data->fenceLength : 3);
}

/// A simple copy (two sheets) or check mark, for when the icon theme has neither icon.
void drawFallbackIcon(QPainter &painter, const QRectF &rect, bool copied, const QColor &color)
{
    painter.save();
    painter.setPen(QPen(color, 1.5));
    painter.setBrush(Qt::NoBrush);
    if (copied) {
        QPainterPath check;
        check.moveTo(rect.left() + 3, rect.center().y());
        check.lineTo(rect.left() + 7, rect.bottom() - 4);
        check.lineTo(rect.right() - 2, rect.top() + 4);
        painter.drawPath(check);
    } else {
        painter.drawRoundedRect(QRectF(rect.left() + 1.5, rect.top() + 1.5, 9, 10), 1.5, 1.5);
        painter.setBrush(painter.background());
        painter.drawRoundedRect(QRectF(rect.left() + 5.5, rect.top() + 4.5, 9, 10), 1.5, 1.5);
    }
    painter.restore();
}
} // namespace

std::optional<std::pair<QTextBlock, QTextBlock>> MarkdownEditor::codeBlockRange(const QTextBlock &block)
{
    QTextBlock first = block;
    if (!fenced(first)) {
        if (!isClosingFence(first)) {
            return std::nullopt;
        }
        first = first.previous();
    }
    while (fenced(first.previous())) {
        first = first.previous();
    }
    QTextBlock last = first;
    while (fenced(last.next())) {
        last = last.next();
    }
    return std::make_pair(first, last);
}

std::optional<QString> MarkdownEditor::codeBlockText(const QTextBlock &block) const
{
    const auto range = codeBlockRange(block);
    if (!range) {
        return std::nullopt;
    }
    const auto &[first, last] = *range;
    // CommonMark strips each line's quote markers and list indent, and as many spaces as
    // the opening fence was indented by.
    const auto *data = renderData(first);
    const int quoteDepth = data ? data->fenceQuote : 0;
    const int listIndent = data ? data->fenceIndent : 0;
    const QString opening = first.text();
    const int openingQuote = quoteDepth > 0 ? MarkdownTable::quotePrefixLength(opening) : 0;
    const int indent = listIndent + leadingSpaces(QStringView(opening).mid(openingQuote + listIndent));

    QStringList lines;
    for (QTextBlock line = first.next(); line.isValid() && line != last.next(); line = line.next()) {
        const QString text = line.text();
        const int quote = quoteDepth > 0 ? MarkdownTable::quotePrefixLength(text) : 0;
        const QStringView rest = QStringView(text).mid(quote);
        lines.append(rest.mid(qMin(indent, leadingSpaces(rest))).toString());
    }
    return lines.join(u'\n');
}

bool MarkdownEditor::isInCodeBlock() const
{
    return codeBlockRange(textCursor().block()).has_value();
}

void MarkdownEditor::copyCodeBlock()
{
    if (const auto range = codeBlockRange(textCursor().block())) {
        copyCodeBlockAt(range->first);
    }
}

void MarkdownEditor::copyCodeBlockAt(const QTextBlock &first)
{
    const auto text = codeBlockText(first);
    if (!text) {
        return;
    }
    QGuiApplication::clipboard()->setText(*text);
    // The button shows a check mark for a moment, so the click visibly did something.
    m_copiedCodeBlock = first.blockNumber();
    if (!m_copiedTimer) {
        m_copiedTimer = new QTimer(this);
        m_copiedTimer->setSingleShot(true);
        connect(m_copiedTimer, &QTimer::timeout, this, [this] {
            m_copiedCodeBlock = -1;
            viewport()->update();
        });
    }
    m_copiedTimer->start(CopiedFeedbackMs);
    viewport()->update();
}

QList<MarkdownEditor::CodeBlockBox> MarkdownEditor::visibleCodeBlocks() const
{
    QList<CodeBlockBox> boxes;
    QAbstractTextDocumentLayout *layout = document()->documentLayout();
    const QPointF offset(-horizontalScrollBar()->value(), -verticalScrollBar()->value());
    const qreal bottom = viewport()->height();
    const qreal margin = document()->documentMargin();
    const qreal left = margin - 10;
    const qreal width = viewport()->width() - 2 * margin + 20;

    // Start at the opening fence of a block that begins above the top of the view.
    QTextBlock block = cursorForPosition(QPoint(0, 0)).block();
    while (fenced(block.previous())) {
        block = block.previous();
    }
    while (block.isValid()) {
        const qreal top = layout->blockBoundingRect(block).translated(offset).top();
        if (top > bottom) {
            break;
        }
        if (!fenced(block) || fenced(block.previous())) {
            block = block.next();
            continue;
        }
        // From the opening fence through the closing one (or the end of the document).
        QTextBlock last = block;
        while (fenced(last) && last.next().isValid()) {
            last = last.next();
        }
        const qreal end = last.next().isValid() ? layout->blockBoundingRect(last.next()).translated(offset).top()
                                                : layout->blockBoundingRect(last).translated(offset).bottom();
        // In a quote or a list item the background starts where the fence does.
        qreal from = left;
        if (const auto *data = renderData(block); data && data->fenceOffset > 0 && block.layout()->lineCount() > 0) {
            from = qMax(left, layout->blockBoundingRect(block).translated(offset).left() + block.layout()->lineAt(0).cursorToX(data->fenceOffset) - 8);
        }
        CodeBlockBox box;
        box.first = block;
        box.rect = QRectF(from, top - 4, left + width - from, end - top + 4);
        box.button = QRectF(box.rect.right() - ButtonInset - ButtonSize, box.rect.top() + ButtonInset, ButtonSize, ButtonSize);
        boxes.append(box);
        block = last.next();
    }
    return boxes;
}

void MarkdownEditor::paintCodeBackgrounds(QPainter &painter) const
{
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::AlternateBase));
    const auto boxes = visibleCodeBlocks();
    for (const CodeBlockBox &box : boxes) {
        painter.drawRoundedRect(box.rect, 6, 6);
    }
}

void MarkdownEditor::paintCopyButtons(QPainter &painter) const
{
    painter.setRenderHint(QPainter::Antialiasing);
    const QIcon copyIcon = QIcon::fromTheme(u"edit-copy"_s);
    const QIcon copiedIcon = QIcon::fromTheme(u"checkmark"_s, QIcon::fromTheme(u"dialog-ok-apply"_s));
    const auto boxes = visibleCodeBlocks();
    for (const CodeBlockBox &box : boxes) {
        const int number = box.first.blockNumber();
        const bool hovered = number == m_hoveredCopyButton;
        const bool copied = number == m_copiedCodeBlock;
        // A flat tool button, like KDE's: it only gets a frame under the pointer.
        if (hovered) {
            QColor fill = palette().color(QPalette::Highlight);
            fill.setAlphaF(0.2);
            painter.setPen(palette().color(QPalette::Highlight));
            painter.setBrush(fill);
            painter.drawRoundedRect(box.button.adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
        }
        const QRectF iconRect(box.button.center() - QPointF(IconSize / 2.0, IconSize / 2.0), QSizeF(IconSize, IconSize));
        const QIcon &icon = copied ? copiedIcon : copyIcon;
        if (icon.isNull()) {
            painter.setBackground(palette().color(QPalette::AlternateBase));
            drawFallbackIcon(painter, iconRect, copied, palette().color(QPalette::Text));
        } else {
            icon.paint(&painter, iconRect.toRect(), Qt::AlignCenter, hovered ? QIcon::Active : QIcon::Normal);
        }
    }
}

QRectF MarkdownEditor::codeBlockCopyButton(const QTextBlock &block) const
{
    const auto range = codeBlockRange(block);
    if (!range) {
        return {};
    }
    const auto boxes = visibleCodeBlocks();
    for (const CodeBlockBox &box : boxes) {
        if (box.first == range->first) {
            return box.button;
        }
    }
    return {};
}

QTextBlock MarkdownEditor::copyButtonAt(const QPointF &pos) const
{
    const auto boxes = visibleCodeBlocks();
    for (const CodeBlockBox &box : boxes) {
        if (box.button.contains(pos)) {
            return box.first;
        }
    }
    return {};
}

bool MarkdownEditor::handleCopyButtonEvent(QEvent *event)
{
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() != Qt::LeftButton) {
            return false;
        }
        const QTextBlock first = copyButtonAt(mouse->position());
        if (!first.isValid()) {
            return false;
        }
        // Copy without moving the cursor, so the block stays formatted.
        copyCodeBlockAt(first);
        m_pressedCopyButton = true;
        event->accept();
        return true;
    }
    case QEvent::MouseButtonRelease:
        // The release of a click on the button is the button's too.
        if (m_pressedCopyButton) {
            m_pressedCopyButton = false;
            event->accept();
            return true;
        }
        return false;
    case QEvent::MouseMove: {
        const QTextBlock first = copyButtonAt(static_cast<QMouseEvent *>(event)->position());
        const int hovered = first.isValid() ? first.blockNumber() : -1;
        if (hovered != m_hoveredCopyButton) {
            m_hoveredCopyButton = hovered;
            viewport()->update();
        }
        return false; // the text edit still sees the move (e.g. to extend a selection)
    }
    case QEvent::Leave:
        if (m_hoveredCopyButton >= 0) {
            m_hoveredCopyButton = -1;
            viewport()->update();
        }
        return false;
    case QEvent::ToolTip: {
        auto *help = static_cast<QHelpEvent *>(event);
        const QTextBlock first = copyButtonAt(help->pos());
        if (!first.isValid()) {
            return false;
        }
        QToolTip::showText(help->globalPos(), i18n("Copy code"), viewport(), codeBlockCopyButton(first).toAlignedRect());
        return true;
    }
    default:
        return false;
    }
}

void MarkdownEditor::updateCopyButtonCursor()
{
    // The text edit shows an I-beam over text; a button gets the normal arrow.
    const bool overButton = m_hoveredCopyButton >= 0;
    if (overButton) {
        viewport()->setCursor(Qt::ArrowCursor);
    } else if (m_arrowOverCopyButton) {
        viewport()->setCursor(Qt::IBeamCursor);
    }
    m_arrowOverCopyButton = overButton;
}
