// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/messages.h"

#include <QPoint>
#include <QRect>
#include <QWidget>

class QAbstractButton;

namespace matute::client {

class ActionButtons;
class AppHeader;
class WindowButton;
struct PaneInfo;

// What the title bar shows for the focused pane, most important first.
struct TitleInfo {
    QString title;

    // "~/dir", or "host:/dir" inside ssh; empty when the title already
    // contains it.
    QString location;

    // The pane's 1-based position in its tab and the tab's pane count (shown
    // as "2/3" when the tab is split).
    int paneIndex = 0;
    int paneCount = 0;

    // The pane fills its split tab (zoomed); the pill says so.
    bool zoomed = false;

    // The pane's agent status ("Claude needs your input · ..."), empty when
    // none or idle.
    protocol::AgentState agentState = protocol::AgentState::None;
    QString agentSummary;

    friend bool operator==(const TitleInfo&, const TitleInfo&) = default;
};

// The title bar's info for a pane at paneIndex of paneCount in its tab.
TitleInfo makeTitleInfo(const PaneInfo& pane, int paneIndex, int paneCount);

// The title bar across the top of the frameless window: the main menu button
// (AppHeader) and the action buttons (New Tab, Go Back, Split Right, Split
// Down) on the left, the focused pane's info centered (title, full
// directory, position in a split, agent status; the less important parts
// elide or drop first when space is short), and minimize,
// maximize/restore and close on the right. Dragging its empty part moves the
// window (QWindow::startSystemMove); double-clicking toggles maximize.
// MainWindow hides it while fullscreen or with interface.titlebar = false.
class TitleBar : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TitleBar)

public:
    // window: the top-level it controls (and follows: maximized state,
    // activation).
    explicit TitleBar(QWidget* window);
    ~TitleBar() override;

    [[nodiscard]] AppHeader* menuButton() const { return m_header; }

    // The icon buttons right of the menu button.
    [[nodiscard]] ActionButtons& actions() const { return *m_actions; }

    // Tooltips again with the current keys (after keybindings change).
    void refreshShortcuts();

    // The centered info; an empty one shows nothing.
    void setInfo(const TitleInfo& info);
    [[nodiscard]] const TitleInfo& info() const { return m_info; }

    [[nodiscard]] QAbstractButton& minimizeButton() const;
    [[nodiscard]] QAbstractButton& maximizeButton() const;
    [[nodiscard]] QAbstractButton& closeButton() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool event(QEvent* event) override;

private:
    // The maximize button's icon and tooltip for the window's state.
    void updateMaximizeButton();

    QWidget* m_window;
    AppHeader* m_header;
    ActionButtons* m_actions;
    WindowButton* m_minimize;
    WindowButton* m_maximize;
    WindowButton* m_close;
    TitleInfo m_info;

    // Where the last paint put the info, and whether it had to cut any of it
    // (then hovering there shows all of it in a tooltip).
    QRect m_infoRect;
    bool m_infoCut = false;

    // A press on the empty part that may become a drag (window move).
    bool m_pressed = false;
    QPoint m_pressPosition;
};

} // namespace matute::client
