// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/agent_state.h"

#include <QTest>

using namespace matute::daemon;
using matute::protocol::AgentState;

class TestAgentState : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void hookRegistersPane();
    void sessionEndUnregisters();
    void doneAcknowledgedByInput();
    void doneAcknowledgedByFocus();
    void inputDoesNotClearOtherStates();
    void needsInputClearedByWorking();
    void programStatusIgnoredWhenHooked();
    void programStatusMapping();
    void programStatusChildRecordsIgnored();
    void promptStartEndsWorking();
    void sanitizeStripsControlAndBidi();
    void urgencyOrder();
};

static ProgramStatusReport report(ProgramStatusReport::State state, QString app = {}, QString id = {})
{
    ProgramStatusReport out;
    out.state = state;
    out.app = std::move(app);
    out.id = std::move(id);
    return out;
}

void TestAgentState::hookRegistersPane()
{
    AgentStatus status;
    QVERIFY(applyHookReport(status, AgentState::Idle, QStringLiteral("claude"), {}));
    QVERIFY(status.hooked);
    QCOMPARE(status.state, AgentState::Idle);
    QCOMPARE(status.agent, QStringLiteral("claude"));

    // Same report again: no change.
    QVERIFY(!applyHookReport(status, AgentState::Idle, QStringLiteral("claude"), {}));
}

void TestAgentState::sessionEndUnregisters()
{
    AgentStatus status;
    applyHookReport(status, AgentState::Working, QStringLiteral("claude"), {});
    QVERIFY(applyHookReport(status, AgentState::None, QStringLiteral("claude"), {}));
    QVERIFY(!status.hooked);
    QCOMPARE(status.state, AgentState::None);
    QVERIFY(status.agent.isEmpty());
}

void TestAgentState::doneAcknowledgedByInput()
{
    AgentStatus status;
    applyHookReport(status, AgentState::Done, QStringLiteral("claude"), QStringLiteral("finished"));
    QVERIFY(applyUserInput(status));
    QCOMPARE(status.state, AgentState::Idle);
    QVERIFY(status.message.isEmpty());
    QVERIFY(status.hooked);
}

void TestAgentState::doneAcknowledgedByFocus()
{
    AgentStatus status;
    applyHookReport(status, AgentState::Done, {}, {});
    QVERIFY(applyFocusArrived(status));
    QCOMPARE(status.state, AgentState::Idle);
}

void TestAgentState::inputDoesNotClearOtherStates()
{
    for (const AgentState state : {AgentState::Working, AgentState::NeedsInput, AgentState::Idle}) {
        AgentStatus status;
        applyHookReport(status, state, {}, {});
        QVERIFY(!applyUserInput(status));
        QVERIFY(!applyFocusArrived(status));
        QCOMPARE(status.state, state);
    }
}

void TestAgentState::needsInputClearedByWorking()
{
    AgentStatus status;
    applyHookReport(status, AgentState::NeedsInput, {}, QStringLiteral("permission"));
    QVERIFY(applyHookReport(status, AgentState::Working, {}, {}));
    QCOMPARE(status.state, AgentState::Working);
}

void TestAgentState::programStatusIgnoredWhenHooked()
{
    using State = ProgramStatusReport::State;
    AgentStatus status;
    applyHookReport(status, AgentState::Idle, QStringLiteral("claude"), {});

    // Nothing starts or blocks a hooked pane but its hooks.
    QVERIFY(!applyProgramStatus(status, report(State::Working)));
    QVERIFY(!applyProgramStatus(status, report(State::Blocked)));
    QVERIFY(!applyProgramStatus(status, report(State::Done)));
    QVERIFY(!applyProgramStatus(status, report(State::Clear)));
    QCOMPARE(status.state, AgentState::Idle);

    // Interrupted turn (no Stop hook): idle from OSC 7501 ends working.
    applyHookReport(status, AgentState::Working, QStringLiteral("claude"), {});
    QVERIFY(applyProgramStatus(status, report(State::Idle, QStringLiteral("claude-code"))));
    QCOMPARE(status.state, AgentState::Idle);
    QVERIFY(status.hooked);
    QCOMPARE(status.agent, QStringLiteral("claude"));

    // Denied permission: needs_input ends the same way; done/error too.
    applyHookReport(status, AgentState::NeedsInput, QStringLiteral("claude"), QStringLiteral("Permission: Bash"));
    QVERIFY(!applyProgramStatus(status, report(State::Working)));
    QVERIFY(applyProgramStatus(status, report(State::Error)));
    QCOMPARE(status.state, AgentState::Done);
    QCOMPARE(status.message, QStringLiteral("error"));

    // Child records stay ignored.
    applyHookReport(status, AgentState::Working, QStringLiteral("claude"), {});
    QVERIFY(!applyProgramStatus(status, report(State::Idle, {}, QStringLiteral("child"))));
    QCOMPARE(status.state, AgentState::Working);
}

