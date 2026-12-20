// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/screen_model.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace matute::client {

namespace {

// Characters that belong to a word for double-click selection, besides
// letters and digits: enough for paths, URLs and identifiers.
bool isWordCharacter(QStringView cell)
{
    if (cell.isEmpty()) {
        return false;
    }

    const QChar c = cell[0];
    return c.isLetterOrNumber() || c.isMark() || QStringView(u"_-./~:@+%#?&=$").contains(c);
}

bool before(const protocol::ScreenPoint& a, const protocol::ScreenPoint& b)
{
    return a.y < b.y || (a.y == b.y && a.x < b.x);
}

// Resolves the runs of a decoded line against its message's style table.
// Decoding already checked every style index.
Row toRow(const protocol::Line& line, const std::vector<protocol::Style>& styles)
{
    Row row;
    row.wrapped = line.wrapped;
    row.runs.reserve(line.runs.size());

    for (const protocol::Run& run : line.runs) {
        row.runs.push_back(StyledRun{run, styles.at(run.style)});
    }

    return row;
}

} // namespace

bool ModelDamage::any() const
{
    return all || std::ranges::any_of(rows, [](bool row) {
        return row;
    });
}

ModelDamage ScreenModel::apply(const protocol::ScreenUpdate& update)
{
    ModelDamage damage;
    const bool resized = update.cols != m_cols || update.rows != m_rows;

    // Rows dropped off the top of a full (or cleared) scrollback: everything
    // numbered below moved up. The counter only grows; a smaller one means a
    // different numbering altogether, so nothing cached can be trusted.
    std::uint64_t dropped = 0;

    if (update.historyDropped != m_historyDropped) {
        const bool renumbered = update.historyDropped < m_historyDropped;
        dropped = renumbered ? std::numeric_limits<std::uint64_t>::max() : update.historyDropped - m_historyDropped;
        m_historyDropped = update.historyDropped;
        shiftHistory(dropped);

        // Nothing scrolled back to is known in the new numbering (the shift
        // above left the view on row 0, the oldest): back to the output.
        if (renumbered) {
            invalidateHistory();
            m_scrolledTop.reset();
        }
    }

    // Reflow (new width) or scrollback that shrank by more than the dropped
    // rows explain (cleared, or rows pulled back into a taller viewport)
    // invalidates the cached history's row numbers.
    const bool shrank = std::uint64_t{update.historyRows} + std::min<std::uint64_t>(dropped, m_historyRows) < m_historyRows;

    if (update.cols != m_cols || shrank) {
        invalidateHistory();

        // Reflowed or cleared text no longer sits where the selection was made.
        m_selection.reset();
    }

    m_cols = update.cols;
    m_rows = update.rows;
    m_historyRows = update.historyRows;
    m_cursor = update.cursor;
    m_modes = update.modes;

    if (update.colors && *update.colors != m_colors) {
        m_colors = *update.colors;
        damage.all = true;
    }

    if (update.full || resized) {
        m_viewport.assign(m_rows, Row{});
        damage.all = true;
        m_ready = true;
    }

    damage.rows.assign(m_rows, damage.all);

    for (const protocol::Line& line : update.lines) {
        // Decoding guarantees y < rows.
        m_viewport.at(line.y) = toRow(line, update.styles);
        damage.rows.at(line.y) = true;
    }

    // Scrolled back past the start of history (e.g. after a clear): clamp.
    if (m_scrolledTop && *m_scrolledTop >= m_historyRows) {
        m_scrolledTop.reset();
        damage.all = true;
    }

    return damage;
}

void ScreenModel::storeHistory(const protocol::RowsPage& page)
{
    // The daemon read the page between two of its updates, so while a pane
    // prints the page is rarely numbered like the model: rows dropped on one
    // side and not yet on the other move its rows by as many. (Waiting for a
    // page that matches exactly would leave a scrolled-back view blank for
    // as long as the output lasts.)
    const bool ahead = page.historyDropped >= m_historyDropped;
    const std::uint64_t moved = ahead ? page.historyDropped - m_historyDropped : m_historyDropped - page.historyDropped;

    for (const protocol::Line& line : page.rows) {
        // Scrollback when it was read, in the page's numbering...
        if (line.y >= page.historyRows || (!ahead && line.y < moved)) {
            continue;
        }

        // ...and still scrollback here, in the model's.
        const std::uint64_t y = ahead ? line.y + moved : line.y - moved;

        if (y < m_historyRows) {
            m_history[static_cast<std::uint32_t>(y)] = toRow(line, page.styles);
        }
    }

    trimHistory();
}

void ScreenModel::reset()
{
    // The epoch goes on: a page in flight for the pane shown before is stale.
    const std::uint64_t epoch = m_historyEpoch + 1;
    *this = ScreenModel();
    m_historyEpoch = epoch;
}

void ScreenModel::clearHistory()
{
    invalidateHistory();
}

void ScreenModel::invalidateHistory()
{
    m_history.clear();
    ++m_historyEpoch;
}

const Row* ScreenModel::rowAt(std::uint32_t absolute) const
{
    if (absolute >= m_historyRows) {
        const std::uint32_t y = absolute - m_historyRows;
        return y < m_viewport.size() ? &m_viewport[y] : nullptr;
    }

    const auto found = m_history.find(absolute);
    return found == m_history.end() ? nullptr : &found->second;
}

std::uint32_t ScreenModel::viewTop() const
{
    return m_scrolledTop.value_or(m_historyRows);
}

