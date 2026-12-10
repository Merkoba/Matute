// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QPoint>
#include <QWidget>

namespace matute::client {

class HoverFader;

// The sidebar header: app icon, "Matute" and a chevron, painted as one
// button. Clicking opens the main menu; dragging moves the window
// (QWindow::startSystemMove, the only drag handle of the frameless window);
// double-clicking toggles maximize.
class SidebarHeader : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SidebarHeader)

public:
    explicit SidebarHeader(QWidget* parent = nullptr);
    ~SidebarHeader() override;

    // The rounded button area (the menu opens below it).
    [[nodiscard]] QRect buttonRect() const;

    // Shows the hover/pressed fill while the main menu is open.
    void setMenuOpen(bool open);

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
    bool m_menuOpen = false;

    // A press that may become a click (menu) or a drag (window move).
    bool m_pressed = false;
    QPoint m_pressPosition;
};

// The left sidebar: header, the action row (New Tab, Split Right, Split
// Down) and the tab list, on bg.sidebar.
class Sidebar : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Sidebar)

public:
    explicit Sidebar(QWidget* parent = nullptr);
    ~Sidebar() override;

    [[nodiscard]] SidebarHeader* header() const { return m_header; }

    // Puts the tab list under the action row (it fills the rest).
    void setTabList(QWidget* list);

Q_SIGNALS:
    void newTabClicked();
    void splitRightClicked();
    void splitDownClicked();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    SidebarHeader* m_header;
};

} // namespace matute::client
