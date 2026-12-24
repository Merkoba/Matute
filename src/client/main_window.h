// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/daemon_client.h"
#include "client/key_bindings.h"
#include "client/tab_list.h"
#include "client/terminal_area.h"
#include "client/theme.h"
#include "config/combo.h"
#include "protocol/layout.h"

#include <QPointer>
#include <QWidget>

#include <chrono>
#include <functional>
#include <map>
#include <vector>

class QTimer;

namespace matute::client {

class AppHeader;
class Notifier;

class ComboRunner;
class CommandPalette;
class Overlay;
class PopupMenu;
class SettingsBanner;
class TabPeek;
class SettingsStore;
class ButtonsWindow;
class KeyBindingsWindow;
class LayoutsWindow;
class SettingsWindow;
class Sidebar;
class Splitter;
class TabList;
class TitleBar;
class WindowFrame;
class ModifierTaps;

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

    // The open dialog, if any (tests, screenshots).
    [[nodiscard]] Overlay* overlay() const;

    // A "Cancel | <action>" confirmation (destructive action; the action is focused, so Enter confirms).
    Overlay* createConfirmation(
        const QString& title,
        const QString& message,
        const QString& action,
        std::function<void()> run,
        std::function<void()> cancelled = {}
    );

    // The card asked before closing a tab that has subtabs (closeTab): what
    // the tab alone and the whole group hold (`own`, `group`: "2 panes ·
    // running: vim"), with Close This, Close Subtabs and Close Group. Not
    // shown yet.
    Overlay* createGroupCloseDialog(
        const QString& name,
        qint64 subtabs,
        const QString& own,
        const QString& group,
        std::function<void()> closeOne,
        std::function<void()> closeSubtabs,
        std::function<void()> closeGroup
    );

    // The card for a connection problem (disconnected, taken over,
    // incompatible daemon) with the client's detail text; nullptr for the
    // other states. Not shown yet.
    Overlay* createConnectionCard(DaemonClient::State state, const QString& detail);

    // Shows an overlay over the window (one at a time; resize grips stay on
    // top) and focuses the terminal again when it closes.
    void showOverlay(Overlay* overlay, bool animate = true);
    ~MainWindow() override;

    // Starts connecting to the daemon.
    void start();

    // Screenshots only: shows a layout as if attached, without a daemon.
    void preview(const protocol::Layout& layout, const QList<QJsonObject>& panes);

    // Runs an app action (from a key binding, a button or a menu).
    void runAction(Action action);

    // Opens the main menu below the sidebar header, or at the window's
    // top-left corner while the sidebar is hidden.
    void openMainMenu(bool animate = true);

    // Opens the context menu for a terminal pane at globalPosition.
    void openPaneContextMenu(protocol::PaneId pane, QPoint globalPosition, bool animate = true);

    // Opens the menu of a split divider (the one before child `index` of
    // split `node` of the active tab) at globalPosition: Reset, Reset All
    // and three places for it (Left/Top, Half, Right/Bottom). Shown in the
    // pane menu's popup.
    void openDividerMenu(protocol::NodeId node, int index, QPoint globalPosition, bool animate = true);

    // The New Tab button: a single-pane tab, or with layouts configured a
    // picker below the button (Single Pane first, then the layouts by last
    // use, the last choice highlighted).
    void openNewTab(bool animate = true);

    // A new tab built from a configured layout (tab.create with a template),
    // remembered as the last choice.
    void newTabWithLayout(const config::LayoutDefinition& layout);

    void showAbout();

    // The Web Access card (web_access.h): turns the web client on and off,
    // puts it on the tailnet, and shows how to open it on a phone (a QR code
    // once it is there). Looks the address up first, so the card appears a
    // moment later. problem: what Tailscale answered when it was just asked
    // for something and refused. animate = false when it takes the place of
    // the card that was open.
    void showWebAccess(const QString& problem = {}, bool animate = true);

    // The card's Turn Off: web.enabled = false (which stops the page through
    // the daemon), then takes the page off the tailnet.
    void turnWebAccessOff();

    // The card's Put on Tailscale: `tailscale serve --bg PORT`.
    void putWebAccessOnTailnet();

    // The command palette (Action::CommandPalette, main menu): every action,
    // tab and layout in one list to type into. Again while open: closes it.
    void openCommandPalette();

    // The open palette, if any (tests, screenshots).
    [[nodiscard]] CommandPalette* commandPalette() const;

