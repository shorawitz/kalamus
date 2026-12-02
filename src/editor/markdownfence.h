// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

#include <optional>

/**
 * Where fenced code blocks start and end, following CommonMark 4.5
 * (https://spec.commonmark.org/0.31.2/#fenced-code-blocks). Shared by the editor and
 * the exporter, so both agree on what is code.
 */
namespace MarkdownFence
{

struct Opening {
    QChar marker; ///< ` or ~
    int length = 0; ///< how many markers (3 or more)
    int end = 0; ///< where the info string (e.g. the language) starts
};

/// The opening fence on @p line: up to three spaces, then three or more ` or ~.
/// A backtick fence's info string can't contain a backtick (```` ```a`b``` ```` is a code span).
inline std::optional<Opening> opening(const QString &line)
{
    int i = 0;
    while (i < line.size() && i < 4 && line.at(i) == u' ') {
        ++i;
    }
    if (i > 3 || i >= line.size() || (line.at(i) != u'`' && line.at(i) != u'~')) {
        return std::nullopt;
    }
    const QChar marker = line.at(i);
    const int start = i;
    while (i < line.size() && line.at(i) == marker) {
        ++i;
    }
    const int length = i - start;
    if (length < 3 || (marker == u'`' && line.indexOf(u'`', i) >= 0)) {
        return std::nullopt;
    }
    return Opening{marker, length, i};
}

/// Whether @p line closes a block opened with @p length times @p marker: up to three
/// spaces, at least as many of the same marker, then only spaces or tabs.
inline bool closes(const QString &line, QChar marker, int length)
{
    int i = 0;
    while (i < line.size() && i < 4 && line.at(i) == u' ') {
        ++i;
    }
    if (i > 3) {
        return false;
    }
    const int start = i;
    while (i < line.size() && line.at(i) == marker) {
        ++i;
    }
    if (i - start < qMax(length, 3)) {
        return false;
    }
    for (; i < line.size(); ++i) {
        if (line.at(i) != u' ' && line.at(i) != u'\t') {
            return false;
        }
    }
    return true;
}

} // namespace MarkdownFence
