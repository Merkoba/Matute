// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "daemon/vt_terminal.h"
#include "protocol/messages.h"

#include <QString>

namespace matute::daemon {

// Agent status of one pane and the rules that change it (docs/architecture.md
// §2.6, docs/protocol.md §6). Pure logic: every function returns true if the
// status changed.
struct AgentStatus {
    protocol::AgentState state = protocol::AgentState::None;
    QString agent;
    QString message;

    // A hook (matutectl notify) has registered this pane. While set, OSC 7501
    // reports are ignored and OSC 9/777 notifications are not shown.
    bool hooked = false;

    friend bool operator==(const AgentStatus&, const AgentStatus&) = default;
};

// A report from `matutectl notify`.
bool applyHookReport(AgentStatus& status, protocol::AgentState state, const QString& agent, const QString& message);

// The user typed or pasted into the pane: acknowledges `done`.
bool applyUserInput(AgentStatus& status);

// Focus moved to this pane from a different one: acknowledges `done`.
bool applyFocusArrived(AgentStatus& status);

// An OSC 7501 program status report (root record only). Drives the pane
// while no hook is registered; for a hooked pane only idle/done/error may end
// working or needs_input (turns ended by an interrupt fire no hook).
bool applyProgramStatus(AgentStatus& status, const ProgramStatusReport& report);

// OSC 133 prompt start: per the program status spec, working and blocked
// records set by OSC 7501 end when the shell prompt returns. A hooked pane
// still working or needing input when the prompt returns lost its agent
// without SessionEnd and goes back to none (unregistered).
bool applyPromptStart(AgentStatus& status);

// Removes control and bidi-override characters from untrusted text and
// limits its length.
QString sanitizeAgentText(const QString& text);

} // namespace matute::daemon
