// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/key_bindings.h"
#include "protocol/layout.h"
#include "protocol/screen.h"

#include <QPointer>
#include <QUrl>
#include <QWidget>

#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

class QStackedWidget;

namespace matute::client {

class BackgroundView;
class DaemonClient;
class PaneFrame;
class Splitter;
class TerminalView;

// The terminal area right of the sidebar: one page per tab in a
// QStackedWidget (the active tab's page shown), each page a tree of
// Splitters (1px dividers, 6px grab) with a TerminalView per pane. The tree
// is rebuilt from every layout.changed, reusing views by pane id and
// splitters by node id, so a pane keeps its screen and scroll state when the
// tree around it changes. Each pane sits in a PaneFrame whose header (title,
// close button) shows while its tab is split; unfocused panes of a split tab
// are dimmed. Shows
// the empty state when there are no tabs, or a status text instead of the
// terminals. With background.animation on, one BackgroundView sits under
// the stack, shared by every tab, and the terminals are translucent over it.
class TerminalArea : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TerminalArea)

public:
    enum class Direction {
        Left,
        Right,
        Up,
        Down,
    };

    explicit TerminalArea(DaemonClient& daemon, QWidget* parent = nullptr);
    ~TerminalArea() override;

    // Rebuilds pages, splits and views from the daemon's layout.
    void applyLayout(const protocol::Layout& layout);

    // Routes a screen update to the view showing its pane.
    void applyUpdate(const protocol::ScreenUpdate& update) const;

    // Sends the active tab's pane sizes again (after attaching).
    void resendSizes();

    // Every view re-renders with the current settings (theme::settings()).
    void applySettings();

    // Every view fetches its scrollback again (TerminalView::refetchHistory).
    void refetchHistory();

    // Panes in needs_input: those in split tabs get the attention line.
    void setAttentionPanes(std::set<protocol::PaneId> panes);

    // Header labels per pane: the title and the shortened directory.
    void setPaneLabels(std::map<protocol::PaneId, std::pair<QString, QString>> labels);

    // Text shown instead of the terminals (empty: show terminals).
    void setStatusText(const QString& text);

    // The focused pane of the active tab (0: none).
    [[nodiscard]] protocol::PaneId focusedPane() const;

    // The view showing a pane, if any.
    [[nodiscard]] TerminalView* viewFor(protocol::PaneId pane) const;

    // The frame (header + view) of a pane, if any.
    [[nodiscard]] PaneFrame* frameFor(protocol::PaneId pane) const;

    // The animated background, while background.animation is on.
    [[nodiscard]] BackgroundView* background() const { return m_background; }

    // The split widget of a layout node, if any (tests, screenshots).
    [[nodiscard]] Splitter* splitterFor(protocol::NodeId node) const;

    // The nearest pane of the active tab in a direction from the focused
    // one, by on-screen geometry; nullopt at the edge.
    [[nodiscard]] std::optional<protocol::PaneId> neighbor(Direction direction) const;

    // True if splitting a pane (right: side by side, else stacked) leaves
    // both halves at least their minimum size. Past that the split tree's
    // minimum would squeeze the sidebar or overflow the window. A pane not
    // on screen (another tab) can't be measured and counts as having room.
    [[nodiscard]] bool hasRoomToSplit(protocol::PaneId pane, bool right) const;

    // Gives keyboard focus to the focused pane's view.
    void focusTerminal() const;

    // Double-click on a split divider: the split's sizes go back to its
    // layout's shares (or equal ones) and ratiosChanged reports them.
    // False if there is no such split.
    bool resetSplit(protocol::NodeId node);

    // The divider menu's Reset All: resetSplit for every split of the active tab.
    void resetAllSplits();

    // The divider menu's sizes: the two children next to divider `index` of
    // split `node` (those at index - 1 and index) share the space they have
    // together as `first` : 1 - `first`; ratiosChanged reports the result.
    // False if there is no such divider or `first` is not inside (0, 1).
    bool setDividerShare(protocol::NodeId node, int index, double first);

    // ToggleZoom: the focused pane of the active split tab fills the tab
    // (the other panes are only hidden; their programs keep their size), or
    // the tab shows its split again. A zoom ends by itself when another pane
    // of the tab gets the focus or the tab is down to one pane. Client-only:
    // the daemon's layout doesn't change. False if there was nothing to do.
    bool toggleZoom();

    // Double-click on a pane header, or the divider menu's Zoom items:
    // toggleZoom for that pane of the active tab. A pane that isn't the
    // focused one is focused first (focusRequested); the zoom then starts
    // with the next layout, if that one focuses the pane.
    void toggleZoomOf(protocol::PaneId pane);

    // The zoomed pane of a tab (0: none).
    [[nodiscard]] protocol::PaneId zoomedPane(protocol::TabId tab) const;

    // ResizeLeft/Right/Up/Down: moves the divider next to the focused pane a
    // few cells in a direction. The nearest split along that axis is used,
    // its divider after the pane (before it for the last pane); the moved
    // shares are reported with ratiosChanged. False when there is no such
    // divider, the tab is zoomed or the pane on the shrinking side is at its
    // minimum size.
    bool moveDivider(Direction direction);

