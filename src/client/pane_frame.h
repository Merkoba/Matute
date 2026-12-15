// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QPointer>
#include <QSplitterHandle>
#include <QWidget>

#include <memory>

namespace matute::client {

class DaemonClient;
class IconButton;
class TerminalView;

// The slim bar on top of a pane in a split tab: the pane's title and
// directory on the left, a close button on the right. Pressing the bar
// focuses the pane; dragging it up or down moves the split divider right
// above it (Splitter::handleAbove), and the bar shows the resize cursor
// whenever there is such a divider; a right-click asks for the header menu
// (that divider's sizes, and zoom); double-clicking the bar zooms the pane
// or ends its zoom. The close button asks for the pane to be closed.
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

    // The bar drags the divider above it, so it shows the resize cursor,
    // unless nothing lies above (the pane sits at the top of its tab or is
    // zoomed). Checked on every entry; TerminalArea calls it too, since a
    // zoom changes it under a resting mouse.
    void refreshCursor();

    [[nodiscard]] const QString& title() const { return m_title; }
    [[nodiscard]] IconButton* closeButton() const { return m_close; }

    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    void pressed();
    void doubleClicked();
    void menuRequested(QPoint globalPosition);
    void closeClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    IconButton* m_close;
    QString m_title;
    QString m_cwd;
    bool m_focused = false;

    // The left press that may turn into a divider drag, and the handle being
    // dragged once the mouse moved far enough (null before that).
    std::unique_ptr<QMouseEvent> m_press;
    QPointer<QSplitterHandle> m_dragHandle;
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

    // The header was right-clicked.
    void headerMenuRequested(matute::protocol::PaneId pane, QPoint globalPosition);

private:
    PaneHeader* m_header;
    TerminalView* m_view;
};

} // namespace matute::client
