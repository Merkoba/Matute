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

bool applyNotify(AgentStatus& status, AgentState state, const QString& agent, const QString& message)
{
    AgentStatus next = status;
    next.state = state;
    next.message = sanitizeAgentText(message);
    next.doneSeen = false;

    if (!agent.isEmpty()) {
        next.agent = sanitizeAgentText(agent);
    }

    // The agent is gone.
    if (state == AgentState::None) {
        next.agent.clear();
        next.message.clear();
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
    status.doneSeen = true;
    return true;
}

bool applyFocusArrived(AgentStatus& status)
{
    return applyUserInput(status);
}

namespace {

// What a blocked program waits for, in a word (empty when it didn't say).
QString blockedKindText(ProgramStatusReport::Kind kind)
{
    switch (kind) {
    case ProgramStatusReport::Kind::Permission:
        return QStringLiteral("Permission");
    case ProgramStatusReport::Kind::Question:
        return QStringLiteral("Question");
    case ProgramStatusReport::Kind::Auth:
        return QStringLiteral("Sign-in");
    case ProgramStatusReport::Kind::None:
        break;
    }

    return {};
}

} // namespace

bool applyProgramStatus(AgentStatus& status, const ProgramStatusReport& report)
{
    if (!report.id.isEmpty()) {
        return false;
    }

    const bool finished = report.state == ProgramStatusReport::State::Done || report.state == ProgramStatusReport::State::Error;

    // A program resends its root report whenever any part of it changes:
    // Claude Code sends done again, with a message, once its after-turn
    // summary arrives a few seconds later. Seen by then, the turn is over
    // for the user; a new one starts with a working (or other) report first.
    if (finished && status.doneSeen) {
        return false;
    }

    AgentStatus next = status;
    next.message = sanitizeAgentText(report.message);
    next.doneSeen = false;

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

        // No words from the program: at least what kind of answer it wants.
        if (next.message.isEmpty()) {
            next.message = blockedKindText(report.kind);
        }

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

    // The length cap can cut a surrogate pair in half; a lone high surrogate
    // is not valid text (it would reach the GUI and notifications as U+FFFD).
    if (!out.isEmpty() && out.back().isHighSurrogate()) {
        out.chop(1);
    }

    return out.trimmed();
}

} // namespace matute::daemon
