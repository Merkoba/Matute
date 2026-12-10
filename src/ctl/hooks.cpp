// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/hooks.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <array>

namespace matute::ctl {

using protocol::AgentState;

namespace {

using Mapper = std::optional<HookReport> (*)(const ClaudeHookPayload&);

struct HookRule {
    QLatin1StringView event;
    Mapper map = nullptr;
};

std::optional<HookReport> report(AgentState state, QString message = {})
{
    return HookReport{state, std::move(message)};
}

// Notification types that mean "the user has to answer something". The
// others (idle_prompt, auth_success, agent_completed, ...) change nothing:
// idle_prompt in particular arrives ~60 s after Stop, when the pane is
// already done, and must not raise a new alert.
bool isAttentionNotification(const QString& type)
{
    static const std::array kTypes = {
        QLatin1StringView("permission_prompt"),
        QLatin1StringView("elicitation_dialog"),
        QLatin1StringView("elicitation_url_dialog"),
        QLatin1StringView("agent_needs_input"),
    };

    return std::ranges::any_of(kTypes, [&type](QLatin1StringView known) {
        return type == known;
    });
}

// The mapping (docs/protocol.md §6). Events not listed change nothing.
const std::array kClaudeHookRules = {
    // Compaction (auto or manual) also fires SessionStart, possibly in the
    // middle of a turn: keep the current state.
    HookRule{QLatin1StringView("SessionStart"), [](const ClaudeHookPayload& p) {
        return p.source == QLatin1String("compact") ? std::nullopt : report(AgentState::Idle);
    }},
    HookRule{QLatin1StringView("UserPromptSubmit"), [](const ClaudeHookPayload&) {
        return report(AgentState::Working);
    }},
    // AskUserQuestion is a tool: the question is on screen while it runs.
    HookRule{QLatin1StringView("PreToolUse"), [](const ClaudeHookPayload& p) {
        if (p.toolName == QLatin1String("AskUserQuestion")) {
            return report(AgentState::NeedsInput, QStringLiteral("Question"));
        }

        return report(AgentState::Working);
    }},
    // Fires as soon as the permission dialog shows (the permission_prompt
    // notification only after ~6 s without typing).
    HookRule{QLatin1StringView("PermissionRequest"), [](const ClaudeHookPayload& p) {
        return report(AgentState::NeedsInput, p.toolName.isEmpty() ? QStringLiteral("Permission") : QStringLiteral("Permission: ") + p.toolName);
    }},
    HookRule{QLatin1StringView("PostToolUse"), [](const ClaudeHookPayload&) {
        return report(AgentState::Working);
    }},
    HookRule{QLatin1StringView("PostToolUseFailure"), [](const ClaudeHookPayload&) {
        return report(AgentState::Working);
    }},
    // An MCP server asks the user for input; the result means it was answered.
    HookRule{QLatin1StringView("Elicitation"), [](const ClaudeHookPayload& p) {
        return report(AgentState::NeedsInput, p.message);
    }},
    HookRule{QLatin1StringView("ElicitationResult"), [](const ClaudeHookPayload&) {
        return report(AgentState::Working);
    }},
    HookRule{QLatin1StringView("Notification"), [](const ClaudeHookPayload& p) {
        return isAttentionNotification(p.notificationType) ? report(AgentState::NeedsInput, p.message) : std::nullopt;
    }},
    HookRule{QLatin1StringView("Stop"), [](const ClaudeHookPayload&) {
        return report(AgentState::Done);
    }},
    // The turn ended on an API error: the readable text is in
    // last_assistant_message, `error` is only a category.
    HookRule{QLatin1StringView("StopFailure"), [](const ClaudeHookPayload& p) {
        return report(AgentState::Done, p.lastAssistantMessage.isEmpty() ? p.error : p.lastAssistantMessage);
    }},
    HookRule{QLatin1StringView("SessionEnd"), [](const ClaudeHookPayload&) {
        return report(AgentState::None);
    }},
};

// First `"key": "value"` string member in possibly truncated JSON. Only used
// for keys that appear before any nested object in Claude's payloads.
QString scanStringField(const QString& text, QLatin1StringView key)
{
    const QRegularExpression pattern(
        QLatin1Char('"') + QRegularExpression::escape(key) + QStringLiteral(R"re("\s*:\s*"((?:[^"\\]|\\.)*)")re")
    );

    const QRegularExpressionMatch match = pattern.match(text);

    if (!match.hasMatch()) {
        return {};
    }

    // Decode the JSON escapes by parsing the string inside an array.
    const QByteArray wrapped = "[\"" + match.captured(1).toUtf8() + "\"]";
    return QJsonDocument::fromJson(wrapped).array().at(0).toString();
}

} // namespace

ClaudeHookPayload parseClaudeHookPayload(QByteArrayView json)
{
    ClaudeHookPayload out;
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json.toByteArray(), &error);

    if (error.error == QJsonParseError::NoError && document.isObject()) {
        const QJsonObject object = document.object();

        const auto field = [&object](QLatin1StringView key) {
            return object.value(key).toString();
        };

        out.event = field(QLatin1StringView("hook_event_name"));
        out.toolName = field(QLatin1StringView("tool_name"));
        out.notificationType = field(QLatin1StringView("notification_type"));
        out.message = field(QLatin1StringView("message"));
        out.source = field(QLatin1StringView("source"));
        out.error = field(QLatin1StringView("error"));
        out.lastAssistantMessage = field(QLatin1StringView("last_assistant_message"));
        return out;
    }

    // Truncated (or broken): recover what is safe to recover.
    const QString text = QString::fromUtf8(json);
    out.event = scanStringField(text, QLatin1StringView("hook_event_name"));
    out.toolName = scanStringField(text, QLatin1StringView("tool_name"));
    return out;
}

std::optional<HookReport> claudeHookReport(const ClaudeHookPayload& payload)
{
    for (const HookRule& rule : kClaudeHookRules) {
        if (payload.event == rule.event) {
            return rule.map(payload);
        }
    }

    return std::nullopt;
}

} // namespace matute::ctl
