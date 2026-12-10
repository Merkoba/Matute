// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/messages.h"

#include <QByteArrayView>
#include <QString>

#include <optional>

namespace matute::ctl {

// The fields of a Claude Code hook's stdin payload that the mapping needs
// (docs/protocol.md §6). Missing fields are empty.
struct ClaudeHookPayload {
    QString event;
    QString toolName;
    QString notificationType;
    QString message;
    QString source;
    QString error;
    QString lastAssistantMessage;
};

// What a hook event does to the pane: a new state and its message.
struct HookReport {
    protocol::AgentState state = protocol::AgentState::None;
    QString message;

    friend bool operator==(const HookReport&, const HookReport&) = default;
};

// Reads a hook payload. A complete JSON object gives every field; a payload
// cut short (stdin read stopped at the size or time limit) still gives
// `hook_event_name` and `tool_name`, which come before the large fields.
ClaudeHookPayload parseClaudeHookPayload(QByteArrayView json);

// The Claude Code hook mapping, one table (docs/protocol.md §6). nullopt
// means the event leaves the pane's state alone.
std::optional<HookReport> claudeHookReport(const ClaudeHookPayload& payload);

} // namespace matute::ctl
