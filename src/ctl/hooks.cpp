// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/hooks.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <array>
#include <tuple>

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

json::Value string(const QString& text)
{
    return json::Value{text};
}

// {"type": "command", "command": ..., "timeout": 5}
json::Value ourHandler(const QString& command)
{
    return json::Value{json::Object{
        json::Member{QStringLiteral("type"), string(QStringLiteral("command"))},
        json::Member{QStringLiteral("command"), string(command)},
        json::Member{QStringLiteral("timeout"), json::Value{json::Number{QString::number(kClaudeHookTimeoutS)}}},
    }};
}

bool isOurHandler(const json::Value& handler)
{
    const json::Object* object = handler.object();

    if (object == nullptr) {
        return false;
    }

    const json::Value* type = json::find(*object, u"type");
    const json::Value* command = json::find(*object, u"command");

    return type != nullptr && type->string() != nullptr && *type->string() == QLatin1String("command") && command != nullptr
        && command->string() != nullptr && isMatuteHookCommand(*command->string());
}

// The "hooks" array of a matcher group, or null for anything that does not
// look like one (left alone: it is not ours).
json::Array* groupHandlers(json::Value& group)
{
    json::Object* object = group.object();

    if (object == nullptr) {
        return nullptr;
    }

    json::Value* handlers = json::find(*object, u"hooks");
    return handlers != nullptr ? handlers->array() : nullptr;
}

// Removes our handlers from an event's groups (keeping the first one if
// keepFirst), and the groups that this leaves empty. Returns how many were
// removed; *first points at the kept handler, if any.
int stripOurHandlers(json::Array& groups, bool keepFirst, json::Value** first)
{
    int removed = 0;

    for (auto group = groups.begin(); group != groups.end();) {
        json::Array* handlers = groupHandlers(*group);

        if (handlers == nullptr) {
            ++group;
            continue;
        }

        const int before = removed;

        for (auto handler = handlers->begin(); handler != handlers->end();) {
            if (!isOurHandler(*handler)) {
                ++handler;
            } else if (keepFirst && *first == nullptr) {
                *first = &*handler;
                ++handler;
            } else {
                handler = handlers->erase(handler);
                ++removed;
            }
        }

        // Only groups we emptied go; an empty group the user wrote stays.
        if (removed > before && handlers->empty()) {
            group = groups.erase(group);
        } else {
            ++group;
        }
    }

    return removed;
}

bool isClaudeHookEvent(const QString& event)
{
    return std::ranges::any_of(claudeHookEvents(), [&event](QLatin1StringView known) {
        return event == known;
    });
}

// The "hooks" object, created if missing (install) or null if missing.
std::expected<json::Object*, QString> hooksObject(json::Value& settings, bool create)
{
    json::Object* root = settings.object();

    if (root == nullptr) {
        return std::unexpected(QStringLiteral("the settings file is not a JSON object"));
    }

    json::Value* hooks = json::find(*root, u"hooks");

    if (hooks == nullptr) {
        if (!create) {
            return nullptr;
        }

        hooks = &json::findOrAppend(*root, u"hooks");
        *hooks = json::Value{json::Object{}};
    }

    if (!hooks->isObject()) {
        return std::unexpected(QStringLiteral("\"hooks\" in the settings file is not an object"));
    }

    return hooks->object();
}

} // namespace

std::span<const QLatin1StringView> claudeHookEvents()
{
    static const auto kEvents = [] {
        std::array<QLatin1StringView, std::tuple_size_v<decltype(kClaudeHookRules)>> out{};

        for (std::size_t i = 0; i < out.size(); ++i) {
            out.at(i) = kClaudeHookRules.at(i).event;
        }

        return out;
    }();

    return kEvents;
}

QString claudeHookCommand(const QString& matutectlPath)
{
    QString quoted = matutectlPath;
    quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + quoted + QStringLiteral("' notify --agent claude --claude-hook");
}

