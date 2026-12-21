// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/agent_state.h"

#include <QTest>

using namespace matute::daemon;
using matute::protocol::AgentState;

class TestAgentState : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void notifySetsState();
    void notifyNoneForgetsTheAgent();
    void doneAcknowledgedByInput();
    void doneAcknowledgedByFocus();
    void inputDoesNotClearOtherStates();
    void needsInputClearedByWorking();
    void programStatusFollowsNotify();
    void programStatusMapping();
    void programStatusChildRecordsIgnored();
    void repeatedDoneAfterAcknowledgeIgnored();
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

void TestAgentState::notifySetsState()
{
    AgentStatus status;
    QVERIFY(applyNotify(status, AgentState::Idle, QStringLiteral("claude"), {}));
    QCOMPARE(status.state, AgentState::Idle);
    QCOMPARE(status.agent, QStringLiteral("claude"));

    // Same report again: no change.
    QVERIFY(!applyNotify(status, AgentState::Idle, QStringLiteral("claude"), {}));
}

void TestAgentState::notifyNoneForgetsTheAgent()
{
    AgentStatus status;
    applyNotify(status, AgentState::Working, QStringLiteral("claude"), {});
    QVERIFY(applyNotify(status, AgentState::None, QStringLiteral("claude"), {}));
    QCOMPARE(status.state, AgentState::None);
    QVERIFY(status.agent.isEmpty());
}

void TestAgentState::doneAcknowledgedByInput()
{
    AgentStatus status;
    applyNotify(status, AgentState::Done, QStringLiteral("claude"), QStringLiteral("finished"));
    QVERIFY(applyUserInput(status));
    QCOMPARE(status.state, AgentState::Idle);
    QVERIFY(status.message.isEmpty());
}

void TestAgentState::doneAcknowledgedByFocus()
{
    AgentStatus status;
    applyNotify(status, AgentState::Done, {}, {});
    QVERIFY(applyFocusArrived(status));
    QCOMPARE(status.state, AgentState::Idle);
}

void TestAgentState::inputDoesNotClearOtherStates()
{
    for (const AgentState state : {AgentState::Working, AgentState::NeedsInput, AgentState::Idle}) {
        AgentStatus status;
        applyNotify(status, state, {}, {});
        QVERIFY(!applyUserInput(status));
        QVERIFY(!applyFocusArrived(status));
        QCOMPARE(status.state, state);
    }
}

void TestAgentState::needsInputClearedByWorking()
{
    AgentStatus status;
    applyNotify(status, AgentState::NeedsInput, {}, QStringLiteral("permission"));
    QVERIFY(applyNotify(status, AgentState::Working, {}, {}));
    QCOMPARE(status.state, AgentState::Working);
}

// A pane a script reported with matutectl notify takes a program's own
// reports like any other: the last report wins.
void TestAgentState::programStatusFollowsNotify()
{
    using State = ProgramStatusReport::State;
    AgentStatus status;
    applyNotify(status, AgentState::Idle, QStringLiteral("mytool"), {});
    QVERIFY(applyProgramStatus(status, report(State::Working, QStringLiteral("claude-code"))));
    QCOMPARE(status.state, AgentState::Working);
    QCOMPARE(status.agent, QStringLiteral("claude"));
    QVERIFY(applyNotify(status, AgentState::NeedsInput, {}, QStringLiteral("Permission: Bash")));
    QVERIFY(applyProgramStatus(status, report(State::Idle)));
    QCOMPARE(status.state, AgentState::Idle);
    QVERIFY(status.message.isEmpty());

    // Child records stay ignored.
    applyNotify(status, AgentState::Working, QStringLiteral("claude"), {});
    QVERIFY(!applyProgramStatus(status, report(State::Idle, {}, QStringLiteral("child"))));
    QCOMPARE(status.state, AgentState::Working);
}

void TestAgentState::programStatusMapping()
{
    AgentStatus status;
    QVERIFY(applyProgramStatus(status, report(ProgramStatusReport::State::Working, QStringLiteral("claude-code"))));
    QCOMPARE(status.state, AgentState::Working);
    QCOMPARE(status.agent, QStringLiteral("claude"));

    QVERIFY(applyProgramStatus(status, report(ProgramStatusReport::State::Blocked)));
    QCOMPARE(status.state, AgentState::NeedsInput);
    QVERIFY(status.message.isEmpty());

    // What it waits for stands in for a message it didn't send.
    ProgramStatusReport permission = report(ProgramStatusReport::State::Blocked);
    permission.kind = ProgramStatusReport::Kind::Permission;
    QVERIFY(applyProgramStatus(status, permission));
    QCOMPARE(status.message, QStringLiteral("Permission"));
    permission.message = QStringLiteral("Bash: rm -rf build");
    QVERIFY(applyProgramStatus(status, permission));
    QCOMPARE(status.message, QStringLiteral("Bash: rm -rf build"));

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

// Claude Code sends done again (with its after-turn summary as the message)
// a few seconds after the turn ends: once seen, that is the same completion.
void TestAgentState::repeatedDoneAfterAcknowledgeIgnored()
{
    using State = ProgramStatusReport::State;
    AgentStatus status;
    applyProgramStatus(status, report(State::Working, QStringLiteral("claude-code")));
    applyProgramStatus(status, report(State::Done));
    QVERIFY(applyFocusArrived(status));
    ProgramStatusReport summary = report(State::Done);
    summary.message = QStringLiteral("Fixed the parser");
    QVERIFY(!applyProgramStatus(status, summary));
    QVERIFY(!applyProgramStatus(status, report(State::Error)));
    QCOMPARE(status.state, AgentState::Idle);

    // Unseen, the summary only updates the message.
    applyProgramStatus(status, report(State::Working));
    applyProgramStatus(status, report(State::Done));
    QVERIFY(applyProgramStatus(status, summary));
    QCOMPARE(status.state, AgentState::Done);
    QCOMPARE(status.message, QStringLiteral("Fixed the parser"));

    // A new turn reports something else first, and its done shows again.
    QVERIFY(applyUserInput(status));
    QVERIFY(applyProgramStatus(status, report(State::Working)));
    QVERIFY(applyProgramStatus(status, report(State::Done)));
    QCOMPARE(status.state, AgentState::Done);

    // A script's done is always news.
    QVERIFY(applyUserInput(status));
    QVERIFY(applyNotify(status, AgentState::Done, {}, {}));
    QCOMPARE(status.state, AgentState::Done);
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

    // The same for a state a script set: the prompt is back, the work is over.
    AgentStatus notified;
    applyNotify(notified, AgentState::NeedsInput, QStringLiteral("mytool"), QStringLiteral("waiting"));
    QVERIFY(applyPromptStart(notified));
    QCOMPARE(notified.state, AgentState::Idle);
    QVERIFY(notified.message.isEmpty());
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
