// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/key_bindings.h"
#include "protocol/layout.h"
#include "protocol/screen.h"

#include <QWidget>

namespace matute::client {

class DaemonClient;
class TerminalView;

// The terminal area right of the sidebar. Shows the active tab's focused
// pane, or a status text when there is nothing to show.
class TerminalArea : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TerminalArea)

public:
    explicit TerminalArea(DaemonClient& daemon, QWidget* parent = nullptr);
    ~TerminalArea() override;

    // Rebuilds the view from the daemon's layout.
    void applyLayout(const protocol::Layout& layout);

    // Routes a screen update to the view showing its pane.
    void applyUpdate(const protocol::ScreenUpdate& update);

    // Sends every visible pane's size again (after attaching).
    void resendSizes();

    // Text shown instead of the terminals (empty: show terminals).
    void setStatusText(const QString& text);

    // The focused pane of the active tab (0: none).
    [[nodiscard]] protocol::PaneId focusedPane() const;

    // The view showing a pane, if any.
    [[nodiscard]] TerminalView* viewFor(protocol::PaneId pane) const;

    // Gives keyboard focus to the focused pane's view.
    void focusTerminal();

Q_SIGNALS:
    void actionRequested(matute::client::Action action);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void updateVisibility();

    TerminalView* m_view;
    QString m_status;

    // Shown when the session has no tabs.
    QWidget* m_empty;
    bool m_hasTabs = false;
};

} // namespace matute::client
