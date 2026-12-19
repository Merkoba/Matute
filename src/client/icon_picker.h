// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/tab_badge.h"

#include <QAbstractButton>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QLineEdit;
class QTimer;

namespace matute::client {

class IconGrid;
class Overlay;

// A tab icon chooser: a search field over a grid of glyphs. Empty, the grid
// holds the built-in words' symbols; typing narrows it to the Nerd Font
// names that match (tab_symbols.h tabSymbolCandidates), led by what the
// text itself means if it is an icon value ("J", "U+F0E7", a pasted glyph).
// Up / Down move the highlight a row, Left / Right an item when the field
// is empty; a click highlights, Enter or a double-click emits chosen().
// The highlighted cell's name shows under the grid.
class IconPicker : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(IconPicker)

public:
    // One cell: the text it shows (a glyph, or a letter in the UI font) and
    // the value it stands for (a [tabs.symbols] value: a glyph name, or the
    // letter or code point as typed).
    struct Item {
        QString text;
        bool symbol = true;
        QString value;
    };

    explicit IconPicker(QWidget* parent = nullptr);
    ~IconPicker() override;

    // Starts from a value: a [tabs.symbols] value or a tab's icon text (a
    // glyph shows by its name). Empty: nothing highlighted.
    void setValue(const QString& value);

    // The highlighted cell's value; empty when none is. These three answer
    // for the field's text as it is now (flush()).
    [[nodiscard]] QString value();
    [[nodiscard]] const std::vector<Item>& items();
    [[nodiscard]] int currentIndex();

    void setCurrentIndex(int index);

    // Typing is searched for after a short pause, so a fast typist doesn't
    // wait on every key; this does a pending search now.
    void flush();
    [[nodiscard]] QLineEdit& field() const { return *m_field; }

    // Where a cell is, in the picker's coordinates (tests); empty when it
    // is scrolled out of view.
    [[nodiscard]] QRect cellRect(int index);

Q_SIGNALS:
    // Enter in the field (with a cell highlighted), or a double-click on a cell.
    void chosen();

    // The highlighted cell changed (-1: none).
    void currentChanged(int index);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    // The cells for the field's text.
    void rebuild();
    void refreshName();

    QLineEdit* m_field;
    IconGrid* m_grid;
    QLabel* m_name;
    QTimer* m_rebuildTimer;
    std::vector<Item> m_items;
    int m_current = -1;
};

// The Icon… dialog over `window`: an IconPicker starting at `current`, with
// Cancel, Automatic (done with an empty value) and Choose (done with the
// picker's value; Enter in the picker presses it). The caller shows it
// (MainWindow::showOverlay, or open()). automatic = false leaves the
// Automatic button out, for an icon that has no automatic choice.
Overlay* createIconPickerDialog(
    QWidget* window,
    const QString& title,
    const QString& current,
    const std::function<void(const QString& value)>& done,
    bool automatic = true
);

// A tab icon as a square button (the Layouts window, before the tab name):
// the icon on a tint of the tab's color, like the sidebar's badge, or the
// slashed ring of "automatic" (red-edged for a value the font can't show).
// The tooltip names the value. Clicking it (or Space) emits clicked(); the
// owner opens the picker.
class TabIconField : public QAbstractButton {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TabIconField)

public:
    explicit TabIconField(QWidget* parent = nullptr);
    ~TabIconField() override;

    // A [tabs.symbols] value (empty: automatic) and the tab color its
    // swatch takes (one of protocol::kTabColors; empty: a neutral one).
    void setTabIcon(const QString& value, const QString& color);
    [[nodiscard]] const QString& value() const { return m_value; }

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_value;
    QString m_color;

    // How the value shows; empty for automatic or one that can't.
    std::optional<TabBadge> m_badge;
};

} // namespace matute::client
