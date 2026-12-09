// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/commands.h"

#include "build_info.h"
#include "common/runtime_paths.h"
#include "ctl/rpc_client.h"
#include "protocol/layout.h"
#include "protocol/messages.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdio>
#include <map>
#include <print>

namespace matute::ctl {

namespace {

// Timeouts: interactive commands wait a while, notify must never slow an agent.
constexpr int kCommandTimeoutMs = 3000;
constexpr int kNotifyTimeoutMs = 200;

void printError(const QString& message)
{
    std::println(stderr, "matutectl: {}", message.toStdString());
}

// Connects to the daemon, printing a helpful error on failure.
std::optional<RpcClient> connectOrReport(int timeoutMs)
{
    auto client = RpcClient::connect(clientSocketPath(), timeoutMs);

    if (client) {
        return std::move(*client);
    }

    const CallError& error = client.error();

    if (error.code == static_cast<int>(protocol::ErrorCode::VersionMismatch)) {
        const QJsonObject data = error.data.toObject();

        printError(QStringLiteral(
            "the running daemon (version %1, protocol %2) is not compatible with this matutectl "
            "(version %3, protocol %4). Restart the daemon."
        )
                       .arg(data.value(QLatin1String("daemon_version")).toString())
                       .arg(data.value(QLatin1String("protocol_version")).toInt())
                       .arg(QStringLiteral(MATUTE_VERSION))
                       .arg(protocol::kProtocolVersion));
    } else {
        printError(error.message + QStringLiteral(" (is matuted running?)"));
    }

    return std::nullopt;
}

// Home directory shortened to ~.
QString shortPath(const QString& path)
{
    const QString home = QDir::homePath();

    if (path == home) {
        return QStringLiteral("~");
    }

    if (path.startsWith(home + QLatin1Char('/'))) {
        return QLatin1Char('~') + path.mid(home.size());
    }

    return path;
}

} // namespace

void printUsage()
{
    std::println("Usage: matutectl <command> [options]");
    std::println();
    std::println("Commands:");
    std::println("  list [--json]                     list tabs and panes");
    std::println("  dump <pane> [--scrollback]        print a pane's screen as text");
    std::println("  notify --state <state> [--agent NAME] [--message TEXT]");
    std::println("                                    set the agent state of the current pane");
    std::println("                                    (states: none idle working needs_input done)");
    std::println("  new-tab                           open a tab with a new shell");
    std::println(R"(  send-text <pane> <text>           type text into a pane (escapes: \n \r \t \e \\))");
    std::println("  shutdown                          kill all sessions and stop the daemon");
    std::println("  version                           print the version");
    std::println();
    std::println("The daemon socket is $MATUTE_RUNTIME_DIR/matuted.sock, $MATUTE_SOCKET inside panes,");
    std::println("or $XDG_RUNTIME_DIR/matute/matuted.sock.");
}

int runList(const QStringList& args)
{
    const bool json = args.contains(QLatin1String("--json"));
    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return 1;
    }

    auto result = client->call(protocol::method::kSessionList, {});

    if (!result) {
        printError(result.error().message);
        return 1;
    }

    if (json) {
        std::print("{}", QJsonDocument(result->toObject()).toJson(QJsonDocument::Indented).toStdString());
        return 0;
    }

    const QJsonObject object = result->toObject();
    auto layout = protocol::layoutFromJson(object.value(QLatin1String("layout")).toObject());

    if (!layout) {
        printError(QStringLiteral("invalid reply: ") + layout.error());
        return 1;
    }

    std::map<qint64, QJsonObject> panes;

    for (const auto& value : object.value(QLatin1String("panes")).toArray()) {
        const QJsonObject pane = value.toObject();
        panes[pane.value(QLatin1String("pane")).toInteger()] = pane;
    }

    if (layout->tabs.empty()) {
        std::println("no tabs");
        return 0;
    }

    for (const protocol::TabLayout& tab : layout->tabs) {
        std::println(
            "tab {}  \"{}\"{}",
            tab.id,
            tab.name.toStdString(),
            tab.id == layout->activeTab ? "  [active]" : ""
        );

        for (const protocol::PaneId paneId : protocol::panesInOrder(tab.root)) {
            const QJsonObject pane = panes[static_cast<qint64>(paneId)];
            const QJsonObject agent = pane.value(QLatin1String("agent")).toObject();
            QString state = agent.value(QLatin1String("state")).toString();
            const QString agentName = agent.value(QLatin1String("name")).toString();

            if (!agentName.isEmpty()) {
                state += QLatin1Char('(') + agentName + QLatin1Char(')');
            }

            std::println(
                "  pane {}{}  {:<18} {:<12} {}  \"{}\"",
                paneId,
                paneId == tab.focusedPane ? "*" : " ",
                state.toStdString(),
                pane.value(QLatin1String("fg_comm")).toString().toStdString(),
                shortPath(pane.value(QLatin1String("cwd")).toString()).toStdString(),
                pane.value(QLatin1String("title")).toString().toStdString()
            );
        }
    }

