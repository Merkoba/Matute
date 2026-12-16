// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/commands.h"

#include "version.h"
#include "common/runtime_paths.h"
#include "common/web_token.h"
#include "config/config_file.h"
#include "config/schema.h"
#include "ctl/hook_setup.h"
#include "ctl/hooks.h"
#include "ctl/layout_template.h"
#include "ctl/qr_code.h"
#include "ctl/rpc_client.h"
#include "ctl/web_address.h"
#include "protocol/layout.h"
#include "protocol/messages.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <map>
#include <optional>
#include <print>

#include <poll.h>
#include <unistd.h>

namespace matute::ctl {

namespace {

// Timeouts: interactive commands wait a while, notify must never slow an agent.
constexpr int kCommandTimeoutMs = 3000;
constexpr int kNotifyTimeoutMs = 200;

// False in a build without matute-web: `matutectl web` then says so.
constexpr bool kHaveWebClient = MATUTE_BUILD_WEB != 0;

// notify --claude-hook: how long stdin may take out of that budget, the least
// left for connecting, and how much of a payload is kept (tool payloads can
// be megabytes; the fields we need come first).
constexpr int kNotifyStdinBudgetMs = 150;
constexpr int kNotifyMinConnectMs = 30;
constexpr qsizetype kMaxHookPayload = qsizetype{256} * 1024;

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

// Reads stdin until EOF, maxBytes or timeoutMs, whichever comes first.
QByteArray readStdinUntil(int timeoutMs, qsizetype maxBytes)
{
    QByteArray out;
    QDeadlineTimer deadline(timeoutMs);
    std::array<char, 16384> buffer{};

    while (out.size() < maxBytes) {
        pollfd fd{.fd = STDIN_FILENO, .events = POLLIN, .revents = 0};
        const int ready = ::poll(&fd, 1, static_cast<int>(deadline.remainingTime()));

        if (ready < 0 && errno == EINTR) {
            continue;
        }

        if (ready <= 0) {
            break;
        }

        const auto wanted = std::min(buffer.size(), static_cast<std::size_t>(maxBytes - out.size()));
        const ssize_t got = ::read(STDIN_FILENO, buffer.data(), wanted);

        if (got < 0 && errno == EINTR) {
            continue;
        }

        if (got <= 0) {
            break;
        }

        out.append(QByteArrayView(buffer.data(), got));
    }

    return out;
}

// Cuts text to at most maxLength UTF-16 units without splitting a surrogate pair.
QString clipped(QString text, qsizetype maxLength)
{
    if (text.size() > maxLength) {
        text.truncate(maxLength);

        if (text.back().isHighSurrogate()) {
            text.chop(1);
        }
    }

    return text;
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
    std::println("  notify --agent claude --claude-hook");
    std::println("                                    same, state from a Claude Code hook payload on stdin");
    std::println("  new-tab [--layout NAME]           open a tab with a new shell, or with a layout");
    std::println("                                    from [layouts.NAME] in the settings file");
    std::println(R"(  send-text <pane> <text>           type text into a pane (escapes: \n \r \t \e \\))");
    std::println("  shutdown                          kill all sessions and stop the daemon");
    std::println("  install-hooks claude [--settings PATH] [--yes]");
    std::println("                                    add Matute's hooks to Claude Code's settings");
    std::println("                                    (default $CLAUDE_CONFIG_DIR/settings.json or");
    std::println("                                    ~/.claude/settings.json; a backup is made first)");
    std::println("  uninstall-hooks claude [--settings PATH] [--yes]");
    std::println("                                    remove them again");
    std::println("  config check [PATH]               check the settings file (default: config path)");
    std::println("  config default                    print every setting with its default (the reference)");
    std::println("  config path                       print where the settings file is");
    std::println("  web [--on [--tailscale] | --off] [--new-token] [--qr] [--url ADDRESS]");
    std::println("                                    print the web client's address and access token;");
    std::println("                                    --on turns it on (web.enabled, and the running daemon),");
    std::println("                                    --tailscale puts it on your tailnet (tailscale serve),");
    std::println("                                    --off turns it off and takes it off the tailnet;");
    std::println("                                    --qr draws the address as a code for a phone's camera,");
    std::println("                                    --new-token replaces the token, --url names the address");
    std::println("                                    when it isn't Tailscale's (found by itself)");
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
    QElapsedTimer clock;
    clock.start();
    QString state;
    QString agent;
    QString message;
    bool claudeHook = false;

    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString& arg = args.at(i);
        const bool hasValue = i + 1 < args.size();

        if (arg == QLatin1String("--state") && hasValue) {
            state = args.at(++i);
        } else if (arg == QLatin1String("--agent") && hasValue) {
            agent = args.at(++i);
        } else if (arg == QLatin1String("--message") && hasValue) {
            message = args.at(++i);
        } else if (arg == QLatin1String("--claude-hook")) {
            claudeHook = true;
        }
    }