    // The Keyboard Shortcuts card (Action::Shortcuts: palette or its key).
    void showShortcuts(bool animate = true);

    // The settings window (one; raised if open), at a 1-based line of the
    // user's file if given.
    void openSettings(int line = 0, int column = 1);

    // The Layouts window (one; raised if open): tab layouts added, edited
    // and removed without writing them by hand (main menu, Action::Layouts
    // or the New Tab picker's "Edit Layouts…").
    void openLayouts();

    // The Buttons window (main menu, command palette): the user's own title
    // bar buttons (interface.buttons) without writing them by hand.
    void openButtons();
    [[nodiscard]] ButtonsWindow* buttonsWindow() const;

    // What a click on the user's button at `index` of interface.buttons
    // does: its action, a new tab with its layout, or its command typed
    // into the focused pane. middle: a middle click, which runs the button's
    // middle command instead and does nothing on a button without one.
    void runCustomButton(int index, bool middle = false);

    // The Key Bindings window (main menu, command palette, the Keyboard
    // Shortcuts card): [keybindings] without writing it by hand.
    void openKeyBindings();
    [[nodiscard]] KeyBindingsWindow* keyBindingsWindow() const;

    // What the custom shortcut at `index` of [keybindings] custom runs: a
    // new tab with its layout, or its command typed into the focused pane.
    void runCustomShortcut(int index);

    // Shows the settings' interface.buttons (theme::settings()) in both
    // sets of action buttons.
    void updateCustomButtons();

    // The command palette's "Save Tab as Layout…": the Layouts window with a
    // new, unsaved layout that opens a tab like the active one (its splits
    // and sizes, name, color, icon and directories; no commands). A message
    // instead when the tab is more than a layout holds.
    void saveTabAsLayout();

    // Sets background.animation in the user's file (the sidebar switcher):
    // the value is replaced in place or added, saved, and applied like any
    // other change. A file with errors refuses the save (the banner says why).
    void setBackgroundAnimation(const QString& animation);

    // Action::NextBackground: the preset after the current one, like the
    // switcher's arrow; with "random", another pick.
    void nextBackground();

    // The color theme menu (main menu or Action::ColorTheme): the default
    // theme, then a submenu per group of built-in colors.theme values, the
    // current one checked and highlighted, opened where the main menu
    // opens. The highlighted theme is previewed in the terminals
    // (previewColorTheme); with none highlighted the saved colors show.
    void openColorThemeMenu(bool animate = true);

    // Sets colors.theme in the user's file, like setBackgroundAnimation. When
    // nothing gets saved (the same theme, or a file that refuses the save),
    // a preview goes back to the saved colors.
    void setColorTheme(const QString& name);

    // Shows a color theme in the terminals without saving it: the saved
    // settings with the theme under the file's own [colors] keys. An empty
    // name goes back to the saved settings.
    void previewColorTheme(const QString& name);

    [[nodiscard]] SettingsWindow* settingsWindow() const;
    [[nodiscard]] LayoutsWindow* layoutsWindow() const;
    [[nodiscard]] SettingsStore& settingsStore() const { return *m_settings; }
    [[nodiscard]] SettingsBanner& settingsBanner() const { return *m_settingsBanner; }

    // "Quit and Kill All Sessions…": asks, then daemon.shutdown
    // {kill_sessions} and closes the window.
    void confirmQuitAll();

    void setSidebarVisible(bool visible);
    [[nodiscard]] bool sidebarVisible() const;

    [[nodiscard]] DaemonClient& daemon() const { return *m_daemon; }
    [[nodiscard]] TerminalArea& terminalArea() const { return *m_area; }
    [[nodiscard]] Sidebar& sidebar() const { return *m_sidebar; }
    [[nodiscard]] TitleBar& titleBar() const { return *m_titleBar; }
    [[nodiscard]] TabList& tabList() const { return *m_tabs; }
    [[nodiscard]] TabPeek& tabPeek() const { return *m_peek; }
    [[nodiscard]] PopupMenu& mainMenu() const { return *m_menu; }
    [[nodiscard]] PopupMenu& paneMenu() const { return *m_paneMenu; }
    [[nodiscard]] const protocol::Layout& currentLayout() const { return m_layout; }

    // How long a tab must stay active to count as visited (Action::GoBack):
    // tabs passed through quicker than this keep their place in the order.
    static constexpr std::chrono::milliseconds kTabVisitDelay{1000};

