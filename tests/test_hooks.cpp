// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/hooks.h"

#include <QTest>

using namespace matute::ctl;
using matute::protocol::AgentState;

Q_DECLARE_METATYPE(AgentState)

class TestHooks : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void mapping_data();
    void mapping();
    void parsesEveryField();
    void truncatedPayloadKeepsLeadingFields();
    void garbageChangesNothing();
};

void TestHooks::mapping_data()
{
    QTest::addColumn<QByteArray>("payload");
    QTest::addColumn<bool>("changes");
    QTest::addColumn<AgentState>("state");
    QTest::addColumn<QString>("message");

    const auto row = [](const char* name, const QByteArray& payload, bool changes, AgentState state, const QString& message = {}) {
        QTest::newRow(name) << payload << changes << state << message;
    };

    row("session start", R"({"hook_event_name":"SessionStart","source":"startup"})", true, AgentState::Idle);
    row("session start after clear", R"({"hook_event_name":"SessionStart","source":"clear"})", true, AgentState::Idle);
    row("session start after compact", R"({"hook_event_name":"SessionStart","source":"compact"})", false, AgentState::None);
    row("prompt", R"({"hook_event_name":"UserPromptSubmit","prompt":"hi"})", true, AgentState::Working);
    row("pre tool", R"({"hook_event_name":"PreToolUse","tool_name":"Bash"})", true, AgentState::Working);
    row("question", R"({"hook_event_name":"PreToolUse","tool_name":"AskUserQuestion"})", true, AgentState::NeedsInput, QStringLiteral("Question"));
    row("permission", R"({"hook_event_name":"PermissionRequest","tool_name":"Bash"})", true, AgentState::NeedsInput, QStringLiteral("Permission: Bash"));
    row("post tool", R"({"hook_event_name":"PostToolUse","tool_name":"Bash"})", true, AgentState::Working);
    row("post tool failure", R"({"hook_event_name":"PostToolUseFailure","error":"x"})", true, AgentState::Working);
    row("elicitation", R"({"hook_event_name":"Elicitation","message":"Pick one"})", true, AgentState::NeedsInput, QStringLiteral("Pick one"));
    row("elicitation result", R"({"hook_event_name":"ElicitationResult","action":"accept"})", true, AgentState::Working);

    row(
        "permission prompt",
        R"({"hook_event_name":"Notification","notification_type":"permission_prompt","message":"Claude needs your permission to use Bash"})",
        true,
        AgentState::NeedsInput,
        QStringLiteral("Claude needs your permission to use Bash")
    );

    row("elicitation dialog", R"({"hook_event_name":"Notification","notification_type":"elicitation_dialog"})", true, AgentState::NeedsInput);
    row("elicitation url", R"({"hook_event_name":"Notification","notification_type":"elicitation_url_dialog"})", true, AgentState::NeedsInput);
    row("agent needs input", R"({"hook_event_name":"Notification","notification_type":"agent_needs_input"})", true, AgentState::NeedsInput);
    row("idle prompt", R"({"hook_event_name":"Notification","notification_type":"idle_prompt","message":"waiting"})", false, AgentState::None);
    row("auth success", R"({"hook_event_name":"Notification","notification_type":"auth_success"})", false, AgentState::None);
    row("agent completed", R"({"hook_event_name":"Notification","notification_type":"agent_completed"})", false, AgentState::None);
    row("stop", R"({"hook_event_name":"Stop","stop_hook_active":false})", true, AgentState::Done);

    row(
        "stop failure",
        R"({"hook_event_name":"StopFailure","error":"rate_limit","last_assistant_message":"API Error: Rate limit reached"})",
        true,
        AgentState::Done,
        QStringLiteral("API Error: Rate limit reached")
    );

    row("stop failure without text", R"({"hook_event_name":"StopFailure","error":"server_error"})", true, AgentState::Done, QStringLiteral("server_error"));
    row("session end", R"({"hook_event_name":"SessionEnd","reason":"prompt_input_exit"})", true, AgentState::None);
    row("unknown event", R"({"hook_event_name":"SubagentStop"})", false, AgentState::None);
}

void TestHooks::mapping()
{
    QFETCH(QByteArray, payload);
    QFETCH(bool, changes);
    QFETCH(AgentState, state);
    QFETCH(QString, message);

    const std::optional<HookReport> report = claudeHookReport(parseClaudeHookPayload(payload));
    QCOMPARE(report.has_value(), changes);

    if (report) {
        QCOMPARE(report->state, state);
        QCOMPARE(report->message, message);
    }
}

void TestHooks::parsesEveryField()
{
    const ClaudeHookPayload payload = parseClaudeHookPayload(
        R"({"session_id":"s","hook_event_name":"StopFailure","tool_name":"T","notification_type":"N","message":"Mé",)"
        R"("source":"S","error":"E","last_assistant_message":"L\n"})"
    );

    QCOMPARE(payload.event, QStringLiteral("StopFailure"));
    QCOMPARE(payload.toolName, QStringLiteral("T"));
    QCOMPARE(payload.notificationType, QStringLiteral("N"));
    QCOMPARE(payload.message, QStringLiteral("Mé"));
    QCOMPARE(payload.source, QStringLiteral("S"));
    QCOMPARE(payload.error, QStringLiteral("E"));
    QCOMPARE(payload.lastAssistantMessage, QStringLiteral("L\n"));
}

void TestHooks::truncatedPayloadKeepsLeadingFields()
{
    // A PreToolUse for a large Write, cut off by the size limit.
    const QByteArray payload = R"({"session_id":"abc","hook_event_name":"PreToolUse","tool_name":"AskUserQuestion","tool_input":{"content":"xxxxxxxx)";
    const ClaudeHookPayload parsed = parseClaudeHookPayload(payload);
    QCOMPARE(parsed.event, QStringLiteral("PreToolUse"));
    QCOMPARE(parsed.toolName, QStringLiteral("AskUserQuestion"));

    const std::optional<HookReport> report = claudeHookReport(parsed);
    QVERIFY(report);
    QCOMPARE(report->state, AgentState::NeedsInput);
}

void TestHooks::garbageChangesNothing()
{
    QVERIFY(!claudeHookReport(parseClaudeHookPayload({})));
    QVERIFY(!claudeHookReport(parseClaudeHookPayload("not json")));
    QVERIFY(!claudeHookReport(parseClaudeHookPayload("[1,2]")));
    QVERIFY(!claudeHookReport(parseClaudeHookPayload(R"({"hook_event_name":42})")));
}

QTEST_GUILESS_MAIN(TestHooks)
#include "test_hooks.moc"
