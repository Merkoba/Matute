// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/daemon_client.h"
#include "protocol/layout.h"

#include <QWidget>

#include <map>

namespace matute::client {

class TerminalView;

// The top-level window. Milestone 2: a normal (decorated) window showing the
// active tab's focused pane; while not attached it shows the connection
// state instead. Remembers its size and maximized state (QSettings
// window/size, window/maximized). Closing it detaches; nothing is killed.
class MainWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(MainWindow)

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Starts connecting to the daemon.
    void start();

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void restoreSettings();
    void saveSettings() const;

    // Text shown instead of a terminal; empty while attached.
    [[nodiscard]] QString statusText() const;

    // Shows the active tab's focused pane.
    void applyLayout(const protocol::Layout& layout);

    // Shows the terminal while attached, the status text otherwise.
    void updateVisibility();

    // Window title from the shown pane's title (OSC 0/2 or its program).
    void updateTitle();

    DaemonClient* m_daemon;
    TerminalView* m_view;
    protocol::Layout m_layout;

    // Latest title of every pane (pane.meta, attach result).
    std::map<protocol::PaneId, QString> m_titles;
};

} // namespace matute::client
