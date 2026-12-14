// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/url_detect.h"

#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <array>

namespace matute::client {

namespace {

// Cap how far we follow soft-wrapped lines around the pointer so giant wrapped
// dumps stay cheap to scan on mouse move.
constexpr std::uint32_t kMaxWrapRows = 16;

struct CellLocation {
    std::uint32_t row = 0;
    int firstColumn = 0;
    int lastColumn = 0;
};

// Counts occurrences of `target` in `text`.
int countChar(QStringView text, QChar target)
{
    int count = 0;

    for (const QChar c : text) {
        if (c == target) {
            ++count;
        }
    }

    return count;
}

// Strips trailing sentence punctuation and unmatched closing delimiters.
QStringView trimTrailingPunctuation(QStringView url)
{
    while (!url.isEmpty()) {
        const QChar last = url.back();

        if (last == QLatin1Char('.') || last == QLatin1Char(',') || last == QLatin1Char(';') || last == QLatin1Char(':') || last == QLatin1Char('!')
            || last == QLatin1Char('?') || last == QLatin1Char('\'') || last == QLatin1Char('"') || last == QLatin1Char('>')) {
            url.chop(1);
            continue;
        }

        const std::array pairs = {
            std::pair{QLatin1Char('('), QLatin1Char(')')},
            std::pair{QLatin1Char('['), QLatin1Char(']')},
            std::pair{QLatin1Char('{'), QLatin1Char('}')},
        };

        bool stripped = false;

        for (const auto& [open, close] : pairs) {
            if (last == close && countChar(url, close) > countChar(url, open)) {
                url.chop(1);
                stripped = true;
                break;
            }
        }

        if (!stripped) {
            break;
        }
    }

    return url;
}

// Builds the contiguous column spans covering map[begin..end).
std::vector<DetectedUrl::Span> buildSpans(const std::vector<CellLocation>& map, qsizetype begin, qsizetype end)
{
    std::vector<DetectedUrl::Span> spans;

    for (qsizetype i = begin; i < end; ++i) {
        const CellLocation& cell = map.at(static_cast<std::size_t>(i));

        if (!spans.empty() && spans.back().row == cell.row) {
            spans.back().firstColumn = std::min(spans.back().firstColumn, cell.firstColumn);
            spans.back().lastColumn = std::max(spans.back().lastColumn, cell.lastColumn);
        } else {
            spans.push_back(DetectedUrl::Span{
                .row = cell.row,
                .firstColumn = cell.firstColumn,
                .lastColumn = cell.lastColumn,
            });
        }
    }

    return spans;
}

} // namespace

std::optional<DetectedUrl> urlAtCell(const ScreenModel& model, protocol::ScreenPoint cell)
{
    if (!model.ready() || model.cols() == 0 || model.rowAt(cell.y) == nullptr) {
        return std::nullopt;
    }

    // Walk up and down soft-wrapped continuations so URLs split across rows work.
    std::uint32_t firstRow = cell.y;
    std::uint32_t walkedUp = 0;

    while (firstRow > 0 && walkedUp < kMaxWrapRows) {
        const Row* previous = model.rowAt(firstRow - 1);

        if (previous == nullptr || !previous->wrapped) {
            break;
        }

        --firstRow;
        ++walkedUp;
    }

    std::uint32_t lastRow = cell.y;
    std::uint32_t walkedDown = 0;

    while (walkedDown < kMaxWrapRows) {
        const Row* current = model.rowAt(lastRow);

        if (current == nullptr || !current->wrapped || model.rowAt(lastRow + 1) == nullptr) {
            break;
        }

        ++lastRow;
        ++walkedDown;
    }

    // Flatten the logical line into text plus a per-UTF-16-unit cell map.
    QString text;
    std::vector<CellLocation> map;
    const int cols = model.cols();
    const int targetCol = cell.x;
    const auto estimated = static_cast<std::size_t>(lastRow - firstRow + 1) * static_cast<std::size_t>(cols);
    text.reserve(static_cast<qsizetype>(estimated));
    map.reserve(estimated);
    qsizetype targetIndex = -1;

    for (std::uint32_t r = firstRow; r <= lastRow; ++r) {
        const Row* row = model.rowAt(r);
        int cursorCol = 0;

        if (row != nullptr) {
            for (const StyledRun& styled : row->runs) {
                const int runX = styled.run.x;

                while (cursorCol < runX) {
                    if (r == cell.y && cursorCol == targetCol && targetIndex < 0) {
                        targetIndex = text.size();
                    }

                    text.append(QLatin1Char(' '));
                    map.push_back(CellLocation{.row = r, .firstColumn = cursorCol, .lastColumn = cursorCol});
                    ++cursorCol;
                }

                const int cellWidth = std::max<int>(styled.run.width, 1);

                for (const QStringView cellText : styled.run.cells()) {
                    const QStringView piece = cellText.isEmpty() ? QStringView(u" ") : cellText;

                    if (r == cell.y && targetCol >= cursorCol && targetCol < cursorCol + cellWidth && targetIndex < 0) {
                        targetIndex = text.size();
                    }

                    for (const QChar ch : piece) {
                        text.append(ch);
                        map.push_back(CellLocation{.row = r, .firstColumn = cursorCol, .lastColumn = cursorCol + cellWidth - 1});
                    }

                    cursorCol += cellWidth;
                }
            }
        }

        // Pad wrapped rows up to cols so trailing blanks still break URLs.
        while (r < lastRow && cursorCol < cols) {
            if (r == cell.y && cursorCol == targetCol && targetIndex < 0) {
                targetIndex = text.size();
            }

            text.append(QLatin1Char(' '));
            map.push_back(CellLocation{.row = r, .firstColumn = cursorCol, .lastColumn = cursorCol});
            ++cursorCol;
        }
    }

    if (targetIndex < 0) {
        return std::nullopt;
    }

    // Exclude whitespace, URI delimiters, control characters, and Unicode
    // box-drawing / block elements (U+2500..U+259F) so TUI borders like
    // WeeChat's `│` or Claude Code's frames never get swallowed into a URL.
    static const QRegularExpression pattern(
        QStringLiteral(R"(https?://[^\s<>"{}|\\^`\x00-\x1f\x7f\x{2500}-\x{259f}]+)"),
        QRegularExpression::CaseInsensitiveOption
    );

    QRegularExpressionMatchIterator it = pattern.globalMatch(text);

    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        const qsizetype start = match.capturedStart();
        const qsizetype rawLength = match.capturedLength();

        if (targetIndex < start || targetIndex >= start + rawLength) {
            continue;
        }

        const QStringView trimmed = trimTrailingPunctuation(QStringView(text).sliced(start, rawLength));

        if (targetIndex >= start + trimmed.size()) {
            return std::nullopt;
        }

        const QString urlText = trimmed.toString();
        const QUrl parsed(urlText);

        if (!parsed.isValid() || parsed.host().isEmpty()) {
            return std::nullopt;
        }

        return DetectedUrl{
            .url = urlText,
            .spans = buildSpans(map, start, start + trimmed.size()),
        };
    }

    return std::nullopt;
}

} // namespace matute::client

