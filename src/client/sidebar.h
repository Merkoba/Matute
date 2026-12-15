// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QPoint>
#include <QWidget>

class QBoxLayout;
class QLineEdit;
class QWidget;

namespace matute::client {

class BackgroundSwitcher;
class HoverFader;
class IconButton;
class PopupMenu;
class TabList;

// The main menu button: app icon, "Matute" and a chevron, painted as one
// button. Clicking opens the main menu; dragging moves the window
// (QWindow::startSystemMove); double-clicking toggles maximize. It sits at
// the left of the title bar (compact) or, with interface.titlebar off, at
// the top of the sidebar, where it is the window's only drag handle.
class AppHeader : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(AppHeader)

public:
    // compact: the title bar's shorter size, as wide as its content.
    explicit AppHeader(bool compact, QWidget* parent = nullptr);
    ~AppHeader() override;

    // The rounded button area (the menu opens below it).
    [[nodiscard]] QRect buttonRect() const;

    [[nodiscard]] QSize sizeHint() const override;

    // Shows the hover/pressed fill while the main menu is open.
    void setMenuOpen(bool open);

    // Sets the tooltip again with the Main Menu key (after keybindings change).
    void refreshShortcut();

Q_SIGNALS:
    void menuRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    HoverFader* m_hover;
    bool m_compact;
    bool m_menuOpen = false;

    // A press that may become a click (menu) or a drag (window move).
    bool m_pressed = false;
    QPoint m_pressPosition;
};

// The left sidebar: header (unless the title bar has the menu), the action row (New Tab, Go Back, Split Right,
// Split Down), the tab filter field with its menu button, the tab list and, at the bottom, the
// background switcher, on bg.sidebar. Typing in the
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

    // Shows or hides the header (hidden while the title bar has the menu);
    // the action row gets some room at the top instead.
    void setHeaderVisible(bool visible);

    // Tooltips again with the current keys (after keybindings change).
    void refreshShortcuts();

    // Puts the tab list under the filter field (it fills the rest) and
    // connects the two.
    void setTabList(TabList* list);

    [[nodiscard]] QLineEdit* filterField() const { return m_filter; }

    // The filter button's menu of filter modes.
    [[nodiscard]] PopupMenu& filterMenu() const { return *m_filterMenu; }

    // Dims the Go Back button while there is no tab to go back to (a single
    // tab, or a filter showing no other one).
    void setGoBackEnabled(bool enabled);
    [[nodiscard]] bool goBackEnabled() const;

    // The New Tab button (the layout picker opens below it).
    [[nodiscard]] QWidget* newTabButton() const { return m_newTab; }

    [[nodiscard]] BackgroundSwitcher* backgroundSwitcher() const { return m_switcher; }

Q_SIGNALS:
    void newTabClicked();
    void goBackClicked();
    void splitRightClicked();
    void splitDownClicked();

    // Middle clicks on the split buttons: the new pane goes left / above.
    void splitLeftClicked();
    void splitUpClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // The button right of the filter field: a menu of the ">mode" filters
    // (Working, Done, ...) below the field; an item types its filter there.
    void showFilterMenu();

    AppHeader* m_header;
    QBoxLayout* m_actions;
    QLineEdit* m_filter;
    QWidget* m_newTab = nullptr;
    IconButton* m_goBack = nullptr;
    PopupMenu* m_filterMenu;
    IconButton* m_splitRight = nullptr;
    IconButton* m_splitDown = nullptr;
    TabList* m_list = nullptr;
    BackgroundSwitcher* m_switcher;
};

} // namespace matute::client
