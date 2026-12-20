// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QJsonObject>
#include <QLatin1StringView>
#include <QString>

#include <array>
#include <cstdint>
#include <optional>

namespace matute::protocol {

// Bump for any incompatible protocol change (docs/protocol.md §7).
// 1: milestone 1 (no screen updates). 2: screen.update, input, read_rows,
// binary frames (milestone 2 changed what attach means but kept 1, so an old
// daemon attached and never sent a screen). 3: tab.create layouts.
// 4: history_dropped in screen updates (a field in the binary header).
inline constexpr int kProtocolVersion = 5;

// The desktop session's variables, which a GUI sends with session.attach
// ("environment"). New panes take them from the GUI that attached last
// instead of the daemon's own environment: the daemon outlives the GUI and
// may outlive the compositor too, whose display may have a new name by now.
inline constexpr std::array kSessionEnvironment = {
    QLatin1StringView("WAYLAND_DISPLAY"),
    QLatin1StringView("DISPLAY"),
    QLatin1StringView("XAUTHORITY"),
    QLatin1StringView("DBUS_SESSION_BUS_ADDRESS"),
    QLatin1StringView("SSH_AUTH_SOCK"),
    QLatin1StringView("XDG_SESSION_ID"),
    QLatin1StringView("XDG_SESSION_TYPE"),
    QLatin1StringView("XDG_SESSION_DESKTOP"),
    QLatin1StringView("XDG_CURRENT_DESKTOP"),
    QLatin1StringView("DESKTOP_SESSION"),
};

using PaneId = std::uint64_t;
using TabId = std::uint64_t;
using NodeId = std::uint64_t;

// Method and notification names. docs/protocol.md §5 documents each one.
namespace method {

// Handshake and session (any client → daemon)
inline constexpr QLatin1StringView kHello{"hello"};
inline constexpr QLatin1StringView kSessionAttach{"session.attach"};
inline constexpr QLatin1StringView kSessionConfigure{"session.configure"};
inline constexpr QLatin1StringView kSessionWatch{"session.watch"};
inline constexpr QLatin1StringView kSessionList{"session.list"};
inline constexpr QLatin1StringView kDaemonShutdown{"daemon.shutdown"};

// Layout (gui → daemon)
inline constexpr QLatin1StringView kTabCreate{"tab.create"};
inline constexpr QLatin1StringView kTabClose{"tab.close"};
inline constexpr QLatin1StringView kTabCloseInfo{"tab.close_info"};
inline constexpr QLatin1StringView kTabRename{"tab.rename"};
inline constexpr QLatin1StringView kTabSetColor{"tab.set_color"};
inline constexpr QLatin1StringView kTabSetIcon{"tab.set_icon"};
inline constexpr QLatin1StringView kTabSetBackground{"tab.set_background"};
inline constexpr QLatin1StringView kTabMove{"tab.move"};
inline constexpr QLatin1StringView kTabSetParent{"tab.set_parent"};
inline constexpr QLatin1StringView kTabSetCollapsed{"tab.set_collapsed"};
inline constexpr QLatin1StringView kTabPromote{"tab.promote"};
inline constexpr QLatin1StringView kTabActivate{"tab.activate"};
inline constexpr QLatin1StringView kPaneSplit{"pane.split"};
inline constexpr QLatin1StringView kPaneClose{"pane.close"};
inline constexpr QLatin1StringView kPaneMove{"pane.move"};
inline constexpr QLatin1StringView kPaneFocus{"pane.focus"};
inline constexpr QLatin1StringView kPaneAcknowledge{"pane.acknowledge"};
inline constexpr QLatin1StringView kPaneInfo{"pane.info"};
inline constexpr QLatin1StringView kSplitSetRatios{"split.set_ratios"};

// Pane I/O (gui → daemon)
inline constexpr QLatin1StringView kPaneResize{"pane.resize"};
inline constexpr QLatin1StringView kPaneInputKey{"pane.input.key"};
inline constexpr QLatin1StringView kPaneInputText{"pane.input.text"};
inline constexpr QLatin1StringView kPaneInputPaste{"pane.input.paste"};
inline constexpr QLatin1StringView kPaneInputMouse{"pane.input.mouse"};
inline constexpr QLatin1StringView kPaneInputFocus{"pane.input.focus"};
inline constexpr QLatin1StringView kPaneReadRows{"pane.read_rows"};
inline constexpr QLatin1StringView kPaneSelectionText{"pane.selection_text"};
inline constexpr QLatin1StringView kPaneSearch{"pane.search"};
inline constexpr QLatin1StringView kPaneHyperlink{"pane.hyperlink"};
inline constexpr QLatin1StringView kPanePromptRow{"pane.prompt_row"};
inline constexpr QLatin1StringView kPaneCommandText{"pane.command_text"};

// matutectl → daemon
inline constexpr QLatin1StringView kPaneDump{"pane.dump"};
inline constexpr QLatin1StringView kPaneSendText{"pane.send_text"};
inline constexpr QLatin1StringView kAgentNotify{"agent.notify"};

// Notifications, daemon → attached gui
inline constexpr QLatin1StringView kLayoutChanged{"layout.changed"};
inline constexpr QLatin1StringView kScreenUpdate{"screen.update"};
inline constexpr QLatin1StringView kPaneMeta{"pane.meta"};
inline constexpr QLatin1StringView kPaneBell{"pane.bell"};
inline constexpr QLatin1StringView kPaneNotification{"pane.notification"};
inline constexpr QLatin1StringView kPaneClipboard{"pane.clipboard"};
inline constexpr QLatin1StringView kSessionDetached{"session.detached"};

} // namespace method

// Agent status of a pane (docs/protocol.md §6).
enum class AgentState {
    None,
    Idle,
    Working,
    NeedsInput,
    Done,
};

// agent.notify limits (UTF-16 code units); longer params are rejected.
inline constexpr qsizetype kMaxAgentName = 64;
inline constexpr qsizetype kMaxAgentMessage = 4096;

QString agentStateName(AgentState state);
std::optional<AgentState> agentStateFromString(QStringView text);

// Higher is more urgent: needs_input > done > working > idle > none.
int urgency(AgentState state);

// Where a pane's shell reports it is when that is another machine (OSC 7
// with a remote host, e.g. inside ssh).
struct RemoteLocation {
    QString host;
    QString cwd;

    friend bool operator==(const RemoteLocation&, const RemoteLocation&) = default;
};

// Metadata the GUI shows for a pane (pane.meta notification, session.attach,
// session.list).
struct PaneMeta {
    PaneId pane = 0;
    QString title;
    QString cwd;

    // Set only when OSC 7 names another host; cwd stays the local directory
    // (new tabs and splits start there).
    std::optional<RemoteLocation> remote;

    // The foreground program when it isn't the pane's shell ("nvim", "ssh",
    // or an exec pane's command); empty at the shell prompt.
    QString program;

    AgentState agentState = AgentState::None;
    QString agentName;
    QString agentMessage;

    [[nodiscard]] QJsonObject toJson() const;
    friend bool operator==(const PaneMeta&, const PaneMeta&) = default;
};

} // namespace matute::protocol
