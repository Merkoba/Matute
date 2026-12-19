// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QPoint>
#include <QPointF>
#include <QWidget>

#include <optional>

namespace matute::client {

class DaemonClient;
class IconButton;
class TerminalView;

// The slim bar on top of a pane in a split tab: the pane's title and
// directory on the left, a close button on the right. Pressing the bar
// focuses the pane; dragging it moves the pane (dragMoved while the pointer
// travels, then dragDropped, or dragCancelled on Escape or a right press:
// the owner shows where the pane would land and moves it); a right-click
// opens the menu of the divider right above it (Splitter::handleAbove);
// double-clicking the bar zooms the pane or ends its zoom. The close button
// asks for the pane to be closed. The divider above is dragged by its own
// strip along the bar's top edge (splitter.cpp), not by the bar.
class PaneHeader : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(PaneHeader)

public:
    explicit PaneHeader(QWidget* parent = nullptr);
    ~PaneHeader() override;

    // The title (the program's or "Terminal") and the shortened directory.
    void setLabels(const QString& title, const QString& cwd);

    // The focused pane's header reads brighter.
    void setFocused(bool focused);

    // The close button's tooltip again with the current Close Pane key.
    void refreshShortcut();

    // True while the bar is being dragged (past the drag distance).
    [[nodiscard]] bool dragging() const { return m_dragging; }

    [[nodiscard]] const QString& title() const { return m_title; }
    [[nodiscard]] IconButton* closeButton() const { return m_close; }

    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    void pressed();
    void doubleClicked();
    void closeClicked();

    // The bar is being dragged and the pointer is at this global position.
    void dragMoved(QPoint globalPosition);

    // The drag ended with a release there.
    void dragDropped(QPoint globalPosition);

    // The drag ended without a drop.
    void dragCancelled();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    IconButton* m_close;
    QString m_title;
    QString m_cwd;
    bool m_focused = false;

    // Ends a drag in progress without a drop.
    void cancelDrag();

    // Where the left press that may turn into a drag happened (global), and
    // whether the pointer has moved far enough from it to be one.
    std::optional<QPointF> m_press;
    bool m_dragging = false;
};

// What TerminalArea puts in its splitters for each pane: a PaneHeader
// (shown only while the tab is split) over the pane's TerminalView.
class PaneFrame : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(PaneFrame)

public:
    PaneFrame(DaemonClient& daemon, protocol::PaneId pane, QWidget* parent = nullptr);
    ~PaneFrame() override;

    [[nodiscard]] TerminalView* view() const { return m_view; }
    [[nodiscard]] PaneHeader* header() const { return m_header; }

Q_SIGNALS:
    // The header's close button was clicked.
    void closeRequested(matute::protocol::PaneId pane);

    // The header was double-clicked.
    void zoomRequested(matute::protocol::PaneId pane);

    // The header is being dragged (PaneHeader::dragMoved), was dropped, or
    // its drag was cancelled.
    void moveDragged(matute::protocol::PaneId pane, QPoint globalPosition);
    void moveDropped(matute::protocol::PaneId pane, QPoint globalPosition);
    void moveCancelled();

private:
    PaneHeader* m_header;
    TerminalView* m_view;
};

} // namespace matute::client
