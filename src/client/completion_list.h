// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

namespace matute::client {

// One completion choice: what the list shows (in the list's font; the
// editors' one falls back to the bundled Nerd Font symbols) and what
// replaces the typed text.
struct CompletionItem {
    QString label;
    QString insert;
};

// The choices for the text being typed: they replace [start, cursor).
struct Completion {
    int start = 0;
    std::vector<CompletionItem> items;

    // Accepting a choice also closes the string it is typed in (a whole
    // value, like an icon's name). False for a part of a longer value (a
    // step of a combo).
    bool closesString = true;
};

// The completion choices under a cursor: a card with up to kVisibleRows
// rows, the highlighted one filled. It never takes the focus: the widget
// being typed in keeps the keys and moves the highlight (moveHighlight). A
// click on a row calls `chosen` with it.
class CompletionList : public QWidget {
public:
    static constexpr int kVisibleRows = 8;
    static constexpr int kRowHeight = 22;
    static constexpr int kPadding = 4;
    static constexpr int kMaxWidth = 360;

    CompletionList(QWidget* parent, std::function<void(int)> chosen);

    // The choices, the first one highlighted; sized to them in the list's
    // font (setFont first).
    void setItems(std::vector<CompletionItem> items);

    [[nodiscard]] const std::vector<CompletionItem>& items() const { return m_items; }
    [[nodiscard]] int index() const { return m_index; }

    // Moves the highlight by `delta` rows, stopping at the ends, and keeps
    // it in view.
    void moveHighlight(int delta);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    std::function<void(int)> m_chosen;
    std::vector<CompletionItem> m_items;
    int m_index = 0;

    // The first row shown.
    int m_first = 0;
};

} // namespace matute::client
