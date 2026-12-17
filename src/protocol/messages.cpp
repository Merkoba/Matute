// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/messages.h"

#include <QJsonValue>

namespace matute::protocol {

QString agentStateName(AgentState state)
{
    switch (state) {
    case AgentState::None:
        return QStringLiteral("none");
    case AgentState::Idle:
        return QStringLiteral("idle");
    case AgentState::Working:
        return QStringLiteral("working");
    case AgentState::NeedsInput:
        return QStringLiteral("needs_input");
    case AgentState::Done:
        return QStringLiteral("done");
    }

    return QStringLiteral("none");
}

std::optional<AgentState> agentStateFromString(QStringView text)
{
    if (text == QLatin1String("none")) {
        return AgentState::None;
    }

    if (text == QLatin1String("idle")) {
        return AgentState::Idle;
    }

    if (text == QLatin1String("working")) {
        return AgentState::Working;
    }

    if (text == QLatin1String("needs_input")) {
        return AgentState::NeedsInput;
    }

    if (text == QLatin1String("done")) {
        return AgentState::Done;
    }

    return std::nullopt;
}

int urgency(AgentState state)
{
    switch (state) {
    case AgentState::None:
        return 0;
    case AgentState::Idle:
        return 1;
    case AgentState::Working:
        return 2;
    case AgentState::Done:
        return 3;
    case AgentState::NeedsInput:
        return 4;
    }

    return 0;
}

QJsonObject PaneMeta::toJson() const
{
    const auto optionalText = [](const QString& text) {
        return text.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text);
    };

    QJsonValue remoteJson(QJsonValue::Null);

    if (remote) {
        remoteJson = QJsonObject{
            {QStringLiteral("host"), remote->host},
            {QStringLiteral("cwd"), remote->cwd},
        };
    }

    return QJsonObject{
        {QStringLiteral("pane"), static_cast<qint64>(pane)},
        {QStringLiteral("title"), title},
        {QStringLiteral("cwd"), cwd},
        {QStringLiteral("remote"), remoteJson},
        {QStringLiteral("program"), optionalText(program)},
        {
            QStringLiteral("agent"),
            QJsonObject{
                {QStringLiteral("state"), agentStateName(agentState)},
                {QStringLiteral("name"), optionalText(agentName)},
                {QStringLiteral("message"), optionalText(agentMessage)},
                {QStringLiteral("hooked"), hooked},
            },
        },
    };
}

} // namespace matute::protocol
