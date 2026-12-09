// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/screen_model.h"
#include "client/terminal_renderer.h"
#include "protocol/messages.h"

#include <QImage>
#include <QWidget>

#include <vector>

class QTimer;

namespace matute::client {

class DaemonClient;

// Shows one pane: applies its screen updates to a ScreenModel, repaints the
// changed rows into a backing image at device resolution and blits it, draws
// the cursor on top, and tells the daemon its grid size (pane.resize) when
// the widget or the font metrics change.
class TerminalView : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TerminalView)

public:
    explicit TerminalView(DaemonClient& daemon, QWidget* parent = nullptr);
    ~TerminalView() override;

    // The pane to show (0: none). Clears the screen until its first update.
    void setPane(protocol::PaneId pane);
    [[nodiscard]] protocol::PaneId pane() const { return m_pane; }

    // Applies an update for this view's pane (others are ignored).
    void applyUpdate(const protocol::ScreenUpdate& screen);

    // Sends the current grid size even if unchanged (after (re)attaching).
    void resendSize();

    [[nodiscard]] const ScreenModel& model() const { return m_model; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool event(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    // Schedules a pane.resize for the next event-loop turn (one per turn).
    void scheduleResize();
    void sendResize(bool force);

    // Re-creates the backing image for the current size and pixel ratio.
    void ensureImage();

    // Paints the rows marked dirty into the backing image.
    void renderDirtyRows();

    void markAllDirty();

    // Cursor blinking runs only while focused and the program asks for it.
    void updateBlink();

    DaemonClient& m_daemon;
    protocol::PaneId m_pane = 0;
    ScreenModel m_model;
    TerminalRenderer m_renderer;
    QImage m_image;
    std::vector<bool> m_dirtyRows;
    bool m_allDirty = true;
    QTimer* m_resizeTimer;
    QTimer* m_blinkTimer;
    bool m_blinkOn = true;

    // The grid size and cell size last sent with pane.resize.
    QSize m_sentGrid;
    QSize m_sentCell;
};

} // namespace matute::client