    return 0;
}

int runDump(const QStringList& args)
{
    bool ok = false;
    qint64 pane = 0;
    bool scrollback = false;

    for (const QString& arg : args) {
        if (arg == QLatin1String("--scrollback")) {
            scrollback = true;
        } else {
            pane = arg.toLongLong(&ok);
        }
    }

    if (!ok || pane <= 0) {
        printError(QStringLiteral("usage: matutectl dump <pane> [--scrollback]"));
        return 2;
    }

    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return 1;
    }

    auto result = client->call(
        protocol::method::kPaneDump,
        QJsonObject{
            {QStringLiteral("pane"), pane},
            {QStringLiteral("scrollback"), scrollback},
        }
    );

    if (!result) {
        printError(result.error().message);
        return 1;
    }

    const QString text = result->toObject().value(QLatin1String("text")).toString();
    std::print("{}", text.toStdString());

    if (!text.endsWith(QLatin1Char('\n'))) {
        std::println();
    }

    return 0;
}

int runNotify(const QStringList& args)
{
    QString state;
    QString agent;
    QString message;

    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString& arg = args.at(i);
        const bool hasValue = i + 1 < args.size();

        if (arg == QLatin1String("--state") && hasValue) {
            state = args.at(++i);
        } else if (arg == QLatin1String("--agent") && hasValue) {
            agent = args.at(++i);
        } else if (arg == QLatin1String("--message") && hasValue) {
            message = args.at(++i);
        }
    }

    // Outside matute, or garbage input: do nothing, successfully.
    bool ok = false;
    const qint64 pane = qEnvironmentVariable("MATUTE_PANE_ID").toLongLong(&ok);

    if (!ok || pane <= 0 || !protocol::agentStateFromString(state)) {
        return 0;
    }

    auto client = RpcClient::connect(clientSocketPath(), kNotifyTimeoutMs);

    if (!client) {
        return 0;
    }

    QJsonObject params{
        {QStringLiteral("pane"), pane},
        {QStringLiteral("state"), state},
    };

    if (!agent.isEmpty()) {
        params.insert(QStringLiteral("agent"), agent);
    }

    if (!message.isEmpty()) {
        params.insert(QStringLiteral("message"), message);
    }

    // Errors are deliberately ignored: notify must never disturb the agent.
    if (!client->call(protocol::method::kAgentNotify, params)) {
        return 0;
    }

    return 0;
}

int runNewTab(const QStringList& /*args*/)
{
    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return 1;
    }

    auto result = client->call(protocol::method::kTabCreate, {});

    if (!result) {
        printError(result.error().message);
        return 1;
    }

    const QJsonObject object = result->toObject();

    std::println(
        "tab {} pane {}",
        object.value(QLatin1String("tab")).toInteger(),
        object.value(QLatin1String("pane")).toInteger()
    );

    return 0;
}

int runSendText(const QStringList& args)
{
    bool ok = false;
    const qint64 pane = args.value(0).toLongLong(&ok);

    if (!ok || pane <= 0 || args.size() != 2) {
        printError(QStringLiteral("usage: matutectl send-text <pane> <text>"));
        return 2;
    }

    // Interpret a few C-style escapes so scripts can send Enter, Tab and Escape.
    const QString& raw = args.at(1);
    QString text;

    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw.at(i) != QLatin1Char('\\') || i + 1 == raw.size()) {
            text.append(raw.at(i));
            continue;
        }

        const QChar next = raw.at(++i);

        if (next == QLatin1Char('n')) {
            text.append(QLatin1Char('\n'));
        } else if (next == QLatin1Char('r')) {
            text.append(QLatin1Char('\r'));
        } else if (next == QLatin1Char('t')) {
            text.append(QLatin1Char('\t'));
        } else if (next == QLatin1Char('e')) {
            text.append(QChar(0x1B));
        } else {
            text.append(next);
        }
    }

    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return 1;
    }

    auto result = client->call(
        protocol::method::kPaneSendText,
        QJsonObject{
            {QStringLiteral("pane"), pane},
            {QStringLiteral("text"), text},
        }
    );

    if (!result) {
        printError(result.error().message);
        return 1;
    }

    return 0;
}

int runShutdown(const QStringList& /*args*/)
{
    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return 1;
    }

    auto result = client->call(protocol::method::kDaemonShutdown, QJsonObject{{QStringLiteral("kill_sessions"), true}});

    if (!result) {
        printError(result.error().message);
        return 1;
    }

    return 0;
}

} // namespace matute::ctl