bool isMatuteHookCommand(const QString& command)
{
    // The path may be quoted or not, and point anywhere.
    static const QRegularExpression kPattern(
        QStringLiteral(R"re((?:^|[/'"\s])matutectl['"]?\s+notify\s+--agent\s+claude\s+--claude-hook\s*$)re")
    );

    return kPattern.match(command).hasMatch();
}

std::expected<HookEdit, QString> installClaudeHooks(json::Value settings, const QString& command)
{
    HookEdit edit;
    auto hooks = hooksObject(settings, true);

    if (!hooks) {
        return std::unexpected(hooks.error());
    }

    // Check every event first so a bad one fails before anything changes.
    for (QLatin1StringView event : claudeHookEvents()) {
        const json::Value* groups = json::find(**hooks, QString(event));

        if (groups != nullptr && !groups->isArray()) {
            return std::unexpected(QStringLiteral("\"hooks.%1\" in the settings file is not a list").arg(event));
        }
    }

    for (QLatin1StringView eventName : claudeHookEvents()) {
        const QString event(eventName);
        json::Value& groups = json::findOrAppend(**hooks, event);

        if (!groups.isArray()) {
            groups = json::Value{json::Array{}};
        }

        // Bound once: the isArray() fix-up above guarantees it, but GCC can't
        // see that through a second array() call (-Wnull-dereference at -O3).
        json::Array& groupList = *groups.array();

        json::Value* ours = nullptr;
        const bool duplicates = stripOurHandlers(groupList, true, &ours) > 0;

        if (ours == nullptr) {
            json::Value group{json::Object{json::Member{QStringLiteral("hooks"), json::Value{json::Array{ourHandler(command)}}}}};
            groupList.push_back(std::move(group));
            edit.changes.push_back({HookChange::Kind::Added, event});
            continue;
        }

        // Ours exists: bring its command and timeout up to date in place,
        // keeping any other fields. (One findOrAppend at a time: appending
        // can move the other members.)
        json::Object& handler = *ours->object();
        bool stale = false;

        const auto ensure = [&handler, &stale](QStringView key, const json::Value& wanted) {
            json::Value& current = json::findOrAppend(handler, key);
            stale = stale || !(current == wanted);
            current = wanted;
        };

        ensure(u"command", string(command));
        ensure(u"timeout", json::Value{json::Number{QString::number(kClaudeHookTimeoutS)}});

        if (stale || duplicates) {
            edit.changes.push_back({HookChange::Kind::Updated, event});
        }
    }

    // Ours on events this version no longer uses (and those events, if that
    // empties them).
    std::vector<QString> emptied;

    for (json::Member& member : **hooks) {
        json::Array* groups = member.value.array();
        json::Value* none = nullptr;

        if (groups == nullptr || isClaudeHookEvent(member.key) || stripOurHandlers(*groups, false, &none) == 0) {
            continue;
        }

        edit.changes.push_back({HookChange::Kind::Removed, member.key});

        if (groups->empty()) {
            emptied.push_back(member.key);
        }
    }

    for (const QString& event : emptied) {
        json::remove(**hooks, event);
    }

    edit.settings = std::move(settings);
    return edit;
}

std::expected<HookEdit, QString> uninstallClaudeHooks(json::Value settings)
{
    HookEdit edit;
    auto hooks = hooksObject(settings, false);

    if (!hooks) {
        return std::unexpected(hooks.error());
    }

    if (*hooks == nullptr) {
        edit.settings = std::move(settings);
        return edit;
    }

    std::vector<QString> emptied;

    for (json::Member& member : **hooks) {
        json::Array* groups = member.value.array();
        json::Value* none = nullptr;

        if (groups != nullptr && stripOurHandlers(*groups, false, &none) > 0) {
            edit.changes.push_back({HookChange::Kind::Removed, member.key});

            if (groups->empty()) {
                emptied.push_back(member.key);
            }
        }
    }

    for (const QString& event : emptied) {
        json::remove(**hooks, event);
    }

    if (!emptied.empty() && (*hooks)->empty()) {
        json::remove(*settings.object(), u"hooks");
    }

    edit.settings = std::move(settings);
    return edit;
}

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