    // The tabs by last visit, most recent first.
    [[nodiscard]] const std::vector<protocol::TabId>& recentTabs() const { return m_recentTabs; }
    [[nodiscard]] const std::map<protocol::PaneId, PaneInfo>& paneInfo() const { return m_panes; }

    // Replaces the desktop notifier (tests use a fake); takes ownership.
    void setNotifier(Notifier* notifier);
    [[nodiscard]] Notifier& notifier() const { return *m_notifier; }

    // Whether the user can see a pane now: the window is active and the
    // pane's tab is the active one.
    [[nodiscard]] bool paneVisible(protocol::PaneId pane) const;

protected:
    void closeEvent(QCloseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void restoreSettings();
    void saveSettings() const;

    // New user settings (config.toml): theme tokens, every terminal, and the
    // daemon's part (session.configure).
    void applyUserSettings(const config::Settings& settings);

    // Shows or hides the banner for the settings file's state.
    void updateSettingsBanner();

    // Text shown instead of the terminals; empty while attached.
    [[nodiscard]] QString statusText() const;

    void applyLayout(const protocol::Layout& layout);
    void onStateChanged();

    // Shows the connection card for the current state (replacing another
    // kind), or closes it once attached. It stays up while retrying.
    void updateConnectionCard();

    // "Restart Daemon…" on the incompatible card: asks, then restarts.
    void confirmRestartDaemon();

    // Window title (and the title bar's) from the focused pane's title
    // (OSC 0/2 or its program).
    void updateTitle();

    // Title bar shown with interface.titlebar unless fullscreen; the
    // sidebar header carries the menu when the setting is off.
    void updateTitleBar();

    // Runs an action as the palette and the buttons do: the focused pane's
    // view takes it first (Copy, Find and the like are its own).
    void runActionInFocus(Action action);

    // Runs one command of a button or custom shortcut: its action, a new
    // tab with its layout, its command typed into the focused pane, or its
    // combo (step by step: ComboRunner).
    void runButtonCommand(const config::ButtonCommand& command);

    // Runs one step of a combo (not a Wait).
    void runComboStep(const config::ComboStep& step);

    // The visible main menu button (title bar or sidebar), or null.
    [[nodiscard]] AppHeader* menuButton() const;

    // The visible New Tab button (title bar or sidebar; the layout picker
    // opens below it), or null.
    [[nodiscard]] QWidget* newTabButton() const;

    // Focuses the nearest pane in a direction (Action::FocusLeft/Right/Up/Down).
    void moveFocus(TerminalArea::Direction direction);

    // Moves to the previous (-1) or next (+1) tab, wrapping around: through
    // the sidebar's rows (TabList::rowStepTarget), so the subtabs that show
    // are stops and a collapsed group is one, landing where it was used
    // last. While the sidebar filters, through the tabs it shows instead
    // (nothing when no other tab is shown).
    void cycleTab(int step);

    // Moves to the previous (-1) or next (+1) tab of the active tab's group
    // (the tab and its subtabs), wrapping around. Tabs hidden by the sidebar
    // filter are skipped.
    void cycleSubtab(int step);

    // Action::ToggleGroup: folds or unfolds the active tab's group in the
    // sidebar (tab.set_collapsed).
    void toggleGroup();

    // Action::CloseAllSubtabs: the subtabs of every group, after one
    // confirmation that is always shown (see closeTabs); the row of the active tab flashes when
    // there are none.
    void closeAllSubtabs();

    // Action::NewSubtab, the tab menu's New Subtab: a subtab in `tab`'s
    // group, in the directory of `tab`'s focused pane.
    void newSubtab(protocol::TabId tab);

    // Action::GoBack: first to a pane asking for attention (attentionTarget),
    // each one once; then activates the tab after the active one in m_recentTabs
    // (wrapping). The order only changes once a tab has stayed active for
    // kTabVisitDelay, so repeating it quickly walks further back. Tabs hidden
    // by the sidebar filter are skipped (nothing when no other tab is shown).
    void goBack();

    // The tab goBack would activate; 0 when there is nowhere to go.
    [[nodiscard]] protocol::TabId goBackTarget() const;

    // The pane Go Back goes to before it walks the visit order: one whose
    // agent needs input (the longest-waiting first), else one that is done,
    // that Go Back has not gone to yet since it got that way. Never the pane
    // being looked at. With tabs.sticky-filter on, only panes of the tabs the
    // filter shows. 0 when no pane asks for attention.
    [[nodiscard]] protocol::PaneId attentionTarget() const;

    // A pane dragged by its header with the pointer at a global position:
    // marks where it would land (half of another pane or its place, a tab's
    // row in the sidebar, or the empty space below the rows for a tab of its
    // own) and returns the pane.move params of that drop; empty, with every
    // mark cleared, where a drop does nothing.
    QJsonObject markPaneDrop(protocol::PaneId pane, QPoint globalPosition);

    // Clears the marks of markPaneDrop.
    void clearPaneDrop();

    // Enables the Go Back buttons while there is somewhere to go and marks
    // them while that is a pane asking for attention.
    void updateGoBackButtons();

    // Keeps m_recentTabs in step with a new layout: closed tabs leave, new
    // ones join at the end, and a changed active tab (re)starts m_visitTimer.
    void trackRecentTabs(protocol::TabId previousActive);

    // GoToTab1..8: activates the tab at that 1-based position among the tabs
    // that aren't subtabs (where its group was used last); 0 (GoToLastTab)
    // the last one. Nothing when there is no such tab.
    void goToTab(int number);

    // Moves the active tab one place up (-1) or down (+1) among its siblings
    // (no wrapping): a subtab within its group, any other tab, with its
    // subtabs, among the tabs that aren't subtabs.
    void moveActiveTab(int step);

    // Action::RenameTab: the active tab's inline name editor in the sidebar. A
    // filter hiding the tab is cleared; a hidden sidebar shows for the edit
    // and hides again when it ends.
    void renameActiveTab();

    // Changes the session font zoom by `step` points (0: back to font.size)
    // and re-renders the terminals.
    void zoomFont(int step);

    // Writes one setting to the user's file with its value from settings
    // (replaced in place or added), saved and applied like any other change.
    // what names the caller in the log when the file refuses it (false).
    bool writeSetting(QStringView table, QStringView key, const config::Settings& settings, QStringView what);

    // Sends the daemon what it needs from the settings in effect
    // (session.configure). previous is the terminal theme it had: when the
    // colors changed, the views also fetch their scrollback again.
    void configureSession(const protocol::TerminalTheme& previous);

    // Opens m_menu (already filled) where the main menu opens: below the
    // menu button, or at the window's top-left corner.
    void popupAtMenuButton(bool animate);

    // Makes a tab active (or, if it is already, focuses its terminal).
    void activateTab(protocol::TabId tab);

    // Closing a tab asks first (tab.close_info lists what dies), except with
    // `askWhenIdle` false (middle-click, or tabs.confirm-close off) when
    // nothing but shells run in it. A tab with subtabs always asks, and
    // what to close: see closeTabWithSubtabs.
    void closeTab(protocol::TabId tab, bool askWhenIdle);

    // The subtabs of a tab, in order (none for a subtab or a tab without any).
    [[nodiscard]] std::vector<protocol::TabId> subtabsOf(protocol::TabId tab) const;

    // Closing a tab that has subtabs: one card, whatever the settings and
    // however idle the tabs, that offers the tab alone (Close This: its
    // first subtab then heads the group), its subtabs only (Close Subtabs)
    // or the whole group (Close Group), with what runs in each.
    void closeTabWithSubtabs(protocol::TabId tab, const std::vector<protocol::TabId>& subtabs);

    // Closes several tabs after one confirmation that counts them and lists
    // what runs in all of them (the sidebar's multi-selection); with
    // `askWhenIdle` false, at once when nothing but shells run in them and
    // none of them has subtabs.
    void closeTabs(const std::vector<protocol::TabId>& tabs, bool askWhenIdle);

    // Ctrl+Shift+W: the tab's last pane closes the tab (like its x button:
    // asks if something runs, or always with tabs.confirm-close); another
    // pane asks only if a program other than the shell runs in it.
    void closePane(protocol::PaneId pane);

    // Splits pane side by side (right) or stacked; `before` puts the new pane
    // left of / above it instead of right / below.
    void splitPane(protocol::PaneId pane, bool right, bool before = false);

    // The tab holding a pane (0 if none).
    [[nodiscard]] protocol::TabId tabOf(protocol::PaneId pane) const;
    [[nodiscard]] const protocol::TabLayout* findTab(protocol::TabId tab) const;

    // pane.meta (or an attach result entry) -> m_panes and the tab list.
    // live: a change that just happened (notifies), not attach-time state.
    void storePaneMeta(const QJsonObject& meta, bool live = false);

    // Desktop notification policy (docs/architecture.md §4.5): a pane that
    // enters needs_input or done while the user can't see it notifies; one
    // that leaves those states withdraws its notification.
    void notifyAgentChange(protocol::PaneId pane, protocol::AgentState previous);

    // OSC 9/777 from a pane with no agent reporting, under the same visibility rule.
    void notifyFromPane(protocol::PaneId pane, const QString& title, const QString& body, bool fromAgent);

    // Withdraws notifications of panes that are visible now or gone.
    void withdrawSeenNotifications();

    // The pane is in front of the user: the active tab's focused pane, in
    // an active window that is attached (never in a preview).
    [[nodiscard]] bool paneInFront(protocol::PaneId pane) const;

    // An agent done in the pane in front of the user has been seen: the
    // daemon is told (pane.acknowledge). For a done state found there by
    // coming back to the window, a layout or an attach; one that arrives
    // while the user is on the pane is taken as seen in storePaneMeta.
    void acknowledgeSeenAgent();

    // A notification was clicked: raise the window (xdg-activation token)
    // and select the pane and its tab.
    void onNotificationActivated(protocol::PaneId pane, const QString& token);

    // The tab name shown for a pane's tab ("Terminal" if unnamed).
    [[nodiscard]] QString tabNameOf(protocol::PaneId pane) const;

    // Pushes m_panes to the tab list and the attention lines.
    void paneInfoChanged();

    // Stores the active tab's background (its own, its parent's or a
    // [tabs.backgrounds] match) as theme::tabBackground(); true if that
    // changed.
    bool storeTabBackground();

    DaemonClient* m_daemon;
    TitleBar* m_titleBar;
    Splitter* m_splitter;
    Sidebar* m_sidebar;
    TabList* m_tabs;
    TerminalArea* m_area;
    WindowFrame* m_frame;

    // Double-tapped modifiers ("ctrl ctrl" in [keybindings]).
    ModifierTaps* m_taps;

    PopupMenu* m_menu;

    // m_menu is showing the color themes (openColorThemeMenu): its
    // highlight previews them.
    bool m_colorThemeMenu = false;
    PopupMenu* m_paneMenu;
    SettingsStore* m_settings;
    SettingsBanner* m_settingsBanner;

    // Created once the area gets screen updates (it must get them first).
    TabPeek* m_peek = nullptr;
    QPointer<SettingsWindow> m_settingsWindow;
    QPointer<LayoutsWindow> m_layoutsWindow;
    QPointer<ButtonsWindow> m_buttonsWindow;
    QPointer<KeyBindingsWindow> m_keyBindingsWindow;

    // A settings file was applied at least once (errors keep "previous"
    // settings rather than the defaults).
    bool m_settingsApplied = false;

    Notifier* m_notifier = nullptr;
    protocol::Layout m_layout;

    // Every tab by last visit, most recent first (Action::GoBack). A tab
    // counts as visited when m_visitTimer fires with it still active.
    std::vector<protocol::TabId> m_recentTabs;
    QTimer* m_visitTimer;
    ComboRunner* m_combos;

    // Panes in needs_input or done, numbered in the order they got there
    // (attentionTarget: the lowest number waited longest), and those Go Back
    // already went to in their current state.
    std::map<protocol::PaneId, std::uint64_t> m_attentionSince;
    std::set<protocol::PaneId> m_attentionOffered;
    std::uint64_t m_attentionCount = 0;

    // Latest title and directory of every pane (pane.meta, attach result).
    std::map<protocol::PaneId, PaneInfo> m_panes;

    // Sidebar width to restore when it is shown again.
    int m_sidebarWidth = theme::kSidebarWidth;

    // The sidebar was shown only for a keyboard rename (renameActiveTab).
    bool m_hideSidebarAfterRename = false;

    // preview() was called: no connection states are shown.
    bool m_preview = false;

    // The open connection card and the state it describes.
    QPointer<Overlay> m_connectionCard;
    DaemonClient::State m_connectionCardState = DaemonClient::State::Attached;

    // Attached at least once (a lost daemon is "disconnected", not "can't start").
    bool m_wasAttached = false;

    // The pid of the daemon the shown layout came from (0: unknown).
    pid_t m_layoutDaemon = 0;
};

} // namespace matute::client
