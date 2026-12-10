// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "ctl/json_document.h"
#include "protocol/messages.h"

#include <QByteArrayView>
#include <QString>

#include <expected>
#include <optional>
#include <span>
#include <vector>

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

// The events `install-hooks claude` registers (the ones in the mapping).
std::span<const QLatin1StringView> claudeHookEvents();

// Timeout written on our handlers, in seconds (Claude's default is 600).
inline constexpr int kClaudeHookTimeoutS = 5;

// The handler command for a matutectl path, the path single-quoted for sh:
// '/path/to/matutectl' notify --agent claude --claude-hook
QString claudeHookCommand(const QString& matutectlPath);

// Whether a command is one of ours, whatever the matutectl path.
bool isMatuteHookCommand(const QString& command);

// One change to settings.json, for the summary shown before writing.
struct HookChange {
    enum class Kind {
        Added,
        Updated, // our handler with another matutectl path (or timeout)
        Removed,
    };

    Kind kind = Kind::Added;
    QString event;

    friend bool operator==(const HookChange&, const HookChange&) = default;
};

struct HookEdit {
    json::Value settings;
    std::vector<HookChange> changes;
};

// Adds our handler to every event in claudeHookEvents() (one matcher group
// per event, appended after existing groups), updates ours in place when
// the command differs, removes duplicates of ours and ours on events we no
// longer use. Everything else is kept as it is. Fails, changing nothing,
// when the file's structure is not what Claude Code expects (e.g. "hooks"
// is not an object) rather than overwrite it.
std::expected<HookEdit, QString> installClaudeHooks(json::Value settings, const QString& command);

// Removes exactly our handlers, and the matcher groups, events and "hooks"
// object that only became empty because of that.
std::expected<HookEdit, QString> uninstallClaudeHooks(json::Value settings);

} // namespace matute::ctl