    // Outside matute: do nothing, successfully (and don't even read stdin).
    bool ok = false;
    const qint64 pane = qEnvironmentVariable("MATUTE_PANE_ID").toLongLong(&ok);

    if (!ok || pane <= 0) {
        return 0;
    }

    // The state comes from the hook payload; events that change nothing end here.
    if (claudeHook) {
        const QByteArray input = readStdinUntil(kNotifyStdinBudgetMs, kMaxHookPayload);
        const std::optional<HookReport> hook = claudeHookReport(parseClaudeHookPayload(input));

        if (!hook) {
            return 0;
        }

        state = protocol::agentStateName(hook->state);
        message = hook->message;
    }

    if (!protocol::agentStateFromString(state)) {
        return 0;
    }

    // Whatever stdin took comes out of the same budget (at least a little is
    // left for a local connect, which takes well under a millisecond).
    const int remaining = std::max(kNotifyTimeoutMs - static_cast<int>(clock.elapsed()), kNotifyMinConnectMs);
    auto client = RpcClient::connect(clientSocketPath(), remaining);

    if (!client) {
        return 0;
    }

    QJsonObject params{
        {QStringLiteral("pane"), pane},
        {QStringLiteral("state"), state},
    };

    // The daemon rejects longer text outright (and shows only the start of a
    // message anyway), so clip rather than lose the state change: a
    // StopFailure's last_assistant_message can be a whole answer.
    if (!agent.isEmpty()) {
        params.insert(QStringLiteral("agent"), clipped(agent, protocol::kMaxAgentName));
    }

    if (!message.isEmpty()) {
        params.insert(QStringLiteral("message"), clipped(message, protocol::kMaxAgentMessage));
    }

    // Errors are deliberately ignored: notify must never disturb the agent.
    if (!client->call(protocol::method::kAgentNotify, params)) {
        return 0;
    }

    return 0;
}

int runNewTab(const QStringList& args)
{
    QJsonObject params;
    const qsizetype layoutFlag = args.indexOf(QLatin1String("--layout"));

    // A layout comes from the settings file, checked like `config check`
    // would; only that layout has to be valid.
    if (layoutFlag >= 0) {
        const QString id = args.value(layoutFlag + 1);

        if (id.isEmpty()) {
            printError(QStringLiteral("--layout needs a layout name"));
            return 2;
        }

        const auto text = config::readConfigText(config::configFilePath());

        if (!text) {
            printError(text.error());
            return 1;
        }

        const config::ParseResult settings = config::parseSettings(*text);
        const config::LayoutDefinition* layout = ctl::findLayout(settings.settings.layouts, id);

        if (layout == nullptr) {
            QStringList ids;

            for (const config::LayoutDefinition& candidate : settings.settings.layouts) {
                ids.append(candidate.id);
            }

            const QString known = ids.isEmpty() ? QStringLiteral("none are defined") : QStringLiteral("layouts: %1").arg(ids.join(QStringLiteral(", ")));
            printError(QStringLiteral("no usable layout “%1” in %2 (%3; `matutectl config check` shows problems)").arg(id, config::configFilePath(), known));
            return 1;
        }

        params = ctl::tabCreateParams(*layout);
    }

    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return 1;
    }

    auto result = client->call(protocol::method::kTabCreate, params);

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

int runInstallHooks(const QStringList& args, bool install)
{
    const char* name = install ? "install-hooks" : "uninstall-hooks";
    QString agent;
    QString settingsPath = defaultClaudeSettingsPath();
    bool yes = false;

    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString& arg = args.at(i);

        if (arg == QLatin1String("--yes") || arg == QLatin1String("-y")) {
            yes = true;
        } else if (arg == QLatin1String("--settings") && i + 1 < args.size()) {
            settingsPath = args.at(++i);
        } else if (agent.isEmpty() && !arg.startsWith(QLatin1Char('-'))) {
            agent = arg;
        } else {
            std::println(stderr, "matutectl {}: unexpected argument '{}'", name, arg.toStdString());
            return 2;
        }
    }