void TestAgentState::programStatusMapping()
{
    AgentStatus status;
    QVERIFY(applyProgramStatus(status, report(ProgramStatusReport::State::Working, QStringLiteral("claude-code"))));
    QCOMPARE(status.state, AgentState::Working);
    QCOMPARE(status.agent, QStringLiteral("claude"));
    QVERIFY(!status.hooked);

    QVERIFY(applyProgramStatus(status, report(ProgramStatusReport::State::Blocked)));
    QCOMPARE(status.state, AgentState::NeedsInput);

    QVERIFY(applyProgramStatus(status, report(ProgramStatusReport::State::Error)));
    QCOMPARE(status.state, AgentState::Done);
    QCOMPARE(status.message, QStringLiteral("error"));

    QVERIFY(applyProgramStatus(status, report(ProgramStatusReport::State::Clear)));
    QVERIFY(status == AgentStatus{});
}

void TestAgentState::programStatusChildRecordsIgnored()
{
    AgentStatus status;
    QVERIFY(!applyProgramStatus(status, report(ProgramStatusReport::State::Working, {}, QStringLiteral("build/test"))));
    QCOMPARE(status.state, AgentState::None);
}

void TestAgentState::promptStartEndsWorking()
{
    AgentStatus status;
    applyProgramStatus(status, report(ProgramStatusReport::State::Working));
    QVERIFY(applyPromptStart(status));
    QCOMPARE(status.state, AgentState::Idle);

    // Done stays until the user has seen it.
    applyProgramStatus(status, report(ProgramStatusReport::State::Done));
    QVERIFY(!applyPromptStart(status));
    QCOMPARE(status.state, AgentState::Done);

    // A hooked agent that was mid-turn when the shell prompt came back is gone.
    AgentStatus hooked;
    applyHookReport(hooked, AgentState::Working, QStringLiteral("claude"), {});
    QVERIFY(applyPromptStart(hooked));
    QCOMPARE(hooked.state, AgentState::None);
    QVERIFY(!hooked.hooked);
    QVERIFY(hooked.agent.isEmpty());

    // One that finished keeps its check (and registration) until seen.
    applyHookReport(hooked, AgentState::Done, QStringLiteral("claude"), {});
    QVERIFY(!applyPromptStart(hooked));
    QCOMPARE(hooked.state, AgentState::Done);
    QVERIFY(hooked.hooked);
}

void TestAgentState::sanitizeStripsControlAndBidi()
{
    const QString input = QStringLiteral("a\x1b[31mb\nc") + QChar(0x202E) + QStringLiteral("d");
    QCOMPARE(sanitizeAgentText(input), QStringLiteral("a [31mb cd"));
    QCOMPARE(sanitizeAgentText(QString(1000, QLatin1Char('x'))).size(), 300);

    // The cap doesn't split a surrogate pair: 299 units, then an emoji (two).
    const QString cut = sanitizeAgentText(QString(299, QLatin1Char('x')) + QStringLiteral("\U0001F600"));
    QCOMPARE(cut.size(), 299);
    QVERIFY(!cut.back().isHighSurrogate());
}

void TestAgentState::urgencyOrder()
{
    using matute::protocol::urgency;
    QVERIFY(urgency(AgentState::NeedsInput) > urgency(AgentState::Done));
    QVERIFY(urgency(AgentState::Done) > urgency(AgentState::Working));
    QVERIFY(urgency(AgentState::Working) > urgency(AgentState::Idle));
    QVERIFY(urgency(AgentState::Idle) > urgency(AgentState::None));
}

QTEST_GUILESS_MAIN(TestAgentState)
#include "test_agent_state.moc"
