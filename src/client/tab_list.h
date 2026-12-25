// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"
#include "protocol/messages.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>
#include <QWindow>

#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

class QLineEdit;
class QTimer;
class QVariantAnimation;

namespace matute::client {

class PopupMenu;
struct MenuItem;

// What the GUI knows about a pane from pane.meta.
struct PaneInfo {
    QString title;
    QString cwd;

    // Host and directory the shell reports when it is on another machine
    // (OSC 7 inside ssh); empty when local.
    QString remoteHost;
    QString remoteCwd;

    // The foreground program when it isn't the shell ("nvim", "ssh").
    QString program;

    protocol::AgentState agentState = protocol::AgentState::None;
    QString agentName;
    QString agentMessage;
};

// The pane of a tab whose agent state is the most urgent (needs_input >
// done > working > idle), or 0 if no pane has one.
protocol::PaneId mostUrgentPane(const protocol::TabLayout& tab, const std::map<protocol::PaneId, PaneInfo>& panes);

// "Claude needs your input": the agent (capitalized, or "Agent") and what
// its state means. Empty for none/idle.
QString agentHeadline(const PaneInfo& pane);

// The headline plus the agent's message if any ("Claude needs your input ·
// Permission: Bash").
QString agentSummary(const PaneInfo& pane);

// The vertical tab list in the sidebar, painted as one widget (rows of
// theme::kTabRowHeight). A row shows a fixed state slot with the most urgent
// agent state of its panes (spinner: working, pulsing amber dot:
// needs_input, green check: done; tooltip with the agent's message unless the tab peek shows it; the
// animations run only while the window is visible; with tabs.icons on the
// slot goes away and the state is a ring around the icon), the tab name with a
// muted pane count when split (hidden with tabs.pane-count off), the
// focused pane's directory (home as ~, elided from the left) and an "x"
// visible on hover, on the active tab and on selected tabs. Click activates
// (and clears the filter and the selection), Shift+click selects the range
// from the anchor (the last clicked tab, else the active one), Ctrl+click
// toggles a tab in the selection; "x" on a selected tab closes the whole
// selection, and so does Delete while a selection of two or more holds
// the focus (Escape clears it). Middle-click closes at once when nothing runs, "x" asks
// first; double-click renames inline (Enter commits, Escape cancels,
// empty restores the automatic name), drag reorders, right-click opens a
// context menu, double-click on the empty space below the rows asks for a
// new tab. A tab's subtabs (TabLayout::parent) are indented rows under it,
// beside a thin line in the tab's color.
// A group folds to its first tab's row by hand (TabLayout::collapsed, kept
// by the daemon): that row has a chevron left of the "x", shown with it,
// that folds and unfolds it, and so does the menu. With tabs.auto-collapse
// on the chevron goes and only the active tab's group shows its subtabs. A
// collapsed group's row carries a "+N" pill, the most urgent agent state of the whole
// group, is the active row while one of its tabs is, and leads to the tab
// of the group that asks for attention (an agent waiting or done, else an
// unread bell), else to the one used last; its "x", like every way of closing a tab that has subtabs, lets the window ask
// whether the group or only the tab goes. Dragging moves a subtab among
// its siblings and any other tab, with its subtabs, among the tabs that
// aren't subtabs. A filter (setFilter, typed in the sidebar's field) hides the
// tabs that don't match and lists subtabs like any tab; reordering is off while it is set, and the field's
// Up/Down arrows move a highlight through the rows that Enter goes to. Wheel scrolls, with a thin overlay scroll indicator shown
// while hovering or scrolling, which the mouse can drag. The list only emits requests; the daemon's
// next layout is what changes it.
class TabList : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TabList)

