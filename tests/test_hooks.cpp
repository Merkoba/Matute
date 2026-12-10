// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/hook_setup.h"
#include "ctl/hooks.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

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

    // Merge logic (pure).
    void commandQuotingAndRecognition();
    void installIntoEmptySettings();
    void installKeepsEverythingElse();
    void installIsIdempotent();
    void movedBinaryUpdatedInPlace();
    void duplicatesAndObsoleteEventsCleaned();
    void uninstallRemovesOnlyOurs();
    void unexpectedStructureIsRefused();

    // File side (temp files only).
    void defaultPathHonorsClaudeConfigDir();
    void invokedPathKeepsSymlinks();
    void createsMissingFile();
    void backsUpAndKeepsPermissions();
    void writesThroughSymlink();
    void refusesInvalidJsonAndConcurrentChanges();

private:
    QTemporaryDir m_dir;
};

namespace {

json::Value parsed(const QByteArray& text)
{
    auto value = json::parse(text);
    return value ? *value : json::Value{};
}

const QString kCommand = claudeHookCommand(QStringLiteral("/opt/matute/bin/matutectl"));

// Our handlers in an event's groups.
int countOurs(const json::Value& settings, const QString& event)
{
    const json::Value* hooks = json::find(*settings.object(), u"hooks");
    const json::Value* groups = hooks != nullptr ? json::find(*hooks->object(), event) : nullptr;
    int count = 0;

    if (groups == nullptr) {
        return 0;
    }

    for (const json::Value& group : *groups->array()) {
        const json::Value* handlers = json::find(*group.object(), u"hooks");

        for (const json::Value& handler : *handlers->array()) {
            const json::Value* command = json::find(*handler.object(), u"command");
            count += command != nullptr && command->string() != nullptr && isMatuteHookCommand(*command->string()) ? 1 : 0;
        }
    }

    return count;
}

// The error text of a failed expected, for QVERIFY2 (which evaluates its
// message even when the check passes).
template <typename T>
QByteArray failure(const std::expected<T, QString>& result)
{
    return result ? QByteArray() : result.error().toUtf8();
}

QByteArray readAll(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeAll(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

} // namespace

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

void TestHooks::commandQuotingAndRecognition()
{
    QCOMPARE(kCommand, QStringLiteral("'/opt/matute/bin/matutectl' notify --agent claude --claude-hook"));

    const QString odd = claudeHookCommand(QStringLiteral("/home/o'neil/my bin/matutectl"));
    QCOMPARE(odd, QStringLiteral("'/home/o'\\''neil/my bin/matutectl' notify --agent claude --claude-hook"));
    QVERIFY(isMatuteHookCommand(odd));
    QVERIFY(isMatuteHookCommand(kCommand));
    QVERIFY(isMatuteHookCommand(QStringLiteral("matutectl notify --agent claude --claude-hook")));
    QVERIFY(isMatuteHookCommand(QStringLiteral("/usr/bin/matutectl  notify --agent claude --claude-hook ")));
    QVERIFY(!isMatuteHookCommand(QStringLiteral("notmatutectl notify --agent claude --claude-hook")));
    QVERIFY(!isMatuteHookCommand(QStringLiteral("matutectl notify --state done")));
    QVERIFY(!isMatuteHookCommand(QStringLiteral("say done")));
}

void TestHooks::installIntoEmptySettings()
{
    auto edit = installClaudeHooks(parsed("{}"), kCommand);
    QVERIFY(edit);
    QCOMPARE(edit->changes.size(), claudeHookEvents().size());

    for (QLatin1StringView event : claudeHookEvents()) {
        QCOMPARE(countOurs(edit->settings, QString(event)), 1);
    }

    // The exact shape of one entry.
    const QByteArray written = json::serialize(edit->settings);

    QVERIFY(written.contains(
        "    \"Stop\": [\n"
        "      {\n"
        "        \"hooks\": [\n"
        "          {\n"
        "            \"type\": \"command\",\n"
        "            \"command\": \"'/opt/matute/bin/matutectl' notify --agent claude --claude-hook\",\n"
        "            \"timeout\": 5\n"
        "          }\n"
        "        ]\n"
        "      }\n"
        "    ]"
    ));
}

void TestHooks::installKeepsEverythingElse()
{
    const json::Value before = parsed(R"({
        "model": "opus",
        "hooks": {
            "Stop": [{"matcher": "", "hooks": [{"type": "command", "command": "say done"}]}],
            "PreCompact": [{"hooks": [{"type": "command", "command": "backup.sh", "timeout": 1.50}]}]
        },
        "zebra": {"b": 1, "a": 2}
    })");

    auto edit = installClaudeHooks(before, kCommand);
    QVERIFY(edit);
    const json::Object& root = *edit->settings.object();
    QCOMPARE(root.size(), 3U);
    QCOMPARE(root.at(0).key, QStringLiteral("model"));
    QCOMPARE(root.at(1).key, QStringLiteral("hooks"));
    QCOMPARE(root.at(2).key, QStringLiteral("zebra"));
    QCOMPARE(root.at(2).value, *json::find(*before.object(), u"zebra"));

    // Existing groups stay first and untouched; ours is appended.
    const json::Object& hooks = *root.at(1).value.object();
    QCOMPARE(hooks.at(0).key, QStringLiteral("Stop"));
    QCOMPARE(hooks.at(1).key, QStringLiteral("PreCompact"));
    const json::Array& stop = *hooks.at(0).value.array();
    QCOMPARE(stop.size(), 2U);
    QCOMPARE(stop.at(0), json::find(*json::find(*before.object(), u"hooks")->object(), u"Stop")->array()->at(0));
    QCOMPARE(hooks.at(1).value, *json::find(*json::find(*before.object(), u"hooks")->object(), u"PreCompact"));
    QVERIFY(json::serialize(edit->settings).contains("\"timeout\": 1.50"));
}

void TestHooks::installIsIdempotent()
{
    auto first = installClaudeHooks(parsed(R"({"a": 1})"), kCommand);
    QVERIFY(first);
    auto second = installClaudeHooks(first->settings, kCommand);
    QVERIFY(second);
    QVERIFY(second->changes.empty());
    QCOMPARE(json::serialize(second->settings), json::serialize(first->settings));
}

void TestHooks::movedBinaryUpdatedInPlace()
{
    auto first = installClaudeHooks(parsed("{}"), kCommand);
    QVERIFY(first);

    // The user added a field to our handler; a later group follows ours.
    json::Value settings = first->settings;
    json::Object& hooks = *json::find(*settings.object(), u"hooks")->object();
    json::Array& stop = *json::find(hooks, u"Stop")->array();
    json::findOrAppend(*json::find(*stop.at(0).object(), u"hooks")->array()->at(0).object(), u"statusMessage") = json::Value{QStringLiteral("x")};
    stop.push_back(parsed(R"({"hooks": [{"type": "command", "command": "say done"}]})"));

    const QString moved = claudeHookCommand(QStringLiteral("/new/place/matutectl"));
    auto edit = installClaudeHooks(settings, moved);
    QVERIFY(edit);
    QCOMPARE(edit->changes.size(), claudeHookEvents().size());
    QCOMPARE(edit->changes.front().kind, HookChange::Kind::Updated);

    const json::Array& after = *json::find(*json::find(*edit->settings.object(), u"hooks")->object(), u"Stop")->array();
    QCOMPARE(after.size(), 2U);
    const json::Object& ours = *json::find(*after.at(0).object(), u"hooks")->array()->at(0).object();
    QCOMPARE(*json::find(ours, u"command")->string(), moved);
    QCOMPARE(*json::find(ours, u"statusMessage")->string(), QStringLiteral("x"));
}

void TestHooks::duplicatesAndObsoleteEventsCleaned()
{
    const QByteArray ours = R"({"type": "command", "command": "'/opt/matute/bin/matutectl' notify --agent claude --claude-hook", "timeout": 5})";

    const json::Value before = parsed(
        "{\"hooks\": {"
        "\"Stop\": [{\"hooks\": [" + ours + "]}, {\"hooks\": [" + ours + ", {\"type\": \"command\", \"command\": \"say\"}]}],"
        "\"SubagentStop\": [{\"hooks\": [" + ours + "]}],"
        "\"Mine\": []"
        "}}"
    );

    auto edit = installClaudeHooks(before, kCommand);
    QVERIFY(edit);
    QCOMPARE(countOurs(edit->settings, QStringLiteral("Stop")), 1);

    // The duplicate went, its group stays for the user's handler.
    const json::Object& hooks = *json::find(*edit->settings.object(), u"hooks")->object();
    QCOMPARE(json::find(hooks, u"Stop")->array()->size(), 2U);
    QVERIFY(json::find(hooks, u"SubagentStop") == nullptr);
    QVERIFY(json::find(hooks, u"Mine") != nullptr);

    QVERIFY(std::ranges::find(edit->changes, HookChange{HookChange::Kind::Updated, QStringLiteral("Stop")}) != edit->changes.end());
    QVERIFY(std::ranges::find(edit->changes, HookChange{HookChange::Kind::Removed, QStringLiteral("SubagentStop")}) != edit->changes.end());
}

void TestHooks::uninstallRemovesOnlyOurs()
{
    const json::Value user = parsed(R"({"model": "x", "hooks": {"Stop": [{"hooks": [{"type": "command", "command": "say done"}]}], "Mine": [{"hooks": []}]}})");
    auto installed = installClaudeHooks(user, kCommand);
    QVERIFY(installed);

    auto removed = uninstallClaudeHooks(installed->settings);
    QVERIFY(removed);
    QCOMPARE(removed->changes.size(), claudeHookEvents().size());
    QCOMPARE(json::serialize(removed->settings), json::serialize(user));

    // Nothing of ours left: no changes. A file that only had ours loses "hooks".
    auto again = uninstallClaudeHooks(removed->settings);
    QVERIFY(again);
    QVERIFY(again->changes.empty());

    auto onlyOurs = uninstallClaudeHooks(installClaudeHooks(parsed(R"({"a": 1})"), kCommand)->settings);
    QVERIFY(onlyOurs);
    QCOMPARE(json::serialize(onlyOurs->settings), QByteArray("{\n  \"a\": 1\n}\n"));

    auto none = uninstallClaudeHooks(parsed("{}"));
    QVERIFY(none && none->changes.empty());
}

void TestHooks::unexpectedStructureIsRefused()
{
    QVERIFY(!installClaudeHooks(parsed("[]"), kCommand));
    QVERIFY(!installClaudeHooks(parsed(R"({"hooks": "no"})"), kCommand));
    QVERIFY(!installClaudeHooks(parsed(R"({"hooks": {"Stop": {}}})"), kCommand));
    QVERIFY(!uninstallClaudeHooks(parsed(R"({"hooks": []})")));

    // Odd groups that are not ours are left alone, not an error.
    auto edit = installClaudeHooks(parsed(R"({"hooks": {"Stop": [1, {"hooks": "x"}, {"other": true}]}})"), kCommand);
    QVERIFY(edit);
    QCOMPARE(json::find(*json::find(*edit->settings.object(), u"hooks")->object(), u"Stop")->array()->size(), 4U);
}

void TestHooks::defaultPathHonorsClaudeConfigDir()
{
    const QByteArray saved = qgetenv("CLAUDE_CONFIG_DIR");
    qputenv("CLAUDE_CONFIG_DIR", "/somewhere/claude");
    QCOMPARE(defaultClaudeSettingsPath(), QStringLiteral("/somewhere/claude/settings.json"));
    qunsetenv("CLAUDE_CONFIG_DIR");
    QCOMPARE(defaultClaudeSettingsPath(), QDir::homePath() + QStringLiteral("/.claude/settings.json"));
    qputenv("CLAUDE_CONFIG_DIR", saved);
}

void TestHooks::invokedPathKeepsSymlinks()
{
    QVERIFY(m_dir.isValid());
    const QString bin = m_dir.filePath(QStringLiteral("profile/bin"));
    const QString store = m_dir.filePath(QStringLiteral("store"));
    QVERIFY(QDir().mkpath(bin) && QDir().mkpath(store));
    const QString real = store + QStringLiteral("/matutectl");
    QVERIFY(writeAll(real, "#!/bin/sh\n"));
    QVERIFY(QFile::setPermissions(real, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    QVERIFY(QFile::link(real, bin + QStringLiteral("/matutectl")));

    // Through PATH and as an explicit path: the link, not its target.
    const QByteArray savedPath = qgetenv("PATH");
    qputenv("PATH", bin.toLocal8Bit());
    QCOMPARE(invokedExecutablePath(QStringLiteral("matutectl"), QStringLiteral("/fallback")), bin + QStringLiteral("/matutectl"));
    qputenv("PATH", savedPath);
    QCOMPARE(invokedExecutablePath(bin + QStringLiteral("/../bin/matutectl"), QStringLiteral("/fallback")), bin + QStringLiteral("/matutectl"));

    // Nothing usable: the fallback.
    QCOMPARE(invokedExecutablePath(QStringLiteral("no-such-matutectl"), QStringLiteral("/fallback")), QStringLiteral("/fallback"));
    QCOMPARE(invokedExecutablePath(QString(), QStringLiteral("/fallback")), QStringLiteral("/fallback"));
}

void TestHooks::createsMissingFile()
{
    const QString path = m_dir.filePath(QStringLiteral("new/.claude/settings.json"));
    auto plan = planClaudeHooks(HookAction::Install, path, QStringLiteral("/x/matutectl"));
    QVERIFY2(plan, failure(plan).constData());
    QVERIFY(!plan->fileExists);
    QVERIFY(plan->hasChanges());

    auto result = applyClaudeHooks(*plan);
    QVERIFY2(result, failure(result).constData());
    QVERIFY(result->backupPath.isEmpty());
    QCOMPARE(readAll(path), plan->updated);

    // Running it again plans nothing.
    auto again = planClaudeHooks(HookAction::Install, path, QStringLiteral("/x/matutectl"));
    QVERIFY(again && !again->hasChanges());
}

void TestHooks::backsUpAndKeepsPermissions()
{
    const QString path = m_dir.filePath(QStringLiteral("perm/settings.json"));
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    const QByteArray original = R"({"model":"opus"})";
    QVERIFY(writeAll(path, original));
    QVERIFY(::chmod(path.toLocal8Bit().constData(), 0640) == 0);

    auto plan = planClaudeHooks(HookAction::Install, path, QStringLiteral("/x/matutectl"));
    QVERIFY(plan);
    const QDateTime when(QDate(2026, 12, 9), QTime(10, 11, 12));
    auto result = applyClaudeHooks(*plan, when);
    QVERIFY2(result, failure(result).constData());
    QCOMPARE(result->backupPath, path + QStringLiteral(".matute-backup-20261209-101112"));
    QCOMPARE(readAll(result->backupPath), original);

    struct stat info{};
    QVERIFY(::stat(path.toLocal8Bit().constData(), &info) == 0);
    QCOMPARE(info.st_mode & 0777U, 0640U);

    // The backup is created with the original's mode, never wider. It goes
    // through open(), so the umask still narrows it (0600 under umask 077).
    const mode_t mask = ::umask(0);
    ::umask(mask);
    QVERIFY(::stat(result->backupPath.toLocal8Bit().constData(), &info) == 0);
    QCOMPARE(info.st_mode & 0777U, 0640U & ~mask);

    // Uninstall in the same second: a second backup, not an overwrite.
    auto undo = planClaudeHooks(HookAction::Uninstall, path, {});
    QVERIFY(undo);
    auto undone = applyClaudeHooks(*undo, when);
    QVERIFY(undone);
    QCOMPARE(undone->backupPath, path + QStringLiteral(".matute-backup-20261209-101112-2"));
    QCOMPARE(readAll(path), QByteArray("{\n  \"model\": \"opus\"\n}\n"));
}

void TestHooks::writesThroughSymlink()
{
    const QString target = m_dir.filePath(QStringLiteral("dotfiles/claude-settings.json"));
    const QString link = m_dir.filePath(QStringLiteral("linked/settings.json"));
    QVERIFY(QDir().mkpath(QFileInfo(target).absolutePath()) && QDir().mkpath(QFileInfo(link).absolutePath()));
    QVERIFY(writeAll(target, "{}"));
    QVERIFY(QFile::link(target, link));

    auto plan = planClaudeHooks(HookAction::Install, link, QStringLiteral("/x/matutectl"));
    QVERIFY(plan);
    QCOMPARE(plan->writePath, QFileInfo(target).canonicalFilePath());
    QVERIFY(applyClaudeHooks(*plan));
    QVERIFY(QFileInfo(link).isSymLink());
    QCOMPARE(readAll(target), plan->updated);

    // A dangling link is an error, not a new file.
    const QString dangling = m_dir.filePath(QStringLiteral("linked/dangling.json"));
    QVERIFY(QFile::link(m_dir.filePath(QStringLiteral("nowhere.json")), dangling));
    QVERIFY(!planClaudeHooks(HookAction::Install, dangling, QStringLiteral("/x/matutectl")));
}

void TestHooks::refusesInvalidJsonAndConcurrentChanges()
{
    const QString path = m_dir.filePath(QStringLiteral("bad/settings.json"));
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QVERIFY(writeAll(path, "{\"a\": 1,}"));
    auto bad = planClaudeHooks(HookAction::Install, path, QStringLiteral("/x/matutectl"));
    QVERIFY(!bad);
    QVERIFY(bad.error().contains(QStringLiteral("not valid JSON")));
    QCOMPARE(readAll(path), QByteArray("{\"a\": 1,}"));

    // Written by someone else between plan and apply.
    QVERIFY(writeAll(path, "{}"));
    auto plan = planClaudeHooks(HookAction::Install, path, QStringLiteral("/x/matutectl"));
    QVERIFY(plan);
    QVERIFY(writeAll(path, "{\"theme\": \"dark\"}"));
    auto result = applyClaudeHooks(*plan);
    QVERIFY(!result);
    QCOMPARE(readAll(path), QByteArray("{\"theme\": \"dark\"}"));
    QVERIFY(QDir(QFileInfo(path).absolutePath()).entryList(QDir::Files).size() == 1);
}

QTEST_GUILESS_MAIN(TestHooks)
#include "test_hooks.moc"