    if (agent != QLatin1String("claude")) {
        std::println(stderr, "matutectl {}: only 'claude' is supported (matutectl {} claude)", name, name);
        return 2;
    }

    const QStringList arguments = QCoreApplication::arguments();
    const QString self = invokedExecutablePath(arguments.value(0), QCoreApplication::applicationFilePath());
    auto plan = planClaudeHooks(install ? HookAction::Install : HookAction::Uninstall, settingsPath, self);

    if (!plan) {
        printError(plan.error());
        return 1;
    }

    if (!plan->hasChanges()) {
        if (install) {
            std::println("Matute's Claude Code hooks are already installed in {}.", settingsPath.toStdString());
        } else {
            std::println("No Matute hooks in {}.", settingsPath.toStdString());
        }

        return 0;
    }

    std::println("Claude Code settings: {}", settingsPath.toStdString());

    if (plan->writePath != QFileInfo(settingsPath).absoluteFilePath()) {
        std::println("  (a link to {})", plan->writePath.toStdString());
    }

    if (install) {
        std::println("Hook command: {}", plan->command.toStdString());
    }

    for (const QString& line : describeHookChanges(*plan)) {
        std::println("  {}", line.toStdString());
    }

    if (!yes) {
        std::print("Apply? [y/N] ");
        static_cast<void>(std::fflush(stdout));
        QFile in;
        QByteArray answer;

        if (in.open(stdin, QIODevice::ReadOnly)) {
            answer = in.readLine(64).trimmed().toLower();
        }

        // A piped answer is not echoed: end the prompt line ourselves.
        if (::isatty(STDIN_FILENO) == 0) {
            std::println();
        }

        if (answer != "y" && answer != "yes") {
            std::println("Nothing changed.");
            return 1;
        }
    }

    auto result = applyClaudeHooks(*plan);

    if (!result) {
        printError(result.error());
        return 1;
    }

    if (!result->backupPath.isEmpty()) {
        std::println("Backup: {}", result->backupPath.toStdString());
    }

    if (install) {
        std::println("Installed. Claude Code picks up the change by itself (hooks run in folders you have trusted).");
    } else {
        std::println("Removed.");
    }

    return 0;
}

int runConfig(const QStringList& args)
{
    const QString sub = args.value(0);

    if (sub == QLatin1String("path") && args.size() == 1) {
        std::println("{}", config::configFilePath().toStdString());
        return 0;
    }

    if (sub == QLatin1String("default") && args.size() == 1) {
        std::print("{}", config::buildReference().text.toStdString());
        return 0;
    }

    if (sub != QLatin1String("check") || args.size() > 2) {
        printError(QStringLiteral("usage: matutectl config check [PATH] | default | path"));
        return 2;
    }

    const QString path = args.size() == 2 ? args.at(1) : config::configFilePath();

    if (!QFileInfo::exists(path)) {
        std::println("{}: no settings file; every setting has its default.", path.toStdString());
        return 0;
    }

    const auto text = config::readConfigText(path);

    if (!text) {
        printError(text.error());
        return 1;
    }

    // Compiler-style lines, so editors can jump to them.
    const config::ParseResult result = config::parseSettings(*text);

    for (const config::Diagnostic& diagnostic : result.diagnostics) {
        const char* kind = "note";

        if (diagnostic.severity == config::Severity::Error) {
            kind = "error";
        } else if (diagnostic.severity == config::Severity::Warning) {
            kind = "warning";
        }

        std::println("{}:{}:{}: {}: {}", path.toStdString(), diagnostic.line, diagnostic.column, kind, diagnostic.message.toStdString());
    }

    const int errors = result.count(config::Severity::Error);
    const int warnings = result.count(config::Severity::Warning);

    if (errors > 0) {
        std::println("{} error(s), {} warning(s): Matute won't use this file until the errors are fixed.", errors, warnings);
        return 1;
    }

    if (warnings > 0) {
        std::println("{} warning(s): those lines are ignored, everything else applies.", warnings);
    } else {
        std::println("{}: OK", path.toStdString());
    }

    return 0;
}

