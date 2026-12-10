// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/daemon_client.h"
#include "client/key_bindings.h"
#include "client/theme.h"
#include "protocol/layout.h"

#include <QWidget>

#include <map>

namespace matute::client {

class Sidebar;
class Splitter;
class TerminalArea;
class WindowFrame;

// The top-level, frameless window: the sidebar (header = drag handle and
// main menu button) and the terminal area, separated by a draggable 1px
// divider; invisible resize grips along the edges (WindowFrame). Runs the
// window-level actions (tabs, splits, focus, sidebar) and remembers window
// size, maximized state, sidebar width and visibility in QSettings.
// Closing it detaches; nothing is killed.
class MainWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(MainWindow)

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Starts connecting to the daemon.
    void start();

    // Screenshots only: shows a layout as if attached, without a daemon.
    void preview(const protocol::Layout& layout, const QList<QJsonObject>& panes);

    // Runs an app action (from a key binding, a button or a menu).
    void runAction(Action action);

    void setSidebarVisible(bool visible);
    [[nodiscard]] bool sidebarVisible() const;

    [[nodiscard]] DaemonClient& daemon() const { return *m_daemon; }
    [[nodiscard]] TerminalArea& terminalArea() const { return *m_area; }
    [[nodiscard]] Sidebar& sidebar() const { return *m_sidebar; }
    [[nodiscard]] const protocol::Layout& currentLayout() const { return m_layout; }

protected:
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;

private:
    void restoreSettings();
    void saveSettings() const;

    // Text shown instead of the terminals; empty while attached.
    [[nodiscard]] QString statusText() const;

    void applyLayout(const protocol::Layout& layout);
    void onStateChanged();

    // Window title from the focused pane's title (OSC 0/2 or its program).
    void updateTitle();

    // Moves to the previous (-1) or next (+1) tab, wrapping around.
    void cycleTab(int step);

    DaemonClient* m_daemon;
    Splitter* m_splitter;
    Sidebar* m_sidebar;
    TerminalArea* m_area;
    WindowFrame* m_frame;
    protocol::Layout m_layout;

    // Latest title of every pane (pane.meta, attach result).
    std::map<protocol::PaneId, QString> m_titles;

    // Sidebar width to restore when it is shown again.
    int m_sidebarWidth = theme::kSidebarWidth;

    // preview() was called: no connection states are shown.
    bool m_preview = false;
};

} // namespace matute::client
