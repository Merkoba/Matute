// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "daemon/pane.h"
#include "daemon/session_store.h"
#include "protocol/layout.h"
#include "protocol/rpc.h"
#include "protocol/screen.h"

#include <QObject>
#include <QString>

class QTimer;

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace matute::daemon {

// The session model: tabs → split tree → panes (one implicit session in v1).
// Owns every Pane. All layout changes go through here and emit
// layoutChanged(), so the attached client always mirrors this state.
class Session : public QObject {
    Q_OBJECT

public:
    // A program can change its title, directory or status as fast as it
    // prints (a title set in a loop). The first change is passed on at once
    // (paneMetaChanged, and layoutChanged for a tab named after the pane);
    // after it, the panes that changed again are passed on at most once per
    // this interval.
    static constexpr int kMetaIntervalMs = 50;

    explicit Session(QString socketPath, QObject* parent = nullptr);
    ~Session() override;

    struct NewTab {
        protocol::TabId tab = 0;
        protocol::PaneId pane = 0;
    };

    // What a new tab is made of besides its place: the panes (none: one
    // shell), and its custom name, color and icon (see createTab).
    struct TabSpec {
        std::optional<protocol::LayoutTemplate> layout;
        QString name;
        QString color;
        QString icon;
        // The tab's directory (absolute; empty: from a pane, see createTab).
        QString cwd;
    };

    // New tab (appended, made active) with one shell, or with the panes of
    // `layout` when given (its focused pane, else the first, gets focus). The
    // tab's directory is `directory` when given, else that of cwdFromPane,
    // else the active tab's focused pane, else $HOME; layout panes start
    // there unless they name their own, and also when theirs is gone.
    // A non-empty `name` becomes the tab's custom name, a `color` (one of
    // protocol::kTabColors, else ignored) its color and an `icon`
    // (protocol::isTabIcon, else ignored) its icon. If a pane fails to
    // start, the ones already started are closed and nothing is added.
    // With `parent` the tab is a subtab of that tab (of its parent, if that
    // one is a subtab itself), placed after the group's last one. `subtabs`
    // are opened with it, in their own cwd or the same directory, as subtabs of the new tab
    // (of `parent`'s group, when the tab is a subtab itself); the new tab
    // stays the active one, and if any of them fails to start none of the
    // tabs is added.
    std::expected<NewTab, protocol::RpcError> createTab(
        std::optional<protocol::PaneId> cwdFromPane,
        const QString& directory = {},
        const protocol::LayoutTemplate* layout = nullptr,
        const QString& name = {},
        const QString& color = {},
        const QString& icon = {},
        protocol::TabId parent = 0,
        std::span<const TabSpec> subtabs = {}
    );

    // Splits a pane; the new pane starts in the same directory and gets focus.
    // `before` puts it left of / above the pane instead of right / below.
    std::expected<protocol::PaneId, protocol::RpcError> splitPane(protocol::PaneId pane, protocol::Orientation orientation, bool before = false);

    // Kills a pane (SIGHUP to its process group) and removes it from the layout.
    std::expected<void, protocol::RpcError> closePane(protocol::PaneId pane);

    // Where movePane puts a pane relative to its target.
    enum class PanePlace {
        Left,
        Right,
        Up,
        Down,
        Swap,
    };

    // Moves a running pane next to `target`, which may be in another tab:
    // onto half of the target's space on that side, or (Swap) the two trade
    // places and sizes. The moved pane gets its tab's focus. A tab left
    // without panes goes away; the active tab stays the same unless it was
    // that one, in which case the pane's new tab becomes active. Nothing
    // happens when pane and target are the same.
    std::expected<void, protocol::RpcError> movePane(protocol::PaneId pane, protocol::PaneId target, PanePlace place);

    // Moves a pane into another tab, right of that tab's focused pane.
    std::expected<void, protocol::RpcError> movePaneToTab(protocol::PaneId pane, protocol::TabId tab);

    // Moves a pane into a new tab of its own, made active: placed after its
    // tab's group, or with `subtab` a subtab right after its tab. Returns the
    // tab; for a pane already alone, the tab it is in.
    std::expected<protocol::TabId, protocol::RpcError> movePaneToNewTab(protocol::PaneId pane, bool subtab = false);

    // Kills every pane in a tab and removes it. Its subtabs stay: the first
    // takes its place (see detachPane).
    std::expected<void, protocol::RpcError> closeTab(protocol::TabId tab);

    // Makes a tab a subtab of `parent` (of its parent, if that one is a
    // subtab itself), after the group's last one; a tab with subtabs brings
    // them along as subtabs of the same parent. With 0 a subtab becomes a
    // tab of its own, placed after the group it leaves.
    std::expected<void, protocol::RpcError> setTabParent(protocol::TabId tab, protocol::TabId parent);

    // Folds or unfolds the group `tab` is in (protocol::TabLayout::collapsed,
    // kept by the tab heading it). A group that gains a tab unfolds, so the
    // new one is in sight.
    std::expected<void, protocol::RpcError> setTabCollapsed(protocol::TabId tab, bool collapsed);

    // Makes a subtab the tab heading its group: the two trade places, and
    // the old head and the other subtabs become its subtabs. It keeps its
    // name, and takes the old head's color and icon where it has none of its
    // own, so the group looks the same. Nothing happens for a tab that isn't
    // a subtab.
    std::expected<void, protocol::RpcError> promoteTab(protocol::TabId tab);

    std::expected<void, protocol::RpcError> renameTab(protocol::TabId tab, const QString& name);

    // Sets a tab's color: one of protocol::kTabColors, or empty for automatic.
    std::expected<void, protocol::RpcError> setTabColor(protocol::TabId tab, const QString& color);

    // Sets a tab's icon: one character (protocol::isTabIcon), or empty for automatic.
    std::expected<void, protocol::RpcError> setTabIcon(protocol::TabId tab, const QString& icon);

    // Sets a tab's background: a name (protocol::isTabBackground), or empty
    // for the GUI's own.
    std::expected<void, protocol::RpcError> setTabBackground(protocol::TabId tab, const QString& background);

    // Moves a tab to `index` among its siblings (protocol::moveTabAmongSiblings).
    std::expected<void, protocol::RpcError> moveTab(protocol::TabId tab, std::size_t index);
    std::expected<void, protocol::RpcError> activateTab(protocol::TabId tab);

    // Sets the focused pane of its tab (and activates the tab). Focus arriving
    // from a different pane acknowledges a `done` agent state.
    std::expected<void, protocol::RpcError> focusPane(protocol::PaneId pane);

    // A client had the pane in front of the user (focused, in an active
    // window) while it was done: acknowledges a `done` agent state. The
    // client judges that by the layout it had when the state reached it, so
    // it isn't checked again against the focus here.
    std::expected<void, protocol::RpcError> acknowledgePane(protocol::PaneId pane) const;

    std::expected<void, protocol::RpcError> setRatios(protocol::NodeId node, const std::vector<double>& ratios);

    [[nodiscard]] protocol::Layout layout() const;
    [[nodiscard]] Pane* pane(protocol::PaneId id) const;
    [[nodiscard]] std::vector<Pane*> panes() const;
    [[nodiscard]] std::optional<protocol::TabId> tabOf(protocol::PaneId pane) const;
    [[nodiscard]] protocol::TabId activeTab() const { return m_activeTab; }

    // Panes of a tab in layout order (empty if the tab doesn't exist).
    [[nodiscard]] std::vector<protocol::PaneId> panesOfTab(protocol::TabId tab) const;

    // Called for every child reaped by waitpid().
    void handleChildExit(pid_t pid, int waitStatus);

    // Sends a signal to every pane's process group.
    void signalAll(int signalNumber) const;

    // Default terminal colors from the attached client, applied to every
    // pane now and to panes created later. False if it is the theme the
    // panes already have (nothing changes).
    bool setTheme(const protocol::TerminalTheme& theme);

    // The GUI's shell (empty: the login shell) and scrollback length, used
    // for panes created from now on.
    void setShell(const QString& shell) { m_shell = shell; }
    void setScrollbackLines(std::size_t lines) { m_scrollbackLines = lines; }

    // The attached GUI's desktop session variables, for panes created from now on.
    void setEnvironment(EnvironmentOverrides environment) { m_environment = std::move(environment); }

    // The cursor shape of panes whose program didn't pick one (cursor.shape),
    // for every pane now and later. False if nothing changes.
    bool setCursorStyle(protocol::CursorStyle style);

    [[nodiscard]] bool empty() const { return m_tabs.empty(); }

    // The tabs as the session file keeps them: names, split trees with
    // their ratios, each pane's directory, and what has focus.
    [[nodiscard]] SavedSession snapshot() const;

    // Opens saved tabs after the existing ones, with new shells in the saved
    // directories (exec panes run their command again). The saved active tab
    // becomes active if there were no tabs before. A tab that fails to start
    // is left out; returns how many were opened. With `history`, each new
    // pane first shows the text saved for it (SavedTab::history), marked as
    // restored.
    std::size_t restore(const SavedSession& saved, const HistoryLoader& history = {});

Q_SIGNALS:
    void layoutChanged();
    void paneMetaChanged(protocol::PaneId pane);
    void paneOutput(protocol::PaneId pane);
    void paneBell(protocol::PaneId pane);
    void paneNotification(protocol::PaneId pane, const QString& title, const QString& body);
    void paneClipboard(protocol::PaneId pane, bool primary, const QString& text);
    void paneRenderHold(protocol::PaneId pane, bool held);

    // A pane was destroyed (closed or its shell exited).
    void paneRemoved(protocol::PaneId pane);

    // A pane's process ended by itself (not closed by a client); sent before
    // the pane is removed.
    void paneExited(protocol::PaneId pane);

private:
    struct Tab {
        protocol::TabId id = 0;
        QString customName;

        // One of protocol::kTabColors, or empty (automatic).
        QString color;

        // One character (protocol::isTabIcon), or empty (automatic).
        QString icon;

        // protocol::isTabBackground, or empty (the GUI's own).
        QString background;
        protocol::LayoutNode root;
        protocol::PaneId focusedPane = 0;

        // The tab this one is a subtab of (0: none); see protocol::TabLayout.
        protocol::TabId parent = 0;

        // The group this tab heads is folded in the sidebar (setTabCollapsed).
        bool collapsed = false;
    };

    // A new pane: a shell, or `command` run in its place (a layout's exec
    // pane, which ends with the command, or with `hold` stays until Enter).
    // It starts in fallbackDirectory (empty: $HOME) if workingDirectory is gone.
    std::expected<Pane*, protocol::RpcError> spawnPane(
        const QString& workingDirectory,
        const QString& command = QString(),
        bool hold = false,
        const QString& fallbackDirectory = QString()
    );

    // Starts a template's panes depth-first and returns the matching tree
    // (fresh split ids). Started panes are appended to `spawned`; `focus` is
    // set to the pane flagged as focused.
    std::expected<protocol::LayoutNode, protocol::RpcError> buildTemplate(
        const protocol::LayoutTemplate& node,
        const QString& tabDirectory,
        std::vector<protocol::PaneId>& spawned,
        protocol::PaneId& focus
    );

    // Adds a tab built from `layout` (see createTab) whose panes start in
    // `directory` unless they name their own, and makes it active: the last
    // tab, or with `parent` (a tab that isn't a subtab) its last subtab.
    std::expected<NewTab, protocol::RpcError> addTab(
        const QString& directory,
        const protocol::LayoutTemplate& layout,
        const QString& name,
        const QString& color,
        const QString& icon,
        protocol::TabId parent = 0
    );

    // A saved pane or split for this part of a tab's tree.
    [[nodiscard]] protocol::LayoutTemplate snapshotNode(const protocol::LayoutNode& node, protocol::PaneId focusedPane) const;

    Tab* findTab(protocol::TabId id);
    [[nodiscard]] const Tab* findTab(protocol::TabId id) const;
    Tab* findTabOfPane(protocol::PaneId pane);

    // Takes a pane out of its tab's tree, the pane itself staying alive: the
    // tab goes if it was the last pane (another becomes active if it was the
    // active one, one of its group if there is one), else the tab's focus
    // moves to a neighbour if the pane had it. The first subtab of a tab
    // that goes takes its place: it heads the group, with the name, color
    // and icon of the old one where it has none of its own. Invalidates Tab
    // pointers.
    void detachPane(protocol::PaneId pane);

    // After a move changed what the active tab focuses: tells the pane now
    // focused there, if it is another one than `previous`.
    void acknowledgeMovedFocus(protocol::PaneId previous);

    // Removes a pane from its tab (dropping the tab if it was the last pane)
    // and schedules its destruction.
    void removePane(protocol::PaneId pane);

    // Destroys a pane on the next event-loop turn: it may be removed from
    // inside one of its own signal emissions.
    void retire(std::unique_ptr<Pane> pane);

    // A pane's metadata changed: passed on now, or held back (kMetaIntervalMs).
    void onPaneMetaChanged(protocol::PaneId pane);

    // Passes on the changes held back since the last ones went out.
    void flushMeta();

    // True if the pane's title names its tab (focused in a tab without a
    // custom name).
    [[nodiscard]] bool namesTab(protocol::PaneId pane);

    QString m_socketPath;
    std::vector<Tab> m_tabs;
    std::map<protocol::PaneId, std::unique_ptr<Pane>> m_panes;
    std::vector<std::unique_ptr<Pane>> m_retired;
    protocol::TabId m_activeTab = 0;
    std::uint64_t m_nextId = 1;
    std::optional<protocol::TerminalTheme> m_theme;
    QString m_shell;
    EnvironmentOverrides m_environment;
    std::size_t m_scrollbackLines = VtTerminal::kDefaultScrollbackLines;
    protocol::CursorStyle m_cursorStyle = protocol::CursorStyle::Block;

    // Panes whose metadata changed while m_metaTimer ran.
    std::set<protocol::PaneId> m_metaPending;
    QTimer* m_metaTimer;
};

} // namespace matute::daemon