namespace {

// What `matutectl web --on` / `--off` did about the running daemon.
enum class DaemonTold {
    Yes,
    // Nothing is running: nothing is served either.
    NoDaemon,
    // One is running but didn't take it (the reason was printed).
    Failed,
};

// Tells a running daemon to start or stop serving the web client now, the
// way a window does when it reads the settings file: without this the
// change would wait for the next window to connect.
DaemonTold tellDaemonAboutWeb(bool enabled, const config::Settings& settings)
{
    if (!QFile::exists(clientSocketPath())) {
        return DaemonTold::NoDaemon;
    }

    auto client = connectOrReport(kCommandTimeoutMs);

    if (!client) {
        return DaemonTold::Failed;
    }

    // Read-only goes with it: a page turned on from here must not be more
    // open than the settings file says.
    const QJsonObject params{
        {QStringLiteral("web_enabled"), enabled},
        {QStringLiteral("web_port"), settings.webPort},
        {QStringLiteral("web_read_only"), settings.webReadOnly},
    };

    if (auto result = client->call(protocol::method::kSessionConfigure, params); !result) {
        printError(result.error().message);
        return DaemonTold::Failed;
    }

    return DaemonTold::Yes;
}

// Writes web.enabled to the settings file, leaving the rest of it as it is.
std::expected<void, QString> writeWebEnabled(const QString& text, const config::Settings& settings, bool enabled)
{
    const config::SettingSpec* spec = config::findSetting(u"web", u"enabled");

    if (spec == nullptr) {
        return std::unexpected(QStringLiteral("this build has no web.enabled setting"));
    }

    config::Settings changed = settings;
    changed.webEnabled = enabled;
    const auto updated = config::setSetting(text.isEmpty() ? config::newFileTemplate() : text, *spec, changed);

    if (!updated) {
        return std::unexpected(QStringLiteral("can't change %1: %2").arg(config::configFilePath(), updated.error()));
    }

    return config::writeConfigText(config::configFilePath(), *updated);
}

// `matutectl web --off`: stops the page, takes it off the tailnet and
// writes the setting, each of them whether or not the others worked.
int turnWebOff(const QString& text, const config::Settings& settings)
{
    int status = 0;

    // The setting first: whatever else fails, the next window to connect
    // then turns the page off rather than back on.
    if (settings.webEnabled) {
        if (auto written = writeWebEnabled(text, settings, false); !written) {
            printError(written.error());
            status = 1;
        }
    }

    const DaemonTold told = tellDaemonAboutWeb(false, settings);

    if (told == DaemonTold::Failed) {
        std::println("The running daemon wasn't told: if it serves the page, it does until a Matute window");
        std::println("next connects to it (or it stops).");
        status = 1;
    } else if (status == 0) {
        std::println("The web client is off.");
    }

    const auto removed = stopServing(settings.webPort);

    if (!removed) {
        printError(QStringLiteral("the page could not be taken off your tailnet: %1").arg(removed.error()));
        std::println("`tailscale serve status` shows what Tailscale still forwards to port {}.", settings.webPort);
        return 1;
    }

    if (*removed > 0) {
        std::println("Taken off your tailnet (Tailscale no longer forwards to port {}).", settings.webPort);
    }

    return status;
}

} // namespace

