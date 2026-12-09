// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/agent_state.h"

namespace matute::daemon {

using protocol::AgentState;

namespace {

constexpr qsizetype kMaxAgentText = 300;

bool assign(AgentStatus& status, AgentStatus next)
{
    if (status == next) {
        return false;
    }

    status = std::move(next);
    return true;
}

} // namespace

bool applyHookReport(AgentStatus& status, AgentState state, const QString& agent, const QString& message)
{
    AgentStatus next = status;
    next.state = state;
    next.message = sanitizeAgentText(message);

    if (!agent.isEmpty()) {
        next.agent = sanitizeAgentText(agent);
    }

    // SessionEnd: the agent is gone, OSC 7501 may drive the pane again.
    if (state == AgentState::None) {
        next.hooked = false;
        next.agent.clear();
        next.message.clear();
    } else {
        next.hooked = true;
    }

    return assign(status, std::move(next));
}

bool applyUserInput(AgentStatus& status)
{
    if (status.state != AgentState::Done) {
        return false;
    }

    status.state = AgentState::Idle;
    status.message.clear();
    return true;
}

bool applyFocusArrived(AgentStatus& status)
{
    return applyUserInput(status);
}

bool applyProgramStatus(AgentStatus& status, const ProgramStatusReport& report)
{
    if (status.hooked || !report.id.isEmpty()) {
        return false;
    }

    AgentStatus next = status;
    next.message = sanitizeAgentText(report.message);

    if (!report.app.isEmpty()) {
        next.agent = report.app == QLatin1String("claude-code") ? QStringLiteral("claude") : sanitizeAgentText(report.app);
    }

    switch (report.state) {
    case ProgramStatusReport::State::Idle:
        next.state = AgentState::Idle;
        break;
    case ProgramStatusReport::State::Working:
        next.state = AgentState::Working;
        break;
    case ProgramStatusReport::State::Done:
        next.state = AgentState::Done;
        break;
    case ProgramStatusReport::State::Blocked:
        next.state = AgentState::NeedsInput;
        break;
    case ProgramStatusReport::State::Error:
        next.state = AgentState::Done;

        if (next.message.isEmpty()) {
            next.message = QStringLiteral("error");
        }

        break;
    case ProgramStatusReport::State::Clear:
        next = AgentStatus{};
        break;
    }

    return assign(status, std::move(next));
}

bool applyPromptStart(AgentStatus& status)
{
    if (status.hooked) {
        return false;
    }

    if (status.state != AgentState::Working && status.state != AgentState::NeedsInput) {
        return false;
    }

    status.state = AgentState::Idle;
    status.message.clear();
    return true;
}

QString sanitizeAgentText(const QString& text)
{
    QString out;
    out.reserve(std::min(text.size(), kMaxAgentText));

    for (const QChar ch : text) {
        if (out.size() >= kMaxAgentText) {
            break;
        }

        const char16_t code = ch.unicode();

        // Control characters become spaces.
        if (code < 0x20 || code == 0x7F || (code >= 0x80 && code < 0xA0)) {
            out.append(QLatin1Char(' '));
            continue;
        }

        // Bidi overrides/isolates and other invisible formatting characters are dropped.
        if ((code >= 0x202A && code <= 0x202E) || (code >= 0x2066 && code <= 0x2069) || code == 0x200E
            || code == 0x200F || code == 0x061C) {
            continue;
        }

        out.append(ch);
    }

    return out.trimmed();
}

} // namespace matute::daemon