Q_SIGNALS:
    void actionRequested(matute::client::Action action);

    // The user clicked into a pane that isn't the focused one (or asked to
    // zoom one, see toggleZoomOf).
    void focusRequested(matute::protocol::PaneId pane);

    // The user clicked a pane header's close button.
    void closeRequested(matute::protocol::PaneId pane);

    // The user finished dragging a split divider, reset it (double-click) or
    // moved it with the keyboard.
    void ratiosChanged(matute::protocol::NodeId node, const std::vector<double>& ratios);

    // Right-click on a split divider (`pane` is 0), or on the header of
    // `pane`: then `node` and `index` name the divider right above that
    // header (Splitter::handleAbove), `node` being 0 if there is none.
    // `index` is that of the child after the divider.
    void dividerMenuRequested(matute::protocol::NodeId node, int index, matute::protocol::PaneId pane, QPoint globalPosition);

    // A tab was zoomed or unzoomed (toggleZoom, or the zoom ended).
    void zoomChanged();

    // Ctrl+click on a URL in a pane.
    void urlActivated(const QUrl& url);

    // Right-click (or Shift+Right-click over a mouse app) on a pane.
    void contextMenuRequested(matute::protocol::PaneId pane, QPoint globalPosition);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    // Returns the widget for a node, creating or reusing views and
    // splitters; records what each splitter should contain.
    QWidget* buildNode(const protocol::LayoutNode& node);

    PaneFrame* ensureFrame(protocol::PaneId pane);

    // Drops views, splitters and pages that are no longer in the layout.
    void removeStale(const std::set<protocol::PaneId>& panes, const std::set<protocol::TabId>& tabs);

    void updateVisibility();

    // Creates or removes the animated background for background.animation.
    void updateBackground();

    // Shows headers (a zoomed pane keeps its own), dims unfocused panes and
    // marks attention panes in split tabs.
    void updatePaneDecorations();

    // Drops zooms that ended (see toggleZoom), shows what earlier zooms hid
    // and hides, in each zoomed tab, every branch beside the zoomed pane's.
    void updateZoom();

    DaemonClient& m_daemon;
    QStackedWidget* m_stack;
    QWidget* m_empty;

    // Only while background.animation is on (a GL widget switches the
    // window to GPU composition, so it isn't created otherwise).
    BackgroundView* m_background = nullptr;

    // Holds widgets taken out of a splitter until they are placed again or deleted.
    QWidget* m_parking;

    std::map<protocol::PaneId, PaneFrame*> m_frames;
    std::set<protocol::PaneId> m_attention;
    std::map<protocol::PaneId, std::pair<QString, QString>> m_labels;
    std::map<protocol::NodeId, Splitter*> m_splits;
    std::map<protocol::TabId, QWidget*> m_pages;

    // During applyLayout: the children each live splitter must hold, in order.
    std::map<protocol::NodeId, std::vector<QWidget*>> m_expected;

    // The same from the previous layout (a changed child list re-applies ratios).
    std::map<protocol::NodeId, std::vector<QWidget*>> m_previousExpected;

    // Zoomed pane per tab, and the widgets the zooms hid (to show again).
    std::map<protocol::TabId, protocol::PaneId> m_zoomed;
    std::vector<QPointer<QWidget>> m_zoomHidden;

    // The pane toggleZoomOf zooms once the daemon reports it focused (0: none).
    protocol::PaneId m_pendingZoom = 0;

    protocol::Layout m_layout;
    QString m_status;
};

} // namespace matute::client
