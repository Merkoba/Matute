// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/screen.h"

#include <QStringView>

#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace matute::client {

// A run with its style resolved from the message's style table.
struct StyledRun {
    protocol::Run run;
    protocol::Style style;
};

struct Row {
    std::vector<StyledRun> runs;
    bool wrapped = false;
};

enum class SelectionMode {
    Character,
    Word,
    Line,
};

// A selection in absolute screen coordinates: where it started (anchor) and
// where the pointer is (head), in any order.
struct Selection {
    protocol::ScreenPoint anchor;
    protocol::ScreenPoint head;
    SelectionMode mode = SelectionMode::Character;
    bool rectangle = false;
};

// Viewport rows the view must repaint after an update.
struct ModelDamage {
    bool all = false;
    std::vector<bool> rows;

    [[nodiscard]] bool any() const;
};

// The client's copy of one pane's screen: viewport rows from screen.update,
// a cache of scrollback rows fetched with pane.read_rows, and where the view
// is scrolled to. Rows are addressed in absolute screen coordinates
// (0 = oldest scrollback row; the viewport starts at historyRows()).
// Pure data, no widgets.
class ScreenModel {
public:
    // Scrollback rows kept in the cache; the farthest from the view go first.
    static constexpr std::size_t kMaxCachedHistory = 5000;

    // Applies an update. Returns the viewport rows whose contents changed.
    ModelDamage apply(const protocol::ScreenUpdate& update);

    // Stores fetched scrollback rows (only those above the viewport). The
    // page may have been read a moment before or after the last update, as
    // it is whenever the pane prints: its rows are renumbered by the rows
    // dropped in between. A page asked for before the cache was invalidated
    // (historyEpoch() changed since) must not be stored at all.
    void storeHistory(const protocol::RowsPage& page);

    // Forgets everything (a different pane is shown).
    void reset();

    // Forgets the cached scrollback rows (their colors are out of date);
    // the view fetches the ones it shows again.
    void clearHistory();

    [[nodiscard]] std::uint16_t cols() const { return m_cols; }
    [[nodiscard]] std::uint16_t rows() const { return m_rows; }
    [[nodiscard]] std::uint32_t historyRows() const { return m_historyRows; }

    // The daemon's dropped-rows counter the absolute row numbers are based on.
    [[nodiscard]] std::uint64_t historyDropped() const { return m_historyDropped; }

    // Changes whenever the cached scrollback is thrown away (reflow, a
    // cleared or renumbered scrollback, new colors, another pane): rows read
    // before that no longer belong in it.
    [[nodiscard]] std::uint64_t historyEpoch() const { return m_historyEpoch; }

    [[nodiscard]] const protocol::Cursor& cursor() const { return m_cursor; }
    [[nodiscard]] const protocol::Modes& modes() const { return m_modes; }
    [[nodiscard]] const protocol::ScreenColors& colors() const { return m_colors; }

    // True once a full update has arrived.
    [[nodiscard]] bool ready() const { return m_ready; }

    // The row at an absolute position, or nullptr when it is scrollback that
    // isn't cached (yet) or out of range.
    [[nodiscard]] const Row* rowAt(std::uint32_t absolute) const;

    // Absolute row shown at the top of the view.
    [[nodiscard]] std::uint32_t viewTop() const;

    // The view follows new output (not scrolled back).
    [[nodiscard]] bool following() const { return !m_scrolledTop; }

    // Scrolls the view by delta rows (negative = back into history).
    // Returns true if the view moved.
    bool scrollBy(int delta);

    // Back to following the output.
    void scrollToBottom();

    // Rows in [from, from + count) that are scrollback and not cached.
    [[nodiscard]] std::vector<std::uint32_t> missingHistory(std::uint32_t from, std::uint32_t count) const;

    // Text of one cell ("" when blank or unknown); the first cell of a wide
    // character for its second column.
    [[nodiscard]] QStringView cellText(std::uint32_t row, int column) const;

    void startSelection(protocol::ScreenPoint at, SelectionMode mode, bool rectangle);
    void extendSelection(protocol::ScreenPoint to);
    void clearSelection();
    [[nodiscard]] bool hasSelection() const { return m_selection.has_value(); }

    // The selected range, ordered and expanded to whole words or lines:
    // start <= end, both inclusive. nullopt without a selection.
    [[nodiscard]] std::optional<std::pair<protocol::ScreenPoint, protocol::ScreenPoint>> selectionRange() const;
    [[nodiscard]] bool selectionIsRectangle() const { return m_selection && m_selection->rectangle; }

    // Selected columns [first, last] of an absolute row, if any.
    [[nodiscard]] std::optional<std::pair<int, int>> selectedColumns(std::uint32_t row) const;

private:
    // Drops cached rows far from the view once the cache is over its limit.
    void trimHistory();

    // Empties the cache and starts a new epoch.
    void invalidateHistory();

    // Renumbers after `dropped` rows left the top of the scrollback: cached
    // rows, the scroll position and the selection move up with their text;
    // what was in the dropped rows is forgotten.
    void shiftHistory(std::uint64_t dropped);

    std::uint16_t m_cols = 0;
    std::uint16_t m_rows = 0;
    std::uint32_t m_historyRows = 0;

    // The daemon's dropped-rows counter the row numbers are based on.
    std::uint64_t m_historyDropped = 0;

    std::uint64_t m_historyEpoch = 0;
    protocol::Cursor m_cursor;
    protocol::Modes m_modes;
    protocol::ScreenColors m_colors{
        protocol::Rgb{0xD7, 0xDA, 0xE0},
        protocol::Rgb{0x0E, 0x10, 0x14},
        std::nullopt,
    };

    std::vector<Row> m_viewport;
    std::map<std::uint32_t, Row> m_history;

    // Absolute top row while scrolled back; unset while following.
    std::optional<std::uint32_t> m_scrolledTop;

    std::optional<Selection> m_selection;

    bool m_ready = false;
};

} // namespace matute::client
