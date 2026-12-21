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

    // The last done was acknowledged and nothing has happened since: a done
    // report now repeats that completion rather than announcing a new one
    // (Claude Code sends done again when its after-turn summary arrives).
    bool doneSeen = false;

    friend bool operator==(const AgentStatus&, const AgentStatus&) = default;
};

// A report from `matutectl notify` (agent.notify): the state as given;
// `none` also forgets the agent's name.
bool applyNotify(AgentStatus& status, protocol::AgentState state, const QString& agent, const QString& message);

// The user typed or pasted into the pane: acknowledges `done`.
bool applyUserInput(AgentStatus& status);

// Focus moved to this pane from a different one, or a client reports the
// user in front of it (pane.acknowledge): acknowledges `done`.
bool applyFocusArrived(AgentStatus& status);

// An OSC 7501 program status report, what agents send by themselves (root
// record only). A blocked report without a message gets a word for what it
// waits for (its kind). A done or error report that repeats an acknowledged
// done is ignored.
bool applyProgramStatus(AgentStatus& status, const ProgramStatusReport& report);

// OSC 133 prompt start: per the program status spec, working and blocked
// end when the shell prompt returns (the program is gone).
bool applyPromptStart(AgentStatus& status);

// Removes control and bidi-override characters from untrusted text and
// limits its length.
QString sanitizeAgentText(const QString& text);

} // namespace matute::daemon