public:
    explicit TabList(QWidget* parent = nullptr);
    ~TabList() override;

    void setSessionLayout(const protocol::Layout& layout);
    void setPaneInfo(const std::map<protocol::PaneId, PaneInfo>& panes);

    // The settings changed: tabs.auto-collapse decides which rows there are
    // (rebuilt, and the active tab scrolled to, only when it changed).
    void settingsChanged();

    // Shows only the tabs whose name, pane titles or directories contain
    // every word of `text` (case-insensitive); empty shows them all. A first
    // word starting with ">" is a mode that keeps tabs by what their panes
    // are doing instead (">working", ">done", ">tasks", ">input", ">idle",
    // ">agents", ">split", ">remote", ">bell"; a prefix such as ">w" is enough, an
    // unknown mode shows nothing); the words after it filter as usual. The
    // active tab, once shown, stays in the list when it stops matching, until
    // another tab is active or the filter changes. A new
    // filter clears the selection, so hidden tabs are never closed with it.
    void setFilter(const QString& text);
    [[nodiscard]] const QString& filter() const { return m_filter; }

    // Ends filtering from the filter field: activates the highlighted tab,
    // else the first matching one (`pickFirst`, Enter), or the active one
    // (Escape), which gives the terminal the focus back, and asks for the
    // filter to be cleared (kept with tabs.sticky-filter).
    void finishFilter(bool pickFirst);

    // Up/Down in the filter field: moves the keyboard highlight `delta` rows
    // through the visible tabs, wrapping around. Without a highlight it
    // starts from the active tab (or from the top or bottom when that one is
    // hidden).
    void moveHighlight(int delta);

    // The tab Enter in the filter field goes to (0: none). While a filter is
    // set it is the first match until the arrows move it.
    [[nodiscard]] protocol::TabId highlightedTab() const { return m_highlighted; }
    void clearHighlight();

    // The tabs the filter keeps, in order (all of them without one). The
    // subtabs of a collapsed group count: they are a click on its row away.
    [[nodiscard]] std::vector<protocol::TabId> visibleTabs() const;

    // The tab a group's row leads to while its subtabs are folded away: the
    // one of the group (`head`: the tab heading it) used last, else `head`.
    [[nodiscard]] protocol::TabId groupTarget(protocol::TabId head) const;

    // Where Previous Tab (-1) and Next Tab (+1) go without a filter: the tab
    // of the row `step` rows from the one the active tab is in, wrapping
    // around. A collapsed group is one row, leading to groupTarget; the
    // subtabs of the other groups are rows of their own. 0: no other row.
    [[nodiscard]] protocol::TabId rowStepTarget(int step) const;

    // The pane the tab peek (tabs.peek) shows for a row: the one whose agent
    // the row's state is about (for a collapsed group, maybe in a folded
    // subtab), else the focused pane of the tab a click on the row opens.
    // 0 when the row isn't shown or that pane is in the active tab.
    [[nodiscard]] protocol::PaneId peekPane(protocol::TabId row) const;

    // The multi-selection, in list order (empty: none).
    [[nodiscard]] std::vector<protocol::TabId> selectedTabs() const;
    void clearSelection();

    // Briefly highlights a tab's row (a bell in one of its panes).
    void flashBell(protocol::TabId tab);

    // Marks an inactive tab with a sticky bell indicator until it becomes
    // active (ignored for the active tab).
    void markBell(protocol::TabId tab);

    // Clears every sticky bell indicator (e.g. when tabs.bell leaves "sticky").
    void clearBells();
    [[nodiscard]] bool hasBell(protocol::TabId tab) const;

    // Opens the inline editor on a tab's name.
    void startRename(protocol::TabId tab);

    // What a pane dragged over the list (by its header) would be dropped
    // on: a tab's row, or the empty space below the rows (a tab of its own).
    struct PaneDrop {
        enum class Kind {
            None,
            Tab,
            NewTab,
        };

        Kind kind = Kind::None;
        protocol::TabId tab = 0;
        friend bool operator==(const PaneDrop&, const PaneDrop&) = default;
    };

    // The drop at a position in the list.
    [[nodiscard]] PaneDrop paneDropAt(QPoint position) const;

    // Marks the drop a dragged pane is over (Kind::None: no mark): an accent
    // outline on the row, or a "New tab" slot below the last row.
    void setPaneDrop(const PaneDrop& drop);
    [[nodiscard]] const PaneDrop& paneDrop() const { return m_paneDrop; }

    // Row geometry (widget coordinates, scrolled); null if not in the list.
    [[nodiscard]] QRect rowRect(protocol::TabId tab) const;
    [[nodiscard]] QRect closeButtonRect(protocol::TabId tab) const;

    // The chevron that folds and unfolds the group a row heads; null for a
    // row without one (see foldRect).
    [[nodiscard]] QRect foldButtonRect(protocol::TabId tab) const;

    // Scrolls the list to its first or last row (the active tab stays).
    void scrollToTop();
    void scrollToBottom();

    // Whether there are rows past the top or the bottom edge.
    [[nodiscard]] bool canScrollUp() const;
    [[nodiscard]] bool canScrollDown() const;

    // The context menu (screenshots open it without a click).
    void openContextMenu(protocol::TabId tab, QPoint globalPosition, bool animate = true);

    // Whether the state animations are running (tests).
    [[nodiscard]] bool isAnimating() const;

    // Paints the animations at a fixed time instead of the clock and stops
    // them (screenshots).
    void freezeAnimations(qint64 ms);