int runWeb(const QStringList& args)
{
    const QString usage = QStringLiteral("usage: matutectl web [--on [--tailscale] | --off] [--new-token] [--qr] [--url ADDRESS]");
    bool on = false;
    bool off = false;
    bool share = false;
    bool renew = false;
    bool qr = false;
    std::optional<QString> given;

    for (qsizetype i = 0; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--on")) {
            on = true;
        } else if (args.at(i) == QLatin1String("--off")) {
            off = true;
        } else if (args.at(i) == QLatin1String("--tailscale")) {
            share = true;
        } else if (args.at(i) == QLatin1String("--new-token")) {
            renew = true;
        } else if (args.at(i) == QLatin1String("--qr")) {
            qr = true;
        } else if (args.at(i) == QLatin1String("--url") && i + 1 < args.size()) {
            given = pageAddress(args.at(++i));

            if (!given) {
                printError(QStringLiteral("--url takes the page's address, like https://machine.tailnet.ts.net"));
                return 2;
            }
        } else {
            printError(usage);
            return 2;
        }
    }

    // --off is on its own: there is nothing to show of a page that is off.
    if (off && (on || share || renew || qr || given)) {
        printError(usage);
        return 2;
    }

    if (!kHaveWebClient) {
        printError(QStringLiteral("this Matute was built without the web client (MATUTE_BUILD_WEB=OFF)"));
        return 1;
    }

    // The settings file says whether the daemon serves it, and where.
    const auto text = config::readConfigText(config::configFilePath());

    if (!text) {
        printError(text.error());
        return 1;
    }

    config::Settings settings = config::parseSettings(*text).settings;

    if (off) {
        return turnWebOff(*text, settings);
    }

    if (on && !settings.webEnabled) {
        if (auto written = writeWebEnabled(*text, settings, true); !written) {
            printError(written.error());
            return 1;
        }

        settings.webEnabled = true;
    }

    if (share && !settings.webEnabled) {
        printError(QStringLiteral("the web client is off: `matutectl web --on --tailscale` turns it on and puts it on your tailnet"));
        return 1;
    }

    if (on) {
        switch (tellDaemonAboutWeb(true, settings)) {
        case DaemonTold::Yes:
            std::println("The web client is on.");
            break;
        case DaemonTold::NoDaemon:
            std::println("The web client is on: the page is served once Matute runs.");
            break;
        case DaemonTold::Failed:
            std::println("The setting is written, but the running daemon wasn't told: the page is served once a");
            std::println("Matute window next connects to it.");
            break;
        }

        std::println();
    }

    if (share) {
        const auto address = startServing(settings.webPort);

        if (!address) {
            printError(QStringLiteral("the page could not be put on your tailnet: %1").arg(address.error()));
            return 1;
        }

        std::println("On your tailnet at {}", address->toStdString());
        std::println();
    }

    const auto token = renew ? createWebToken() : ensureWebToken();

    if (!token) {
        printError(token.error());
        return 1;
    }

    // Where other devices open it: the address given, else what Tailscale
    // serves this port at, if it does.
    const std::optional<QString> remote = given ? given : tailnetAddress(settings.webPort);
    const QString fragment = QStringLiteral("/#token=") + *token;

    if (renew) {
        std::println("New token made; browsers that had the old one are asked for it again (ones that are");
        std::println("connected now, within half a minute).");
        std::println();
    }

    if (remote) {
        std::println("Address:  {}", (*remote + fragment).toStdString());
        std::println("Here:     http://127.0.0.1:{}{}", settings.webPort, fragment.toStdString());
    } else {
        std::println("Address:  http://127.0.0.1:{}{}", settings.webPort, fragment.toStdString());
    }

    std::println("Token:    {}", token->toStdString());

    if (settings.webReadOnly) {
        std::println("Access:   read only (web.read_only): the page shows your panes but can't type into them");
    }

    std::println();

    if (!settings.webEnabled) {
        std::println("The web client is off. Turn it on with:");
        std::println();
        std::println("  matutectl web --on");
        std::println();
        std::println("(or Web Access in the Matute window's menu, or web.enabled = true in");
        std::println("{}).", config::configFilePath().toStdString());
        std::println();
    }

    if (!remote) {
        std::println("It is served on this computer only. To use it from your other devices, put it on");
        std::println("your tailnet (needs Tailscale with HTTPS enabled):");
        std::println();
        std::println("  matutectl web --on --tailscale --qr");
        std::println();
        std::println("That runs `{}` for you and draws the address", tailscaleCommandLine(serveStartArguments(settings.webPort)).toStdString());
        std::println("your devices open as a code for a phone's camera. `matutectl web --off` undoes both.");
        std::println();
    }

    if (qr && !remote) {
        printError(QStringLiteral("no address to make a code for: the page isn't on your tailnet yet (or pass --url ADDRESS)"));
        return 1;
    }

    if (qr) {
        const auto code = encodeQr(*remote + fragment);

        if (!code) {
            printError(code.error());
            return 1;
        }

        // The code holds the token: it opens the page signed in.
        std::println("Point a phone's camera at this (it holds the token, so mind who sees the screen):");
        std::println();
        std::print("{}", renderQr(*code).toStdString());
        std::println();
    }

    if (settings.webReadOnly) {
        std::println("Whoever has the token and can reach the page can read your panes: keep both to yourself.");
    } else {
        std::println("Whoever has the token and can reach the page can type into your panes: keep both");
        std::println("to yourself.");
    }

    return 0;
}

} // namespace matute::ctl
