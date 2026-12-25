// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QPoint>
#include <QWidget>

class QAbstractButton;
class QBoxLayout;
class QLineEdit;
class QVariantAnimation;
class QWidget;

namespace matute::client {

class ActionButtons;
class BackgroundSwitcher;
class HoverFader;
class PopupMenu;
class TabList;

// The main menu button: app icon and "Matute", painted as one button.
// Clicking opens the main menu; dragging moves the window
// (QWindow::startSystemMove); double-clicking toggles maximize. It sits at
// the left of the title bar or, with interface.titlebar off, at the top left
// of the sidebar, where a narrow sidebar hides the "Matute" wordmark
// (setWordmarkVisible) and only the app icon shows.
class AppHeader : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(AppHeader)

public:
    explicit AppHeader(QWidget* parent = nullptr);
    ~AppHeader() override;

    // The rounded button area (the menu opens below it).
    [[nodiscard]] QRect buttonRect() const;

    // The size of what it shows; the minimum is the icon alone.
    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

    // Width with the wordmark, whether it shows or not.
    [[nodiscard]] int fullWidth() const;

    // Shows or hides the "Matute" wordmark (shown by default).
    void setWordmarkVisible(bool visible);
    [[nodiscard]] bool wordmarkVisible() const { return m_wordmark; }

    // Shows the hover/pressed fill while the main menu is open; the app icon
    // stays popped and tilted meanwhile.
    void setMenuOpen(bool open);

    // Sets the tooltip again with the Main Menu key (after keybindings change).
    void refreshShortcut();

Q_SIGNALS:
    void menuRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    // The app icon's transform: it grows a little while hovered or open,
    // wiggles once on enter and stays tilted while the menu is open.
    void paintMark(QPainter& painter, const QRectF& area) const;

    HoverFader* m_hover;

    // Eases to 1 while the main menu is open (the icon's pop and tilt).
    HoverFader* m_open;

    // Runs 0..1 once per pointer enter: the icon's wiggle.
    QVariantAnimation* m_wiggle;

    bool m_menuOpen = false;
    bool m_wordmark = true;

    // A press that may become a click (menu) or a drag (window move).
    bool m_pressed = false;
    QPoint m_pressPosition;
};

// The left sidebar: the header row (the main menu button and the action
// buttons right of it; only while the title bar is off, which otherwise has
// them; its empty part moves the window), the tab filter field with its menu button, the tab list, the
// thin Go To Top / Go To Bottom buttons that scroll it and, at the bottom,
// the background switcher, on bg.sidebar. Typing in the
// field filters the list; Up/Down highlight a tab, Enter goes to the
// highlighted one (the first match until the arrows move it), Escape clears the
// field (or, when already empty, gives the terminal the focus back).
class Sidebar : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Sidebar)

public:
    explicit Sidebar(QWidget* parent = nullptr);
    ~Sidebar() override;

    [[nodiscard]] AppHeader* header() const { return m_header; }

    // The action buttons right of the main menu button.
    [[nodiscard]] ActionButtons& actions() const { return *m_actions; }

    // Shows or hides the header row (hidden while the title bar has the menu
    // and the buttons); the filter field gets some room at the top instead.
    // While shown, the sidebar is at least as wide as the row's icons, and
    // the menu button's wordmark shows only when the whole row fits.
    void setHeaderVisible(bool visible);

    // Tooltips again with the current keys (after keybindings change).
    void refreshShortcuts();

    // Puts the tab list under the filter field (it fills the rest) and
    // connects the two.
    void setTabList(TabList* list);

    [[nodiscard]] QLineEdit* filterField() const { return m_filter; }

    // The filter button's menu of filter modes.
    [[nodiscard]] PopupMenu& filterMenu() const { return *m_filterMenu; }

    [[nodiscard]] BackgroundSwitcher* backgroundSwitcher() const { return m_switcher; }

    // The buttons under the tab list that scroll it to its top and bottom
    // (their row is hidden while the whole list fits).
    [[nodiscard]] QAbstractButton* scrollTopButton() const { return m_scrollTop; }
    [[nodiscard]] QAbstractButton* scrollBottomButton() const { return m_scrollBottom; }

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // The button right of the filter field: a menu of the ">mode" filters
    // (Working, Done, ...) below the button; an item types its filter into
    // the field.
    void showFilterMenu();

    // Shows the menu button's wordmark when the header row has room for it.
    void fitHeaderRow();

    QWidget* m_headerRow;
    AppHeader* m_header;
    ActionButtons* m_actions;

    // A press on the header row's empty part that may become a window move.
    bool m_rowPressed = false;
    QPoint m_rowPressPosition;
    QBoxLayout* m_filterRow = nullptr;
    QLineEdit* m_filter;
    QWidget* m_filterButton = nullptr;
    PopupMenu* m_filterMenu;
    TabList* m_list = nullptr;

    // Go To Top / Go To Bottom: scroll the tab list to an end. Their row is
    // hidden while the whole list fits.
    QWidget* m_scrollRow;
    QAbstractButton* m_scrollTop;
    QAbstractButton* m_scrollBottom;

    BackgroundSwitcher* m_switcher;
};

} // namespace matute::client
