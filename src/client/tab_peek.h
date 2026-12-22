// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/tab_list.h"
#include "client/terminal_renderer.h"
#include "protocol/layout.h"
#include "protocol/screen.h"

#include <QImage>
#include <QPainterPath>
#include <QWidget>

#include <map>
#include <optional>

class QTimer;
class QVariantAnimation;

namespace matute::client {

class DaemonClient;
class TerminalArea;

// The tab peek (tabs.peek): rest the pointer on a tab in the sidebar and a
// card opens beside the sidebar, its arrow pointing at the row, showing the
// bottom of one of that tab's panes live, read from the pane's own view
// (every tab's views exist, see TerminalArea). The pane is the one whose
// agent the row's ring is about, else the tab's focused one. While the card
// is open the daemon is asked to send that pane's screen too
// (session.watch), since the GUI is otherwise sent only the active tab's.
// Clicking the card goes to the pane. A child of the main window, over the
// terminal area: no popup window, so nothing for Wayland to place.
class TabPeek : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TabPeek)

public:
    // How long the pointer rests on a row before the card opens; moving to
    // another row while it is open switches at once.
    static constexpr int kOpenDelayMs = 350;

    // Grace after the pointer leaves the row, so it can travel to the card.
    static constexpr int kCloseDelayMs = 220;


    // layout and panes are the window's own, kept current by it (and
    // outliving the peek); the window says when they changed.
    TabPeek(
        DaemonClient& daemon,
        TerminalArea& area,
        TabList& tabs,
        const protocol::Layout& layout,
        const std::map<protocol::PaneId, PaneInfo>& panes,
        QWidget* window
    );
    ~TabPeek() override;

    // TabList::hoverChanged: the row the pointer rests on (0: none) and the
    // tab it leads to.
    void hoverChanged(protocol::TabId row, protocol::TabId target);

    // The layout or the panes' state changed. A tab that closes or becomes
    // the active one closes its card.
    void layoutChanged();
    void paneInfoChanged();

    // Opens the card for a row at once, without the delay (screenshots, tests).
    void showFor(protocol::TabId row, protocol::TabId target);

    // Closes the card and stops watching its pane.
    void dismiss();

    // The pane on the card (0: closed).
    [[nodiscard]] protocol::PaneId pane() const { return isVisible() ? m_pane : 0; }

Q_SIGNALS:
    // The card was clicked: go to its pane.
    void paneRequested(matute::protocol::PaneId pane);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Which rows of the pane the card shows.
    struct Content {
        int first = 0;
        int count = 0;
    };

    // Opens (or moves) the card for the hovered row now.
    void open();

    // The pane of the target tab to show; 0 if the tab is gone.
    [[nodiscard]] protocol::PaneId pickPane() const;

    // Asks the daemon for the pane's screen updates (0: none).
    void watch(protocol::PaneId pane);

    // Recomputes the rows shown and the card's place, and repaints what
    // changed (the screen only, unless the card moved or resized).
    void refresh();

    // Paints the shown rows into m_screen, reusing its buffer.
    void renderScreen(QSize logicalSize);

    // The `rows` rows ending at the last one that shows something.
    [[nodiscard]] Content measure(int rows) const;
    [[nodiscard]] const ScreenModel* model() const;

    // The card's rectangle, and the screen's inside it, in this widget.
    [[nodiscard]] QRectF cardRect() const;
    [[nodiscard]] QRectF screenRect() const;

    DaemonClient& m_daemon;
    TerminalArea& m_area;
    TabList& m_tabs;
    TerminalRenderer m_renderer;
    QTimer* m_openTimer;
    QTimer* m_closeTimer;
    QVariantAnimation* m_fade;
    qreal m_opacity = 1;

    const protocol::Layout& m_layout;
    const std::map<protocol::PaneId, PaneInfo>& m_panes;

    // The hovered row and the tab it leads to (0: none).
    protocol::TabId m_row = 0;
    protocol::TabId m_target = 0;

    // The pane on the card, and the one the daemon was asked to send.
    protocol::PaneId m_pane = 0;
    protocol::PaneId m_watched = 0;

    Content m_content;

    // The arrow tip's height, in this widget.
    qreal m_arrowY = 0;

    // The card and its arrow as one outline, rebuilt when either moves.
    QPainterPath m_outline;

    // The shown rows, painted again only after the screen changed (not for
    // every frame of the fade).
    QImage m_screen;
    bool m_screenDirty = true;
};

} // namespace matute::client