Q_SIGNALS:
    // canScrollUp or canScrollDown changed.
    void scrollEndsChanged();

    void activateRequested(protocol::TabId tab);
    void closeRequested(protocol::TabId tab);

    // Middle-click: close without asking when nothing is running in it.
    void quickCloseRequested(protocol::TabId tab);

    // "x" or the menu on a tab of a selection of two or more.
    void closeSelectedRequested(const std::vector<protocol::TabId>& tabs);

    // The tabs shown may have changed (a new layout, filter, pane state or
    // bell); also sent when the layout changed and they did not.
    void visibleTabsChanged();

    // The pointer rests on another row (0: on none, or a press or drag
    // started). The tab peek follows it.
    void hoverChanged(matute::protocol::TabId row);

    // A tab was picked while filtering and tabs.sticky-filter is off: the
    // filter field should clear (which comes back through setFilter).
    void filterResetRequested();
    void renameRequested(protocol::TabId tab, const QString& name);

    // The inline editor closed (committed or cancelled), before the focus
    // goes back to the terminal.
    void renameFinished();
    void moveRequested(protocol::TabId tab, int index);

    // The menu's Color submenu: one of protocol::kTabColors, or empty for
    // automatic. Sent for each tab of the selection when the tab is in one.
    void colorRequested(protocol::TabId tab, const QString& color);

    // The menu's Background submenu: a background.animation value for the
    // tab to show instead of the setting, or empty for none. Sent for each
    // tab of the selection when the tab is in one.
    void backgroundRequested(protocol::TabId tab, const QString& background);

    // The menu's Icon…: the picker should open for these tabs (the
    // selection when the tab is in one), starting at the tab's own icon
    // (TabLayout::icon; empty: automatic).
    void iconRequested(const std::vector<protocol::TabId>& tabs, const QString& current);
    void splitRequested(protocol::TabId tab, bool right);

    // The menu's New Subtab: a subtab in the group `tab` is in.
    void subtabRequested(protocol::TabId tab);

    // The menu's "Make Subtab Of" (`parent`: the tab to go under) and "Move
    // Out of Group" (0).
    void parentRequested(protocol::TabId tab, protocol::TabId parent);

    // The chevron of a group's row, or the menu's Collapse Group / Expand
    // Group: the group `tab` is in should fold or unfold.
    void collapseRequested(protocol::TabId tab, bool collapsed);

    // The menu's "Promote to Parent": the subtab should head its group.
    void promoteRequested(protocol::TabId tab);

    // Double-click on the empty space below the last row (an overflowing
    // list keeps a row's worth of it at the end).
    void newTabRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Rows are addressed by their position among the tabs with a row (a
    // "slot"); tabAt maps one back to the tab.
    [[nodiscard]] int indexOf(protocol::TabId tab) const;
    [[nodiscard]] int indexAt(QPoint position) const;
    [[nodiscard]] const protocol::TabLayout& tabAt(int index) const;
    [[nodiscard]] int visibleCount() const;
    void resetFilterAfterPick();
    [[nodiscard]] QRect rowRectAt(int index) const;

    // Where the inline editor goes: over a tab's name, short of the row's
    // buttons.
    [[nodiscard]] QRect titleRect(protocol::TabId tab) const;

    // Where a row's text starts, from its left edge.
    [[nodiscard]] static int textOffset();
    // Height of the rows and their gaps alone.
    [[nodiscard]] int rowsHeight() const;
    // Scrollable height: the rows plus an empty tail below the last one, so
    // there is always room to double-click for a new tab.
    [[nodiscard]] int contentHeight() const;
    [[nodiscard]] int maxScroll() const;

    void paintRow(QPainter& painter, const protocol::TabLayout& tab, const QRect& row, bool dragged);
    void paintAgentState(QPainter& painter, QPointF center, protocol::AgentState state) const;

    // A thin line down the indent of each group's subtab rows, in the
    // group's color, tying them to the tab above (none while filtering,
    // where rows are single tabs).
    void paintGroupRails(QPainter& painter) const;

    // The color of a tab's icon (its own, else the automatic one), which its
    // subtabs without a color wear too.
    [[nodiscard]] QColor groupColor(const protocol::TabLayout& head) const;

    // The tab's icon (tabs.icons) at the row's start.
    void paintBadge(QPainter& painter, const protocol::TabLayout& tab, const QRectF& row) const;

    // With tabs.icons on, the agent state as a ring around the icon: an arc
    // running along it (working), a breathing amber ring (needs input), a
    // still green ring (done), else a still amber ring for a sticky bell.
    void paintStateRing(QPainter& painter, const QRectF& badge, protocol::AgentState state, bool bell) const;

    // The icon's square in a row.
    [[nodiscard]] static QRectF badgeRect(const QRectF& row);

    // The state slot of a row (with tabs.icons on: the icon and its ring).
    [[nodiscard]] static QRect stateRect(const QRect& row);

    // Starts the state animation timer while a tab is working or needs
    // input and the window is visible (shown and exposed); stops it otherwise.
    void updateAnimation();
    [[nodiscard]] qint64 animationMs() const;
    void paintScrollIndicator(QPainter& painter);

    // The scroll indicator's thumb (none when the list fits), and whether a
    // position is on the strip at the right edge where it takes the mouse.
    [[nodiscard]] std::optional<QRectF> indicatorThumb() const;
    [[nodiscard]] bool overIndicator(QPoint position) const;
    void setHoveringIndicator(bool hovering);

    // A left press on the indicator drags its thumb (from the track, the
    // thumb's middle jumps to the pointer first) until the release.
    void beginIndicatorDrag(int y);
    void dragIndicator(int y);
    void endIndicatorDrag(QPoint position);

    void setHovered(protocol::TabId tab);
    void scrollBy(int delta);
    void ensureVisible(int index);

    // Keeps the scroll position inside the list after its rows or its
    // height changed.
    void clampScroll();

    // Emits scrollEndsChanged when canScrollUp or canScrollDown changed since
    // the last report; called wherever the position or the range may change.
    void reportScrollEnds();

    // Shows the scroll indicator, then fades it out after a moment.
    void pokeScrollIndicator();

    // The drop index for the dragged row at the current pointer position.
    [[nodiscard]] int dropIndex() const;

    void finishRename(bool commit);

    // The context menu's Color submenu for a tab, its current color checked.
    [[nodiscard]] std::vector<MenuItem> colorItems(protocol::TabId tab);

    // The context menu's Background submenu: Default, Off, Random and the
    // presets, the tab's own checked.
    [[nodiscard]] std::vector<MenuItem> backgroundItems(protocol::TabId tab);

    // Recomputes m_matching from the filter, then the rows.
    void applyFilter();

    // Recomputes m_visible, the rows: with a filter the tabs it keeps; else
    // every tab that isn't a subtab, and the subtabs of the groups that
    // aren't collapsed (groupFolded).
    void buildRows();

    // Whether the group `head` heads is collapsed to its row: as the user
    // left it (TabLayout::collapsed), or with tabs.auto-collapse every group
    // but the active tab's; all of them while a tab that isn't a subtab is
    // dragged, none while a filter lists the tabs.
    [[nodiscard]] bool groupFolded(const protocol::TabLayout& head) const;

    // The row a tab is in: its own, or its group's while that is collapsed
    // (-1: none).
    [[nodiscard]] int rowOf(protocol::TabId tab) const;

    // The fold button of `tab` in `row`: a chevron left of the close button,
    // painted when that one is. Null unless the tab
    // heads a group the user folds by hand (tabs.auto-collapse off, no
    // filter, no drag folding the groups).
    [[nodiscard]] QRect foldRect(const protocol::TabLayout& tab, const QRect& row) const;

    // Whether a position is on one of the row's buttons (close, fold).
    [[nodiscard]] bool onRowButton(protocol::TabId tab, QPoint position) const;

    // How many subtabs the tab's row stands for besides the tab itself: those
    // of a collapsed group, 0 for every other row.
    [[nodiscard]] int foldedSubtabs(const protocol::TabLayout& tab) const;

    // What a row shows of agents and bells: the tab's own, and for a
    // collapsed group those of its folded subtabs too.
    [[nodiscard]] protocol::PaneId rowUrgentPane(const protocol::TabLayout& tab) const;
    [[nodiscard]] bool rowHasBell(const protocol::TabLayout& tab) const;

    // Where a click on a collapsed group's row (`tab` heads the group) goes:
    // the tab of the group whose agent is waiting or done (the state the
    // row shows), else one with an unread bell, else groupTarget.
    [[nodiscard]] protocol::TabId foldedRowTarget(const protocol::TabLayout& tab) const;

    // `tabs` plus the folded subtabs of the collapsed groups among them:
    // what closing a selection of those rows closes.
    [[nodiscard]] std::vector<protocol::TabId> withFolded(const std::vector<protocol::TabId>& tabs) const;

    // The rows the dragged tab can drop among: [first, last] slots, those of
    // its siblings.
    [[nodiscard]] std::pair<int, int> dragRange() const;

    // Ends a drag (finished or abandoned): the subtabs it folded show again.
    void endDrag();

    // The sticky bells changed: a ">bell" filter follows them.
    void bellsChanged();
    [[nodiscard]] bool matchesFilter(const protocol::TabLayout& tab, const QStringList& words) const;

    // Shift+click: the visible tabs from the anchor to `tab`. Ctrl+click:
    // adds or removes `tab` (a fresh selection starts with the active tab).
    void selectRange(protocol::TabId tab);
    void toggleSelected(protocol::TabId tab);

    // With two or more tabs selected the list takes the keyboard focus, so
    // Delete closes them and Escape clears them (instead of reaching the
    // shell).
    void focusForSelection();

    // "x" or the menu's close: the whole selection when `tab` is in one of
    // two or more tabs, else just `tab`.
    void requestClose(protocol::TabId tab);
    [[nodiscard]] bool inMultiSelection(protocol::TabId tab) const;

    // What a menu command on `tab` applies to: the whole selection when the
    // tab is in one (like Close), else the tab alone.
    [[nodiscard]] std::vector<protocol::TabId> targetsOf(protocol::TabId tab) const;

    protocol::Layout m_layout;
    std::map<protocol::PaneId, PaneInfo> m_panes;

    // The filter, the tabs it keeps, and the indexes (into m_layout.tabs) of
    // the tabs with a row (buildRows).
    QString m_filter;
    std::vector<protocol::TabId> m_matching;
    std::vector<std::size_t> m_visible;

    // The tab used last in each group (by the tab heading it): where a click
    // on the collapsed group's row goes.
    std::map<protocol::TabId, protocol::TabId> m_lastInGroup;

    // A tab that isn't a subtab is being dragged: every group is collapsed
    // meanwhile, so the rows are exactly the tabs it moves among.
    bool m_foldAll = false;

    // The tab heading the active tab's group (0: no active tab).
    protocol::TabId m_activeGroup = 0;

    // tabs.auto-collapse as the rows were last built for it (settingsChanged).
    bool m_autoCollapse = false;

    // The active tab, once the filter has shown it: it keeps its row when it
    // stops matching, until another tab is active or the filter changes
    // (0: the active tab is hidden, or there is none).
    protocol::TabId m_kept = 0;

    // The row the filter field's arrows are on (0: none).
    protocol::TabId m_highlighted = 0;

    // Selected tabs, and the tab Shift+click ranges start from (0: the
    // active tab).
    std::set<protocol::TabId> m_selected;
    protocol::TabId m_anchor = 0;

    // Where a pane dragged from the terminal area would drop (setPaneDrop).
    PaneDrop m_paneDrop;

    int m_scroll = 0;

    // canScrollUp and canScrollDown as last reported (reportScrollEnds); none
    // before the first report, which a listener may have missed the state of.
    std::optional<std::pair<bool, bool>> m_reportedEnds;

    // The row under the pointer (0: none).
    protocol::TabId m_hovered = 0;
    bool m_hoveringClose = false;
    bool m_hoveringFold = false;
    QVariantAnimation* m_hoverAnimation;
    qreal m_hoverValue = 0;

    // Bell flashes in progress: tab -> time since the bell; and inactive tabs
    // holding a sticky bell indicator until opened.
    std::map<protocol::TabId, QElapsedTimer> m_flashes;
    std::set<protocol::TabId> m_bells;
    QTimer* m_animationTimer;

    // Scroll indicator: opacity, and a timer that starts its fade out.
    QVariantAnimation* m_indicator;
    QTimer* m_indicatorHold;
    bool m_hoveringList = false;

    // The pointer is on the indicator's strip; and, while its thumb is
    // dragged, how far below the thumb's top it was taken.
    bool m_hoveringIndicator = false;
    std::optional<qreal> m_indicatorGrab;

    // A left press that may become a click or a drag.
    std::optional<protocol::TabId> m_pressedTab;
    QPoint m_pressPosition;
    bool m_dragging = false;
    int m_dragY = 0;

    // Inline rename.
    QLineEdit* m_editor;
    protocol::TabId m_renaming = 0;

    PopupMenu* m_menu;

    // Agent state animations: frame timer, their clock (or a frozen time),
    // and the window whose expose events start and stop them.
    QTimer* m_stateTimer;
    QElapsedTimer m_stateClock;
    std::optional<qint64> m_frozenMs;
    QPointer<QWindow> m_watchedWindow;
};

// A directory as the sidebar, title bar and pane headers show it:
// config::shortenHome with interface.shorten-home on, else the full path. The home
// directory itself always stays in full, since a lone "~" is a speck in
// the small UI fonts.
QString displayDirectory(const QString& path);

} // namespace matute::client