bool ScreenModel::scrollBy(int delta)
{
    const std::int64_t target = std::clamp<std::int64_t>(std::int64_t{viewTop()} + delta, 0, m_historyRows);
    const std::uint32_t before = viewTop();

    if (std::cmp_greater_equal(target, m_historyRows)) {
        m_scrolledTop.reset();
    } else {
        m_scrolledTop = static_cast<std::uint32_t>(target);
    }

    return viewTop() != before;
}

void ScreenModel::scrollToBottom()
{
    m_scrolledTop.reset();
}

std::vector<std::uint32_t> ScreenModel::missingHistory(std::uint32_t from, std::uint32_t count) const
{
    std::vector<std::uint32_t> missing;
    const std::uint64_t end = std::min<std::uint64_t>(std::uint64_t{from} + count, m_historyRows);

    for (std::uint64_t y = from; y < end; ++y) {
        if (!m_history.contains(static_cast<std::uint32_t>(y))) {
            missing.push_back(static_cast<std::uint32_t>(y));
        }
    }

    return missing;
}

QStringView ScreenModel::cellText(std::uint32_t row, int column) const
{
    const Row* found = rowAt(row);

    if (found == nullptr) {
        return {};
    }

    for (const StyledRun& styled : found->runs) {
        const int start = styled.run.x;

        if (column < start || column >= start + styled.run.columns()) {
            continue;
        }

        const auto cells = styled.run.cells();
        return cells.at(static_cast<std::size_t>((column - start) / styled.run.width));
    }

    return {};
}

void ScreenModel::startSelection(protocol::ScreenPoint at, SelectionMode mode, bool rectangle)
{
    m_selection = Selection{at, at, mode, rectangle};
}

void ScreenModel::extendSelection(protocol::ScreenPoint to)
{
    if (m_selection) {
        m_selection->head = to;
    }
}

void ScreenModel::clearSelection()
{
    m_selection.reset();
}

std::optional<std::pair<protocol::ScreenPoint, protocol::ScreenPoint>> ScreenModel::selectionRange() const
{
    if (!m_selection || m_cols == 0) {
        return std::nullopt;
    }

    protocol::ScreenPoint start = m_selection->anchor;
    protocol::ScreenPoint end = m_selection->head;

    if (m_selection->rectangle) {
        // Opposite corners: normalize each axis on its own.
        return std::pair{
            protocol::ScreenPoint{std::min(start.x, end.x), std::min(start.y, end.y)},
            protocol::ScreenPoint{std::max(start.x, end.x), std::max(start.y, end.y)},
        };
    }

    if (before(end, start)) {
        std::swap(start, end);
    }

    const auto lastColumn = static_cast<std::uint16_t>(m_cols - 1);
    start.x = std::min(start.x, lastColumn);
    end.x = std::min(end.x, lastColumn);

    if (m_selection->mode == SelectionMode::Line) {
        start.x = 0;
        end.x = lastColumn;
    } else if (m_selection->mode == SelectionMode::Word) {
        // Grow each end over word characters on its row.
        while (start.x > 0 && isWordCharacter(cellText(start.y, start.x)) && isWordCharacter(cellText(start.y, start.x - 1))) {
            --start.x;
        }

        while (end.x < lastColumn && isWordCharacter(cellText(end.y, end.x)) && isWordCharacter(cellText(end.y, end.x + 1))) {
            ++end.x;
        }
    }

    return std::pair{start, end};
}

std::optional<std::pair<int, int>> ScreenModel::selectedColumns(std::uint32_t row) const
{
    const auto range = selectionRange();

    if (!range || row < range->first.y || row > range->second.y) {
        return std::nullopt;
    }

    if (selectionIsRectangle()) {
        return std::pair{int{range->first.x}, int{range->second.x}};
    }

    const int first = row == range->first.y ? range->first.x : 0;
    const int last = row == range->second.y ? range->second.x : m_cols - 1;
    return std::pair{first, last};
}

void ScreenModel::shiftHistory(std::uint64_t dropped)
{
    const auto shift = [dropped](std::uint32_t y) -> std::optional<std::uint32_t> {
        if (y < dropped) {
            return std::nullopt;
        }

        return static_cast<std::uint32_t>(y - dropped);
    };

    std::map<std::uint32_t, Row> moved;

    for (auto& [y, row] : m_history) {
        if (const auto to = shift(y)) {
            moved.emplace(*to, std::move(row));
        }
    }

    m_history = std::move(moved);

    // A view scrolled into what was dropped stops at the oldest row left.
    if (m_scrolledTop) {
        m_scrolledTop = shift(*m_scrolledTop).value_or(0);
    }

    if (m_selection) {
        const auto anchor = shift(m_selection->anchor.y);
        const auto head = shift(m_selection->head.y);

        if (anchor && head) {
            m_selection->anchor.y = *anchor;
            m_selection->head.y = *head;
        } else {
            m_selection.reset();
        }
    }
}

void ScreenModel::trimHistory()
{
    if (m_history.size() <= kMaxCachedHistory) {
        return;
    }

    // Keep the rows closest to the view.
    const std::int64_t center = viewTop();

    std::vector<std::uint32_t> keys;
    keys.reserve(m_history.size());

    for (const auto& [y, row] : m_history) {
        keys.push_back(y);
    }

    std::ranges::sort(keys, [center](std::uint32_t a, std::uint32_t b) {
        return std::abs(std::int64_t{a} - center) > std::abs(std::int64_t{b} - center);
    });

    const std::size_t excess = m_history.size() - kMaxCachedHistory;

    for (std::size_t i = 0; i < excess; ++i) {
        m_history.erase(keys[i]);
    }
}

} // namespace matute::client
