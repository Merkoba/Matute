// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <vector>

class QLineEdit;

namespace matute::client {

// One row of the command palette.
struct PaletteItem {
    // "Split Right", "Go to Tab: api", "New Tab: dev".
    QString label;

    // Shown muted on the right: the action's shortcut, or what kind of row
    // it is ("Tab", "Layout").
    QString detail;

    std::function<void()> run;
};

// The palette's rows matching `filter`, as indexes into items: every word
// of the filter must occur in the label (case doesn't matter). Rows whose
// label starts with the filter come first, then rows where a word starts
// with it, then the rest. Within each group the rows used recently come
// first (`recent`: labels by last use, most recent first), then the others
// in the items' own order; so with no filter the list starts with the last
// commands run.
std::vector<std::size_t> filterPaletteItems(const std::vector<PaletteItem>& items, const QString& filter, const QStringList& recent = {});

// The command palette (Action::CommandPalette, main menu): a field over a
// list of everything that can be run (every action with its shortcut, the
// tabs, the layouts), filtered as you type. Up/Down move, Enter runs the
// highlighted row, Escape or a click outside closes. It covers the window
// like an Overlay, with its card near the top. Closes before it runs a row
// (finished() first), so the row can take the focus itself; deletes itself.
// The rows run recently lead the list (`recent`, see filterPaletteItems);
// itemRun() tells the owner which row to remember.
class CommandPalette : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(CommandPalette)

public:
    CommandPalette(QWidget* window, std::vector<PaletteItem> items, QStringList recent = {});
    ~CommandPalette() override;

    // Shows it over the window with the focus in the field.
    void open();

    // Closes it without running anything.
    void dismiss();

    [[nodiscard]] QLineEdit* field() const { return m_field; }

    // The labels listed for the current filter, in order, and the
    // highlighted one (empty if none match).
    [[nodiscard]] QStringList shownLabels() const;
    [[nodiscard]] QString highlightedLabel() const;

Q_SIGNALS:
    // Closed, by running a row or not.
    void finished();

    // A row is about to run (after finished()).
    void itemRun(const QString& label);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void applyFilter();
    void moveHighlight(int delta);
    void runHighlighted();
    void layoutCard();

    // The card and the list inside it, in this widget's coordinates.
    [[nodiscard]] QRect cardRect() const;
    [[nodiscard]] QRect listRect() const;

    // Rows of the list on screen at once.
    [[nodiscard]] int visibleRows() const;

    // The shown row under a point, or -1.
    [[nodiscard]] int rowAt(QPoint position) const;

    QWidget* m_window;
    QLineEdit* m_field;
    std::vector<PaletteItem> m_items;

    // Labels of the rows run before, most recent first.
    QStringList m_recent;

    // Indexes into m_items for the current filter.
    std::vector<std::size_t> m_shown;

    // Index into m_shown, and the first row drawn.
    int m_highlighted = 0;
    int m_scroll = 0;

    bool m_closing = false;
};

} // namespace matute::client
