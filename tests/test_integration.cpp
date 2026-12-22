// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Starts a real matuted (foreground) in a temporary runtime directory with a
// scripted shell, and drives it through matutectl and a raw protocol client.

#include "version.h"
#include "common/unique_fd.h"
#include "protocol/screen.h"
#include "test_client.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

// A client on a plain socket, for what TestClient can't do: write without
// ever reading, or connect and say nothing.
class RawClient {
public:
    // Connects to the daemon's socket; nothing is sent yet.
    bool connect(const QString& path)
    {
        const QByteArray name = path.toLocal8Bit();
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        m_fd.reset(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));

        if (!m_fd || static_cast<std::size_t>(name.size()) >= sizeof(address.sun_path)) {
            return false;
        }

        std::ranges::copy(name, std::begin(address.sun_path));

        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the sockets API takes a sockaddr*
        return ::connect(m_fd.get(), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0;
    }

    // Sends a request without waiting for its answer.
    bool request(matute::protocol::RpcId id, const QString& method, const QJsonObject& params)
    {
        const auto frame = matute::protocol::encodeFrame(matute::protocol::FrameKind::Json, matute::protocol::encodeRequest(id, method, params));
        const QByteArray bytes = frame.value_or(QByteArray());
        QByteArrayView rest = bytes;

        while (!rest.isEmpty()) {
            const ssize_t sent = ::send(m_fd.get(), rest.data(), static_cast<std::size_t>(rest.size()), MSG_NOSIGNAL);

            if (sent <= 0) {
                return false;
            }

            rest = rest.sliced(sent);
        }

        return frame.has_value();
    }

    // The next response (notifications skipped), or nullopt after timeoutMs.
    std::optional<matute::protocol::Response> response(int timeoutMs)
    {
        QDeadlineTimer deadline(timeoutMs);

        for (;;) {
            for (auto frame = m_decoder.next(); frame && *frame; frame = m_decoder.next()) {
                auto message = matute::protocol::parseMessage((*frame)->payload);

                if (auto* answer = message ? std::get_if<matute::protocol::Response>(&*message) : nullptr) {
                    return std::move(*answer);
                }
            }

            pollfd ready{m_fd.get(), POLLIN, 0};

            if (::poll(&ready, 1, static_cast<int>(deadline.remainingTime())) <= 0) {
                return std::nullopt;
            }

            std::array<char, 65536> buffer{};
            const ssize_t received = ::recv(m_fd.get(), buffer.data(), buffer.size(), 0);

            if (received <= 0) {
                return std::nullopt;
            }

            m_decoder.feed(QByteArrayView(buffer.data(), received));
        }
    }

    // Bytes received and not read yet.
    [[nodiscard]] int unread() const
    {
        int bytes = 0;
        return ::ioctl(m_fd.get(), FIONREAD, &bytes) == 0 ? bytes : 0;
    }

    // Waits up to timeoutMs for the daemon to close the connection, without
    // reading what it sent.
    [[nodiscard]] bool hungUp(int timeoutMs) const
    {
        pollfd ready{m_fd.get(), POLLRDHUP, 0};
        return ::poll(&ready, 1, timeoutMs) > 0 && (ready.revents & (POLLRDHUP | POLLHUP | POLLERR)) != 0;
    }

private:
    matute::UniqueFd m_fd;
    matute::protocol::FrameDecoder m_decoder;
};

QJsonObject helloParams(const QString& kind)
{
    return QJsonObject{
        {QStringLiteral("protocol_version"), matute::protocol::kProtocolVersion},
        {QStringLiteral("client"), kind},
    };
}

} // namespace

class TestIntegration : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void startsWithoutTabs();
    void newTabRunsShell();
    void sendTextReachesShell();
    void guiInputReachesShell();
    void mirrorsAttachBesideTheGui();
    void readOnlyMirrors();
    void mirrorMouseIsWheelOnly();
    void screenUpdates();
    void sessionConfigure();
    void webClientOnAndOff();
    void configCommands();
    void newTabFromLayout();
    void layoutPaneDirectoryGone();
    void subtabs();
    void selectionTextFollowsDroppedRows();
    void notifyUpdatesState();
    void notifyOutsideMatuteIsSilent();
    void leftoverClaudeHookDoesNothing();
    void programStatusDrivesTheAgentState();
    void sessionRestore();
    void shellExitClosesTab();
    void paneMetaNamesTheRunningProgram();
    void paneMetaTellsTheDirectory();
    void pasteThatDoesNotFitIsDroppedWhole();
    void attachSetsSessionEnvironment();
    void clientThatDoesNotReadIsDropped();
    void requestBurstIsAnsweredInOrder();
    void silentConnectionsAreClosed();
    void closingMirrorThatDoesNotReadIsDropped();
    void programEffectsAreThrottled();
    void daemonWithoutSocketExits();
    void secondDaemonExitsQuietly();
    void shutdownStopsDaemon();

private:
    struct Result {
        int exitCode = -1;
        QString out;
        QString err;
    };

    // Runs matutectl. `input` is written to its stdin, which is then closed
    // unless keepStdinOpen.
    Result ctl(const QStringList& args, const QProcessEnvironment& extra = {}, const QByteArray& input = {}, bool keepStdinOpen = false);

    // The agent object of the only pane in `list --json`.
    QJsonObject onlyPaneAgent();
    QJsonObject listJson();

    // Polls `dump` until it contains needle or the timeout expires.
    bool waitForDump(qint64 pane, const QString& needle, int timeoutMs = 10000);

    // Opens a tab whose pane printed 9000 lines (about 640 KB of
    // scrollback) and stays; returns its tab and pane, or 0s.
    std::pair<qint64, qint64> openBigPane(TestClient& client);

    [[nodiscard]] QString socketPath() const;

    QTemporaryDir m_dir;
    QProcess m_daemon;
    QProcessEnvironment m_env;
};

void TestIntegration::initTestCase()
{
    QVERIFY(m_dir.isValid());
    const QString runtime = m_dir.filePath(QStringLiteral("runtime"));
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(::chmod(runtime.toLocal8Bit().constData(), 0700) == 0);

    // A predictable "shell": prints a marker, then echoes lines until "exit".
    // "run <command>" also runs the command (layouts type real commands),
    // and "-c <command>" runs it in place of the loop (a layout's exec pane).
    const QString shell = m_dir.filePath(QStringLiteral("shell.sh"));
    QFile script(shell);
    QVERIFY(script.open(QIODevice::WriteOnly));

    script.write(
        "#!/bin/sh\n"
        "if [ \"$1\" = -c ]; then eval \"$2\"; exit; fi\n"
        "echo \"ready pane=$MATUTE_PANE_ID term=$TERM program=$TERM_PROGRAM\"\n"
        "while IFS= read -r line; do\n"
        "  if [ \"$line\" = exit ]; then exit 0; fi\n"
        "  echo \"got:$line\"\n"
        "  case \"$line\" in \"run \"*) eval \"${line#run }\" ;; esac\n"
        "done\n"
    );

    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    m_env = QProcessEnvironment::systemEnvironment();
    m_env.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), runtime);
    m_env.insert(QStringLiteral("MATUTE_SHELL"), shell);

    // The web client's token is made in the state directory: never the real one.
    m_env.insert(QStringLiteral("MATUTE_STATE_DIR"), m_dir.filePath(QStringLiteral("state")));

    m_env.remove(QStringLiteral("MATUTE_SOCKET"));
    m_env.remove(QStringLiteral("MATUTE_PANE_ID"));

    m_daemon.setProcessEnvironment(m_env);
    m_daemon.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    m_daemon.start(QStringLiteral(MATUTED_PATH), {});
    QVERIFY(m_daemon.waitForStarted());

    // Wait for the socket.
    QDeadlineTimer deadline(10000);

    while (!QFile::exists(runtime + QStringLiteral("/matuted.sock")) && !deadline.hasExpired()) {
        QThread::msleep(20);
    }

    QVERIFY(QFile::exists(runtime + QStringLiteral("/matuted.sock")));
    QCOMPARE(QFile::permissions(runtime + QStringLiteral("/matuted.sock")) & (QFile::ReadOther | QFile::ReadGroup), QFile::Permissions());
}

void TestIntegration::cleanupTestCase()
{
    if (m_daemon.state() != QProcess::NotRunning) {
        m_daemon.kill();
        m_daemon.waitForFinished();
    }
}

TestIntegration::Result TestIntegration::ctl(const QStringList& args, const QProcessEnvironment& extra, const QByteArray& input, bool keepStdinOpen)
{
    QProcess process;
    QProcessEnvironment env = m_env;

    for (const QString& key : extra.keys()) {
        env.insert(key, extra.value(key));
    }

    process.setProcessEnvironment(env);
    process.start(QStringLiteral(MATUTECTL_PATH), args);
    process.waitForStarted();
    process.write(input);

    if (!keepStdinOpen) {
        process.closeWriteChannel();
    }

    process.waitForFinished(15000);
    return Result{process.exitCode(), QString::fromUtf8(process.readAllStandardOutput()), QString::fromUtf8(process.readAllStandardError())};
}

QJsonObject TestIntegration::listJson()
{
    const Result result = ctl({QStringLiteral("list"), QStringLiteral("--json")});
    return QJsonDocument::fromJson(result.out.toUtf8()).object();
}

bool TestIntegration::waitForDump(qint64 pane, const QString& needle, int timeoutMs)
{
    QDeadlineTimer deadline(timeoutMs);

    while (!deadline.hasExpired()) {
        const Result result = ctl({QStringLiteral("dump"), QString::number(pane)});

        if (result.exitCode == 0 && result.out.contains(needle)) {
            return true;
        }

        QThread::msleep(50);
    }

    qWarning() << "last dump:" << ctl({QStringLiteral("dump"), QString::number(pane)}).out;
    return false;
}

std::pair<qint64, qint64> TestIntegration::openBigPane(TestClient& client)
{
    const QJsonObject layout{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("command"), QStringLiteral("i=0; while [ $i -lt 9000 ]; do echo \"line-$i-0123456789012345678901234567890123456789012345678901234567\"; i=$((i+1)); done; echo big-done; exec sleep 600")},
        {QStringLiteral("exec"), true},
    };

    const auto created = client.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), layout}});

    if (!created) {
        return {0, 0};
    }

    const qint64 pane = created->toObject().value(QLatin1String("pane")).toInteger();
    return waitForDump(pane, QStringLiteral("big-done"), 30000) ? std::pair{created->toObject().value(QLatin1String("tab")).toInteger(), pane} : std::pair<qint64, qint64>{0, 0};
}

void TestIntegration::startsWithoutTabs()
{
    const Result result = ctl({QStringLiteral("list")});
    QCOMPARE(result.exitCode, 0);
    QCOMPARE(result.out.trimmed(), QStringLiteral("no tabs"));
}

void TestIntegration::newTabRunsShell()
{
    const Result result = ctl({QStringLiteral("new-tab")});
    QCOMPARE(result.exitCode, 0);
    QCOMPARE(result.out.trimmed(), QStringLiteral("tab 2 pane 1"));
    QVERIFY(waitForDump(1, QStringLiteral("ready pane=1 term=xterm-256color program=matute")));

    const QJsonObject list = listJson();
    const QJsonArray tabs = list.value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray();
    QCOMPARE(tabs.size(), 1);
    QCOMPARE(tabs.at(0).toObject().value(QLatin1String("focused_pane")).toInt(), 1);
}

void TestIntegration::sendTextReachesShell()
{
    QCOMPARE(ctl({QStringLiteral("send-text"), QStringLiteral("1"), QStringLiteral("hello world\\n")}).exitCode, 0);
    QVERIFY(waitForDump(1, QStringLiteral("got:hello world")));
    QCOMPARE(ctl({QStringLiteral("send-text"), QStringLiteral("99"), QStringLiteral("x")}).exitCode, 1);
}

QString TestIntegration::socketPath() const
{
    return m_env.value(QStringLiteral("MATUTE_RUNTIME_DIR")) + QStringLiteral("/matuted.sock");
}

void TestIntegration::guiInputReachesShell()
{
    using namespace matute::protocol;
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());

    const QJsonObject size{
        {QStringLiteral("pane"), 1},
        {QStringLiteral("cols"), 40},
        {QStringLiteral("rows"), 10},
        {QStringLiteral("cell_width"), 9},
        {QStringLiteral("cell_height"), 18},
    };

    QVERIFY(gui.call(QStringLiteral("pane.resize"), size).has_value());

    // A connection that isn't attached can't type.
    TestClient other;
    QVERIFY(other.connect(socketPath(), QStringLiteral("ctl")));
    other.notify(QStringLiteral("pane.input.text"), TextInput{1, QStringLiteral("ignored\r")}.toJson(false));
    QThread::msleep(100);

    // IME-style text, then Enter as a key event.
    gui.notify(QStringLiteral("pane.input.text"), TextInput{1, QStringLiteral("typed")}.toJson(false));
    KeyInput enter;
    enter.pane = 1;
    enter.code = QStringLiteral("Enter");
    gui.notify(QStringLiteral("pane.input.key"), enter.toJson());
    QVERIFY(waitForDump(1, QStringLiteral("got:typed")));
    QVERIFY(!ctl({QStringLiteral("dump"), QString::number(1)}).out.contains(QStringLiteral("ignored")));

    // The echoed line can be read back as rows and as selection text.
    auto rows = gui.call(QStringLiteral("pane.read_rows"), ReadRowsRequest{1, 0, 200}.toJson());
    QVERIFY(rows.has_value());
    auto page = RowsPage::fromJson(rows->toObject(), 40);
    QVERIFY(page.has_value());
    std::optional<std::uint32_t> echoed;

    for (const Line& line : page->rows) {
        if (!line.runs.empty() && line.runs.front().text.startsWith(QLatin1String("got:typed"))) {
            echoed = line.y;
        }
    }

    QVERIFY(echoed.has_value());
    const SelectionRequest selection{1, ScreenPoint{0, *echoed}, ScreenPoint{39, *echoed}, false, std::nullopt};
    auto text = gui.call(QStringLiteral("pane.selection_text"), selection.toJson());
    QVERIFY(text.has_value());
    QCOMPARE(text->toObject().value(QLatin1String("text")).toString(), QStringLiteral("got:typed"));

    // Bad params are errors, not crashes.
    auto bad = gui.call(QStringLiteral("pane.read_rows"), QJsonObject{{QStringLiteral("pane"), 1}, {QStringLiteral("from"), 0}, {QStringLiteral("count"), 9999}});
    QVERIFY(!bad.has_value());
    QCOMPARE(bad.error().value(QLatin1String("code")).toInt(), -32602);
    gui.disconnect();
    other.disconnect();
}

void TestIntegration::mirrorsAttachBesideTheGui()
{
    using namespace matute::protocol;
    const QJsonObject watchPane{{QStringLiteral("panes"), QJsonArray{1}}};

    const auto isFull = [](const QJsonObject& update) {
        return update.value(QLatin1String("pane")).toInt() == 1 && update.value(QLatin1String("full")).toBool();
    };

    // True for an update whose rows hold the text (the test shell's echo).
    const auto shows = [](const QString& text) {
        return [text](const QJsonObject& update) {
            return QJsonDocument(update).toJson().contains(text.toUtf8());
        };
    };

    const auto type = [](TestClient& client, const QString& text) {
        client.notify(QStringLiteral("pane.input.text"), TextInput{1, text}.toJson(false));
        KeyInput enter;
        enter.pane = 1;
        enter.code = QStringLiteral("Enter");
        client.notify(QStringLiteral("pane.input.key"), enter.toJson());
    };

    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("screen.update"), isFull).has_value());

    // session.watch is a mirror's: a plain connection is refused.
    TestClient mirror;
    QVERIFY(mirror.connect(socketPath(), QStringLiteral("web")));
    auto early = mirror.call(QStringLiteral("session.watch"), watchPane);
    QVERIFY(!early.has_value());
    QCOMPARE(early.error().value(QLatin1String("code")).toInt(), -32005);

    // The mirror gets the same state as a GUI would, and nothing on screen
    // until it says which pane it shows.
    auto attached = mirror.call(QStringLiteral("session.attach"), {{QStringLiteral("mirror"), true}});
    QVERIFY(attached.has_value());
    QCOMPARE(attached->toObject().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray().size(), 1);
    QCOMPARE(attached->toObject().value(QLatin1String("panes")).toArray().size(), 1);
    QVERIFY(!mirror.waitForNotification(QStringLiteral("screen.update"), {}, 300).has_value());
    QVERIFY(mirror.call(QStringLiteral("session.watch"), watchPane).has_value());
    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), isFull).has_value());

    // Both are attached now: what the mirror types reaches the shell and
    // shows on both, and the GUI was not told it lost its place.
    type(mirror, QStringLiteral("from-mirror"));
    QVERIFY(waitForDump(1, QStringLiteral("got:from-mirror")));
    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:from-mirror"))).has_value());
    QVERIFY(gui.call(QStringLiteral("pane.info"), QJsonObject{{QStringLiteral("pane"), 1}}).has_value());

    for (const Notification& notification : gui.pending()) {
        QVERIFY(notification.method != QLatin1String("session.detached"));
    }

    QVERIFY(gui.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:from-mirror"))).has_value());
    type(gui, QStringLiteral("from-gui"));
    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:from-gui"))).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:from-gui"))).has_value());

    // The pane's size is the GUI's.
    const QJsonObject size{
        {QStringLiteral("pane"), 1},
        {QStringLiteral("cols"), 20},
        {QStringLiteral("rows"), 5},
    };

    auto resized = mirror.call(QStringLiteral("pane.resize"), size);
    QVERIFY(!resized.has_value());
    QCOMPARE(resized.error().value(QLatin1String("code")).toInt(), -32601);

    // So is the rest of the protocol: a mirror watches, reads and types.
    const QJsonObject firstTab{{QStringLiteral("tab"), 1}};

    const std::array<std::pair<QString, QJsonObject>, 5> refused = {{
        {QStringLiteral("tab.close"), firstTab},
        {QStringLiteral("tab.create"), {}},
        {QStringLiteral("session.configure"), {{QStringLiteral("web_read_only"), false}}},
        {QStringLiteral("session.list"), {}},
        {QStringLiteral("daemon.shutdown"), {}},
    }};

    for (const auto& [name, params] : refused) {
        auto answer = mirror.call(name, params);
        QVERIFY2(!answer.has_value(), qPrintable(name));
        QCOMPARE(answer.error().value(QLatin1String("code")).toInt(), -32601);
    }

    // It can't take the GUI's place to get around that either.
    auto promoted = mirror.call(QStringLiteral("session.attach"), {});
    QVERIFY(!promoted.has_value());
    QCOMPARE(promoted.error().value(QLatin1String("code")).toInt(), -32602);
    QVERIFY(gui.call(QStringLiteral("session.list"), {}).has_value());

    // A pane that doesn't exist is an error and changes nothing; watching
    // the same pane again starts over with a full snapshot.
    auto missing = mirror.call(QStringLiteral("session.watch"), QJsonObject{{QStringLiteral("panes"), QJsonArray{1, 999}}});
    QVERIFY(!missing.has_value());
    QCOMPARE(missing.error().value(QLatin1String("code")).toInt(), -32003);
    QVERIFY(mirror.call(QStringLiteral("session.watch"), watchPane).has_value());
    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), isFull).has_value());

    // Layout changes go to both.
    const auto named = [](const QJsonObject& layout) {
        return layout.value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("name")).toString() == QLatin1String("shared");
    };

    QVERIFY(gui.call(QStringLiteral("tab.rename"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("name"), QStringLiteral("shared")}}).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("layout.changed"), named).has_value());
    QVERIFY(mirror.waitForNotification(QStringLiteral("layout.changed"), named).has_value());
    QVERIFY(gui.call(QStringLiteral("tab.rename"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("name"), QString()}}).has_value());

    // So do colors; an unknown one is refused, "" goes back to automatic.
    const auto colored = [](const QJsonObject& layout) {
        return layout.value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("color")).toString() == QLatin1String("teal");
    };

    QVERIFY(gui.call(QStringLiteral("tab.set_color"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("color"), QStringLiteral("teal")}}).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("layout.changed"), colored).has_value());
    QVERIFY(mirror.waitForNotification(QStringLiteral("layout.changed"), colored).has_value());
    auto badColor = gui.call(QStringLiteral("tab.set_color"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("color"), QStringLiteral("Teal")}});
    QVERIFY(!badColor.has_value());
    QCOMPARE(badColor.error().value(QLatin1String("code")).toInt(), -32602);
    QVERIFY(gui.call(QStringLiteral("tab.set_color"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("color"), QString()}}).has_value());

    // And icons: one character; a name or blank is refused, "" is automatic.
    const auto withIcon = [](const QJsonObject& layout) {
        return layout.value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("icon")).toString() == QStringLiteral("\uF135");
    };

    QVERIFY(gui.call(QStringLiteral("tab.set_icon"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("icon"), QStringLiteral("\uF135")}}).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("layout.changed"), withIcon).has_value());
    QVERIFY(mirror.waitForNotification(QStringLiteral("layout.changed"), withIcon).has_value());

    for (const QString& bad : {QStringLiteral("md-rocket"), QStringLiteral(" ")}) {
        auto badIcon = gui.call(QStringLiteral("tab.set_icon"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("icon"), bad}});
        QVERIFY(!badIcon.has_value());
        QCOMPARE(badIcon.error().value(QLatin1String("code")).toInt(), -32602);
    }

    QVERIFY(gui.call(QStringLiteral("tab.set_icon"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("icon"), QString()}}).has_value());

    // And backgrounds: a short name the daemon keeps for the GUI; anything
    // else is refused, "" is the GUI's own again.
    const auto withBackground = [](const QJsonObject& layout) {
        return layout.value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("background")).toString() == QStringLiteral("mist");
    };

    QVERIFY(gui.call(QStringLiteral("tab.set_background"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("background"), QStringLiteral("mist")}}).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("layout.changed"), withBackground).has_value());
    auto badBackground = gui.call(QStringLiteral("tab.set_background"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("background"), QStringLiteral("Not A Name")}});
    QVERIFY(!badBackground.has_value());
    QCOMPARE(badBackground.error().value(QLatin1String("code")).toInt(), -32602);
    QVERIFY(gui.call(QStringLiteral("tab.set_background"), QJsonObject{{QStringLiteral("tab"), 2}, {QStringLiteral("background"), QString()}}).has_value());

    // Watching nothing stops the mirror's updates, not the GUI's.
    QVERIFY(mirror.call(QStringLiteral("session.watch"), QJsonObject{{QStringLiteral("panes"), QJsonArray()}}).has_value());

    // Whatever was on its way before that is not what this is about.
    mirror.waitForNotification(QStringLiteral("nothing"), {}, 200);

    type(gui, QStringLiteral("unwatched"));
    QVERIFY(gui.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:unwatched"))).has_value());
    QVERIFY(!mirror.waitForNotification(QStringLiteral("screen.update"), {}, 300).has_value());

    // A second GUI takes the first one's place; the mirror stays, and still
    // gets what it watches.
    TestClient second;
    QVERIFY(second.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(second.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("session.detached")).has_value());
    QVERIFY(mirror.call(QStringLiteral("session.watch"), watchPane).has_value());

    // A GUI that attaches with other colors changes them for the mirror too,
    // which is sent its panes again without any output.
    TerminalTheme theme;
    theme.foreground = Rgb{0x12, 0x34, 0x56};
    TestClient third;
    QVERIFY(third.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(third.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}, {QStringLiteral("theme"), theme.toJson()}}).has_value());
    QVERIFY(second.waitForNotification(QStringLiteral("session.detached")).has_value());

    const auto recolored = [&theme](const QJsonObject& json) {
        const auto update = ScreenUpdate::fromJson(json);
        return update && update->full && update->colors && update->colors->foreground == theme.foreground;
    };

    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), recolored).has_value());
    third.disconnect();
    QVERIFY(second.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    type(second, QStringLiteral("after-takeover"));
    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:after-takeover"))).has_value());

    for (const Notification& notification : mirror.pending()) {
        QVERIFY(notification.method != QLatin1String("session.detached"));
    }

    // The GUI that was taken over can't type any more; the mirror still can
    // once every GUI is gone.
    type(gui, QStringLiteral("too-late"));
    second.disconnect();
    gui.disconnect();
    type(mirror, QStringLiteral("alone"));
    QVERIFY(waitForDump(1, QStringLiteral("got:alone")));
    QVERIFY(!ctl({QStringLiteral("dump"), QString::number(1)}).out.contains(QStringLiteral("got:too-late")));
    mirror.disconnect();
}

// web.read_only: a mirror (the web client) still sees everything, but
// nothing it sends as input reaches a pane, while the window types as
// before. Changing the setting hangs up on the mirrors, which learn what
// they may do when they attach again.
void TestIntegration::readOnlyMirrors()
{
    using namespace matute::protocol;
    const QJsonObject watchPane{{QStringLiteral("panes"), QJsonArray{1}}};

    // True for an update whose rows hold the text (the test shell's echo).
    const auto shows = [](const QString& text) {
        return [text](const QJsonObject& update) {
            return QJsonDocument(update).toJson().contains(text.toUtf8());
        };
    };

    const auto type = [](TestClient& client, const QString& text) {
        client.notify(QStringLiteral("pane.input.text"), TextInput{1, text}.toJson(false));
        KeyInput enter;
        enter.pane = 1;
        enter.code = QStringLiteral("Enter");
        client.notify(QStringLiteral("pane.input.key"), enter.toJson());
    };

    const QJsonObject readOnly{
        {QStringLiteral("create_tab_if_empty"), false},
        {QStringLiteral("web_read_only"), true},
    };

    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), readOnly).has_value());

    // The mirror is told, and gets the screen like any other.
    TestClient mirror;
    QVERIFY(mirror.connect(socketPath(), QStringLiteral("web")));
    auto attached = mirror.call(QStringLiteral("session.attach"), {{QStringLiteral("mirror"), true}});
    QVERIFY(attached.has_value());
    QCOMPARE(attached->toObject().value(QLatin1String("read_only")).toBool(), true);
    QVERIFY(mirror.call(QStringLiteral("session.watch"), watchPane).has_value());

    // What it types and pastes goes nowhere; the window's line, typed
    // after it, arrives, and the mirror sees it.
    type(mirror, QStringLiteral("locked-out"));
    mirror.notify(QStringLiteral("pane.input.paste"), TextInput{1, QStringLiteral("locked-paste\n")}.toJson(true));
    type(gui, QStringLiteral("from-window"));
    QVERIFY(mirror.waitForNotification(QStringLiteral("screen.update"), shows(QStringLiteral("got:from-window"))).has_value());
    QVERIFY(waitForDump(1, QStringLiteral("got:from-window")));
    const QString screen = ctl({QStringLiteral("dump"), QStringLiteral("1")}).out;
    QVERIFY2(!screen.contains(QStringLiteral("locked-")), qPrintable(screen));

    // Reading is what it is for.
    const QJsonObject rows{{QStringLiteral("pane"), 1}, {QStringLiteral("from"), 0}, {QStringLiteral("count"), 1}};
    QVERIFY(mirror.call(QStringLiteral("pane.read_rows"), rows).has_value());

    // Not a yes or no: refused, and nothing changes.
    QVERIFY(!gui.call(QStringLiteral("session.configure"), {{QStringLiteral("web_read_only"), 3}}).has_value());
    QVERIFY(mirror.call(QStringLiteral("pane.read_rows"), rows).has_value());

    // Turned off: the mirror is hung up on, and the one that comes back may type.
    QVERIFY(gui.call(QStringLiteral("session.configure"), {{QStringLiteral("web_read_only"), false}}).has_value());
    QTest::qWait(300);
    QVERIFY(!mirror.call(QStringLiteral("pane.read_rows"), rows, 500).has_value());
    TestClient back;
    QVERIFY(back.connect(socketPath(), QStringLiteral("web")));
    attached = back.call(QStringLiteral("session.attach"), {{QStringLiteral("mirror"), true}});
    QVERIFY(attached.has_value());
    QCOMPARE(attached->toObject().value(QLatin1String("read_only")).toBool(), false);
    type(back, QStringLiteral("let-in"));
    QVERIFY(waitForDump(1, QStringLiteral("got:let-in")));
    back.disconnect();
    gui.disconnect();
}

// A mirror scrolls; it doesn't click in a program or report focus. The
// daemon holds it to that itself, not only matute-web (docs/web.md).
void TestIntegration::mirrorMouseIsWheelOnly()
{
    using namespace matute::protocol;
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    const QString out = m_dir.filePath(QStringLiteral("mouse-out"));

    // Raw and silent, with mouse reports (SGR) and focus reports on; what
    // the pane is sent lands in `out`.
    const QString command = QStringLiteral("stty raw -echo; printf '\\033[?1000h\\033[?1006h\\033[?1004harmed'; exec cat > '%1'").arg(out);

    const QJsonObject layout{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("command"), command},
        {QStringLiteral("exec"), true},
    };

    const auto created = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), layout}});
    QVERIFY(created.has_value());
    const qint64 tab = created->toObject().value(QLatin1String("tab")).toInteger();
    const auto pane = static_cast<PaneId>(created->toObject().value(QLatin1String("pane")).toInteger());
    QVERIFY(waitForDump(static_cast<qint64>(pane), QStringLiteral("armed")));

    TestClient mirror;
    QVERIFY(mirror.connect(socketPath(), QStringLiteral("web")));
    QVERIFY(mirror.call(QStringLiteral("session.attach"), {{QStringLiteral("mirror"), true}}).has_value());

    MouseInput click;
    click.pane = pane;
    click.button = MouseButton::Left;
    click.x = 1;
    click.y = 1;
    click.cells = true;
    MouseInput wheel = click;
    wheel.button = MouseButton::WheelUp;

    // In order on one connection: the click and the focus report are
    // handled (and dropped) before the wheel, which gets through.
    mirror.notify(QStringLiteral("pane.input.mouse"), click.toJson());
    mirror.notify(QStringLiteral("pane.input.focus"), FocusInput{pane, true}.toJson());
    mirror.notify(QStringLiteral("pane.input.mouse"), wheel.toJson());

    const auto received = [&out] {
        QFile file(out);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };

    QTRY_VERIFY_WITH_TIMEOUT(received().contains("\x1b[<64;"), 10000);
    QVERIFY2(!received().contains("\x1b[<0;"), received().toPercentEncoding().constData());
    QVERIFY2(!received().contains("\x1b[I"), received().toPercentEncoding().constData());

    // The window's focus report does arrive: the pane does take them.
    gui.notify(QStringLiteral("pane.input.focus"), FocusInput{pane, true}.toJson());
    QTRY_VERIFY_WITH_TIMEOUT(received().contains("\x1b[I"), 10000);
    mirror.disconnect();
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    gui.disconnect();
}

void TestIntegration::screenUpdates()
{
    using namespace matute::protocol;
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    TerminalTheme theme;
    theme.foreground = Rgb{0xd7, 0xda, 0xe0};
    theme.background = Rgb{0x0e, 0x10, 0x14};
    theme.cursor = Rgb{0xc8, 0xcc, 0xff};
    theme.palette.fill(Rgb{0x80, 0x80, 0x80});

    const QJsonObject attach{
        {QStringLiteral("theme"), theme.toJson()},
        {QStringLiteral("create_tab_if_empty"), false},
    };

    QVERIFY(gui.call(QStringLiteral("session.attach"), attach).has_value());

    // Decodes with the client's validation; fails the test on bad updates.
    const auto decode = [](const QJsonObject& json) {
        auto update = ScreenUpdate::fromJson(json);

        if (!update) {
            qWarning() << "invalid screen.update:" << update.error();
            return ScreenUpdate{};
        }

        return *update;
    };

    const auto showsText = [&decode](const QString& needle) {
        return [&decode, needle](const QJsonObject& json) {
            const ScreenUpdate update = decode(json);

            return std::ranges::any_of(update.lines, [&needle](const Line& line) {
                return std::ranges::any_of(line.runs, [&needle](const Run& run) {
                    return run.text.contains(needle);
                });
            });
        };
    };

    // Attach: a full snapshot with the client's colors.
    auto first = gui.waitForNotification(QStringLiteral("screen.update"));
    QVERIFY(first.has_value());
    ScreenUpdate snapshot = decode(*first);
    QCOMPARE(snapshot.pane, PaneId{1});
    QVERIFY(snapshot.full);
    QVERIFY(snapshot.colors.has_value());
    QCOMPARE(snapshot.colors->background, theme.background);

    // Resize: the next update is full and has the new size.
    const QJsonObject size{
        {QStringLiteral("pane"), 1},
        {QStringLiteral("cols"), 50},
        {QStringLiteral("rows"), 12},
        {QStringLiteral("cell_width"), 9},
        {QStringLiteral("cell_height"), 18},
    };

    QVERIFY(gui.call(QStringLiteral("pane.resize"), size).has_value());

    auto resized = gui.waitForNotification(QStringLiteral("screen.update"), [&decode](const QJsonObject& json) {
        return decode(json).cols == 50;
    });

    QVERIFY(resized.has_value());
    QVERIFY(decode(*resized).full);

    // Typing: an incremental update with the echoed line. On a cleared
    // screen: at the bottom of one that earlier tests filled the line would
    // scroll every row, and that is a full update. The escape goes in raw
    // (send-text) and the shell echoes it.
    QCOMPARE(ctl({QStringLiteral("send-text"), QStringLiteral("1"), QStringLiteral("\\e[2J\\e[Hcleared\\n")}).exitCode, 0);

    auto cleared = gui.waitForNotification(QStringLiteral("screen.update"), [&decode](const QJsonObject& json) {
        const ScreenUpdate update = decode(json);

        return std::ranges::any_of(update.lines, [](const Line& line) {
            return line.y == 0 && !line.runs.empty() && line.runs.front().text.startsWith(QLatin1String("cleared"));
        });
    });

    QVERIFY(cleared.has_value());
    gui.notify(QStringLiteral("pane.input.paste"), TextInput{1, QStringLiteral("abc\n")}.toJson(true));
    auto typed = gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:abc")));
    QVERIFY(typed.has_value());
    QVERIFY(!decode(*typed).full);

    // A burst of output is coalesced: at most about one update per flush
    // interval, however many lines the shell prints.
    QString burst;

    for (int i = 0; i < 2000; ++i) {
        burst.append(QStringLiteral("x\n"));
    }

    burst.append(QStringLiteral("burst-done\n"));
    int updates = 0;
    QElapsedTimer elapsed;
    elapsed.start();
    gui.notify(QStringLiteral("pane.input.paste"), TextInput{1, burst}.toJson(true));
    const auto burstDone = showsText(QStringLiteral("got:burst-done"));

    auto done = gui.waitForNotification(
        QStringLiteral("screen.update"),
        [&updates, &burstDone](const QJsonObject& json) {
            ++updates;
            return burstDone(json);
        },
        30000
    );

    QVERIFY(done.has_value());
    const qint64 maxUpdates = elapsed.elapsed() / 16 + 5;
    qInfo() << "burst:" << updates << "updates in" << elapsed.elapsed() << "ms";
    QVERIFY2(updates <= maxUpdates, qPrintable(QStringLiteral("%1 updates, at most %2 expected").arg(updates).arg(maxUpdates)));

    // Synchronized output holds the pane, but never longer than the safety
    // timeout. The escape goes in raw (send-text): pastes are sanitized.
    QCOMPARE(ctl({QStringLiteral("send-text"), QStringLiteral("1"), QStringLiteral("\\e[?2026h\\n")}).exitCode, 0);
    QThread::msleep(100);
    gui.waitForNotification(QStringLiteral("no.such.notification"), {}, 50);
    gui.notify(QStringLiteral("pane.input.paste"), TextInput{1, QStringLiteral("held\n")}.toJson(true));
    QVERIFY(!gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:held")), 400).has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:held")), 3000).has_value());
    QCOMPARE(ctl({QStringLiteral("send-text"), QStringLiteral("1"), QStringLiteral("\\e[?2026l\\n")}).exitCode, 0);

    // Only the active tab is sent; a tab that becomes visible gets a full snapshot.
    auto created = gui.call(QStringLiteral("tab.create"), {});
    QVERIFY(created.has_value());
    const auto newPane = static_cast<PaneId>(created->toObject().value(QLatin1String("pane")).toInteger());
    const auto originalTab = created->toObject().value(QLatin1String("tab")).toInteger();

    auto newSnapshot = gui.waitForNotification(QStringLiteral("screen.update"), [&decode, newPane](const QJsonObject& json) {
        return decode(json).pane == newPane;
    });

    QVERIFY(newSnapshot.has_value());
    QVERIFY(decode(*newSnapshot).full);
    gui.notify(QStringLiteral("pane.input.paste"), TextInput{1, QStringLiteral("while-hidden\n")}.toJson(true));
    QVERIFY(waitForDump(1, QStringLiteral("got:while-hidden")));
    QVERIFY(!gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:while-hidden")), 200).has_value());

    // The GUI may watch a pane of another tab as well (the tab peek): a full
    // snapshot at once, then its output, until it stops watching.
    const QJsonObject watchFirst{{QStringLiteral("panes"), QJsonArray{1}}};
    QVERIFY(gui.call(QStringLiteral("session.watch"), watchFirst).has_value());
    auto peeked = gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:while-hidden")));
    QVERIFY(peeked.has_value());
    QVERIFY(decode(*peeked).full);
    gui.notify(QStringLiteral("pane.input.paste"), TextInput{1, QStringLiteral("while-peeked\n")}.toJson(true));
    QVERIFY(gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:while-peeked"))).has_value());
    QVERIFY(gui.call(QStringLiteral("session.watch"), {{QStringLiteral("panes"), QJsonArray()}}).has_value());
    gui.notify(QStringLiteral("pane.input.paste"), TextInput{1, QStringLiteral("after-peek\n")}.toJson(true));
    QVERIFY(waitForDump(1, QStringLiteral("got:after-peek")));
    QVERIFY(!gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:after-peek")), 200).has_value());

    // The first tab's id: the one in the layout that isn't the new tab.
    const QJsonArray tabs = listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray();
    qint64 firstTab = 0;

    for (const auto& tab : tabs) {
        if (tab.toObject().value(QLatin1String("id")).toInteger() != originalTab) {
            firstTab = tab.toObject().value(QLatin1String("id")).toInteger();
        }
    }

    QVERIFY(gui.call(QStringLiteral("tab.activate"), {{QStringLiteral("tab"), firstTab}}).has_value());
    auto shown = gui.waitForNotification(QStringLiteral("screen.update"), showsText(QStringLiteral("got:while-hidden")));
    QVERIFY(shown.has_value());
    QVERIFY(decode(*shown).full);
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), originalTab}}).has_value());

    // New colors (session.configure) reach the client at once as a full
    // snapshot, though the pane printed nothing.
    theme.background = Rgb{0x28, 0x2a, 0x36};
    QVERIFY(gui.call(QStringLiteral("session.configure"), {{QStringLiteral("theme"), theme.toJson()}}).has_value());

    auto recolored = gui.waitForNotification(QStringLiteral("screen.update"), [&decode, &theme](const QJsonObject& json) {
        const ScreenUpdate update = decode(json);
        return update.pane == PaneId{1} && update.full && update.colors && update.colors->background == theme.background;
    });

    QVERIFY(recolored.has_value());

    // Attaching again on the same connection also starts with a full snapshot,
    // though nothing changed on screen.
    QVERIFY(gui.call(QStringLiteral("session.attach"), attach).has_value());

    auto reattached = gui.waitForNotification(QStringLiteral("screen.update"), [&decode](const QJsonObject& json) {
        const ScreenUpdate update = decode(json);
        return update.pane == PaneId{1} && update.full;
    });

    QVERIFY(reattached.has_value());
    gui.disconnect();
}

void TestIntegration::sessionConfigure()
{
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));

    // Every field is optional; the values apply to panes created later
    // (later tests' panes: $MATUTE_SHELL still wins over the shell).
    QVERIFY(gui.call(QStringLiteral("session.configure"), {}).has_value());

    const QJsonObject settings{
        {QStringLiteral("shell"), QStringLiteral("/bin/sh")},
        {QStringLiteral("scrollback_lines"), 2000},
    };

    QVERIFY(gui.call(QStringLiteral("session.configure"), settings).has_value());

    // Out of range or the wrong type: refused.
    QVERIFY(!gui.call(QStringLiteral("session.configure"), {{QStringLiteral("scrollback_lines"), -1}}).has_value());
    QVERIFY(!gui.call(QStringLiteral("session.configure"), {{QStringLiteral("scrollback_lines"), 2'000'000}}).has_value());
    QVERIFY(!gui.call(QStringLiteral("session.configure"), {{QStringLiteral("shell"), 3}}).has_value());
    QVERIFY(!gui.call(QStringLiteral("session.configure"), {{QStringLiteral("theme"), QJsonObject{}}}).has_value());
}

// The web client's switch (docs/web.md): `matutectl web --on` / `--off` and
// a window's settings start and stop matute-web, a page left on outlives the
// window, and Tailscale is only ever asked about the page's own forward. A
// script stands in for tailscale ($MATUTE_TAILSCALE).
void TestIntegration::webClientOnAndOff()
{
    if (MATUTE_BUILD_WEB == 0) {
        QSKIP("built without the web client (MATUTE_BUILD_WEB=OFF)");
    }

    // A port nothing listens on.
    QTcpServer probe;
    QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
    const int port = probe.serverPort();
    probe.close();

    const auto serving = [port] {
        QTcpSocket socket;
        socket.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port));
        return socket.waitForConnected(500);
    };

    const QString configPath = m_dir.filePath(QStringLiteral("web-config/matute/config.toml"));
    QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly));
    config.write(QStringLiteral("# mine\nweb.port = %1\n").arg(port).toUtf8());
    config.close();

    const auto configText = [&configPath] {
        QFile file(configPath);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    };

    // The stand-in keeps "the forward" as a file holding the port it leads
    // to, and logs what it was asked.
    const QString forwardPath = m_dir.filePath(QStringLiteral("tailscale-forward"));
    const QString logPath = m_dir.filePath(QStringLiteral("tailscale-log"));
    const QString tailscale = m_dir.filePath(QStringLiteral("tailscale.sh"));
    QFile script(tailscale);
    QVERIFY(script.open(QIODevice::WriteOnly));

    script.write(
        QStringLiteral(
            "#!/bin/sh\n"
            "echo \"$*\" >> '%1'\n"
            "case \"$*\" in\n"
            "  'serve status --json')\n"
            "    if [ -f '%2' ]; then\n"
            "      printf '{\"TCP\":{\"443\":{\"HTTPS\":true}},\"Web\":{\"desk.tail1234.ts.net:443\":'\n"
            "      printf '{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:%s\"}}}}}\\n' \"$(cat '%2')\"\n"
            "    else echo '{}'; fi ;;\n"
            "  'serve --bg '*) echo \"$3\" > '%2' ;;\n"
            "  'serve --https=443 off') rm '%2' ;;\n"
            "  *) echo \"unexpected: $*\" >&2; exit 2 ;;\n"
            "esac\n"
        )
            .arg(logPath, forwardPath)
            .toUtf8()
    );

    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    const auto asked = [&logPath](const QString& command) {
        QFile file(logPath);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split(QLatin1Char('\n')).count(command) : 0;
    };

    QProcessEnvironment env;
    env.insert(QStringLiteral("MATUTE_CONFIG_DIR"), m_dir.filePath(QStringLiteral("web-config")));
    env.insert(QStringLiteral("MATUTE_TAILSCALE"), tailscale);
    const QString startCommand = QStringLiteral("serve --bg %1").arg(port);
    const QString stopCommand = QStringLiteral("serve --https=443 off");

    // Off, as it starts: nothing listens, and printing the address starts nothing.
    QVERIFY(!serving());
    Result result = ctl({QStringLiteral("web")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.contains(QStringLiteral("The web client is off")));
    QVERIFY(!serving());

    // --on: the setting, and the running daemon without a window to tell it.
    result = ctl({QStringLiteral("web"), QStringLiteral("--on")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(configText().contains(QStringLiteral("web.enabled = true")));
    QVERIFY(configText().startsWith(QStringLiteral("# mine\n")));
    QTRY_VERIFY_WITH_TIMEOUT(serving(), 10000);
    QCOMPARE(asked(startCommand), 0);

    // --tailscale: one `tailscale serve --bg PORT`, and its address printed.
    result = ctl({QStringLiteral("web"), QStringLiteral("--tailscale")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY2(result.out.contains(QStringLiteral("https://desk.tail1234.ts.net/#token=")), qPrintable(result.out));
    QCOMPARE(asked(startCommand), 1);

    // Again: it is there already, so Tailscale isn't asked a second time.
    result = ctl({QStringLiteral("web"), QStringLiteral("--tailscale")}, env);
    QCOMPARE(result.exitCode, 0);
    QCOMPARE(asked(startCommand), 1);

    // --off: the setting, the page and the forward.
    result = ctl({QStringLiteral("web"), QStringLiteral("--off")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(configText().contains(QStringLiteral("web.enabled = false")));
    QVERIFY(!configText().contains(QStringLiteral("web.enabled = true")));
    QCOMPARE(asked(stopCommand), 1);
    QVERIFY(!QFile::exists(forwardPath));
    QTRY_VERIFY_WITH_TIMEOUT(!serving(), 10000);

    // --off shows nothing, so it takes no other option.
    QCOMPARE(ctl({QStringLiteral("web"), QStringLiteral("--off"), QStringLiteral("--qr")}, env).exitCode, 2);

    // Off, there is nothing to put on the tailnet.
    result = ctl({QStringLiteral("web"), QStringLiteral("--tailscale")}, env);
    QCOMPARE(result.exitCode, 1);
    QCOMPARE(asked(startCommand), 1);

    // Something else at the tailnet address: not replaced when turning on,
    // not removed when turning off.
    QFile other(forwardPath);
    QVERIFY(other.open(QIODevice::WriteOnly));
    other.write("3000\n");
    other.close();
    result = ctl({QStringLiteral("web"), QStringLiteral("--on"), QStringLiteral("--tailscale")}, env);
    QCOMPARE(result.exitCode, 1);
    QVERIFY2(result.err.contains(QStringLiteral("already serves something else")), qPrintable(result.err));
    QCOMPARE(asked(startCommand), 1);
    QTRY_VERIFY_WITH_TIMEOUT(serving(), 10000);
    result = ctl({QStringLiteral("web"), QStringLiteral("--off")}, env);
    QCOMPARE(result.exitCode, 0);
    QCOMPARE(asked(stopCommand), 1);
    QVERIFY(QFile::exists(forwardPath));
    QTRY_VERIFY_WITH_TIMEOUT(!serving(), 10000);

    // A window's settings do the same, and the page it turned on stays when
    // the window goes: only a setting (or the daemon's end) stops it.
    const QJsonObject on{{QStringLiteral("web_enabled"), true}, {QStringLiteral("web_port"), port}};
    const QJsonObject off{{QStringLiteral("web_enabled"), false}, {QStringLiteral("web_port"), port}};
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.configure"), on).has_value());
    QTRY_VERIFY_WITH_TIMEOUT(serving(), 10000);
    gui.disconnect();
    QTest::qWait(300);
    QVERIFY(serving());

    // Settings that don't mention it leave it as it is.
    TestClient again;
    QVERIFY(again.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(again.call(QStringLiteral("session.configure"), {{QStringLiteral("scrollback_lines"), 2000}}).has_value());
    QTest::qWait(300);
    QVERIFY(serving());
    QVERIFY(again.call(QStringLiteral("session.configure"), off).has_value());
    QTRY_VERIFY_WITH_TIMEOUT(!serving(), 10000);
    again.disconnect();
}

// A layout pane whose directory is gone starts in the tab's directory. The
// child falls back on its own: the daemon never stats the path (a dead
// network mount would hang it, e.g. a restored tab's directory).
void TestIntegration::layoutPaneDirectoryGone()
{
    QProcessEnvironment env;
    env.insert(QStringLiteral("MATUTE_CONFIG_DIR"), m_dir.filePath(QStringLiteral("gone-config")));
    const QString path = m_dir.filePath(QStringLiteral("gone-config/matute/config.toml"));
    const QString work = m_dir.filePath(QStringLiteral("gone-work"));
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QVERIFY(QDir().mkpath(work));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));

    file.write(QStringLiteral("[layouts.gone]\n"
                              "shape = \"here | there\"\n"
                              "cwd = \"%1\"\n"
                              "\n"
                              "[layouts.gone.panes]\n"
                              "there = { cwd = \"missing\", command = \"pwd > ran-in\", exec = true }\n")
                   .arg(work)
                   .toUtf8());

    file.close();
    const Result result = ctl({QStringLiteral("new-tab"), QStringLiteral("--layout"), QStringLiteral("gone")}, env);
    QCOMPARE(result.exitCode, 0);
    const QStringList words = result.out.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QCOMPARE(words.size(), 4);
    const qint64 tabId = words.at(1).toLongLong();

    // Written in the tab's directory, not in $HOME. Read afresh each try:
    // the redirection makes the file before pwd writes to it.
    const auto ranIn = [&work] {
        QFile ran(work + QStringLiteral("/ran-in"));
        return ran.open(QIODevice::ReadOnly) ? QString::fromUtf8(ran.readAll()).trimmed() : QString();
    };

    QTRY_COMPARE(ranIn(), work);

    // The tab's directory, when given, is absolute.
    TestClient client;
    QVERIFY(client.connect(socketPath(), QStringLiteral("ctl")));
    QVERIFY(!client.call(QStringLiteral("tab.create"), {{QStringLiteral("cwd"), QStringLiteral("gone-work")}}).has_value());
    QVERIFY(client.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tabId}}).has_value());
    client.disconnect();
}

// `matutectl new-tab --layout` builds the tab from config.toml in one
// tab.create: the split tree and ratios, the tab name, the focused pane,
// each pane's directory and its command typed into the shell.
void TestIntegration::newTabFromLayout()
{
    QProcessEnvironment env;
    env.insert(QStringLiteral("MATUTE_CONFIG_DIR"), m_dir.filePath(QStringLiteral("layout-config")));
    const QString path = m_dir.filePath(QStringLiteral("layout-config/matute/config.toml"));
    const QString work = m_dir.filePath(QStringLiteral("work"));
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QVERIFY(QDir().mkpath(work + QStringLiteral("/sub")));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));

    file.write(QStringLiteral("[layouts.dev]\n"
                              "shape = \"top:60 / (left | right | _ | held | once)\"\n"
                              "name = \"dev tab\"\n"
                              "color = \"orange\"\n"
                              "icon = \"rocket\"\n"
                              "cwd = \"%1\"\n"
                              "focus = \"right\"\n"
                              "\n"
                              "[layouts.dev.panes]\n"
                              "top = { command = [\"run echo layout-$((40 + 2))\", \"run echo second-$((1 + 1))\"] }\n"
                              "right = { cwd = \"sub\", command = \"run pwd\" }\n"
                              "held = { command = \"echo held-out; exit 3\", exec = true, hold = true }\n"
                              "once = { cwd = \"sub\", command = \"pwd > exec-ran\", exec = true }\n")
                   .arg(work)
                   .toUtf8());

    file.close();

    // An unknown name lists the ones there are.
    Result result = ctl({QStringLiteral("new-tab"), QStringLiteral("--layout"), QStringLiteral("nope")}, env);
    QCOMPARE(result.exitCode, 1);
    QVERIFY2(result.err.contains(QStringLiteral("layouts: dev")), qPrintable(result.err));

    result = ctl({QStringLiteral("new-tab"), QStringLiteral("--layout"), QStringLiteral("dev")}, env);
    QCOMPARE(result.exitCode, 0);
    const QStringList words = result.out.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    QCOMPARE(words.size(), 4);
    const qint64 tabId = words.at(1).toLongLong();
    const qint64 reported = words.at(3).toLongLong();
    QJsonObject tab;

    for (const auto& value : listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray()) {
        if (value.toObject().value(QLatin1String("id")).toInteger() == tabId) {
            tab = value.toObject();
        }
    }

    QCOMPARE(tab.value(QLatin1String("name")).toString(), QStringLiteral("dev tab"));
    QVERIFY(tab.value(QLatin1String("custom_name")).toBool());
    QCOMPARE(tab.value(QLatin1String("color")).toString(), QStringLiteral("orange"));
    QCOMPARE(tab.value(QLatin1String("icon")).toString(), QStringLiteral("\U000F0463"));

    // A 60/40 stack over a row (the exec pane may already be gone from it).
    const QJsonObject root = tab.value(QLatin1String("root")).toObject();
    QCOMPARE(root.value(QLatin1String("orientation")).toString(), QStringLiteral("vertical"));
    QVERIFY(std::abs(root.value(QLatin1String("ratios")).toArray().at(0).toDouble() - 0.6) < 1e-6);

    // The layout's shares are kept as what a divider double-click resets to.
    QVERIFY(std::abs(root.value(QLatin1String("default_ratios")).toArray().at(0).toDouble() - 0.6) < 1e-6);
    const QJsonObject row = root.value(QLatin1String("children")).toArray().at(1).toObject();
    QCOMPARE(row.value(QLatin1String("orientation")).toString(), QStringLiteral("horizontal"));
    QVERIFY(row.value(QLatin1String("children")).toArray().size() >= 3);
    const qint64 top = root.value(QLatin1String("children")).toArray().at(0).toObject().value(QLatin1String("pane")).toInteger();
    const qint64 held = row.value(QLatin1String("children")).toArray().at(3).toObject().value(QLatin1String("pane")).toInteger();
    const qint64 right = row.value(QLatin1String("children")).toArray().at(1).toObject().value(QLatin1String("pane")).toInteger();

    // The focus is on "right", and the reply names it.
    QCOMPARE(tab.value(QLatin1String("focused_pane")).toInteger(), right);
    QCOMPARE(reported, right);

    // Commands ran in their shells, in their directories.
    QVERIFY(waitForDump(top, QStringLiteral("layout-42")));
    QVERIFY(waitForDump(top, QStringLiteral("second-2")));
    QVERIFY(waitForDump(right, work + QStringLiteral("/sub")));

    // The exec pane ran its command instead of a shell, in its directory,
    // and closed with it: four panes are left in the row.
    QTRY_VERIFY(QFile::exists(work + QStringLiteral("/sub/exec-ran")));
    QFile ran(work + QStringLiteral("/sub/exec-ran"));
    QVERIFY(ran.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(ran.readAll()).trimmed(), work + QStringLiteral("/sub"));

    const auto rowSize = [this, tabId] {
        for (const auto& value : listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray()) {
            if (value.toObject().value(QLatin1String("id")).toInteger() == tabId) {
                const QJsonArray halves = value.toObject().value(QLatin1String("root")).toObject().value(QLatin1String("children")).toArray();
                return halves.at(1).toObject().value(QLatin1String("children")).toArray().size();
            }
        }

        return qsizetype{-1};
    };

    QTRY_COMPARE(rowSize(), qsizetype{4});

    // The held pane outlives its command, showing its output and status;
    // typing doesn't close it, Enter does.
    QVERIFY(waitForDump(held, QStringLiteral("held-out")));
    QVERIFY(waitForDump(held, QStringLiteral("Command exited with status 3")));

    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));

    // Only the attached GUI may type into panes.
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());

    matute::protocol::KeyInput key;
    key.pane = static_cast<matute::protocol::PaneId>(held);
    key.code = QStringLiteral("KeyX");
    key.text = QStringLiteral("x");
    gui.notify(QStringLiteral("pane.input.key"), key.toJson());

    // Still there after the "x", and with nothing left running a close
    // needs no confirmation.
    const auto heldInfo = gui.call(QStringLiteral("pane.info"), {{QStringLiteral("pane"), held}});
    QVERIFY(heldInfo.has_value());
    QVERIFY(heldInfo->toObject().value(QLatin1String("fg_is_shell")).toBool());

    key.code = QStringLiteral("Enter");
    key.text.clear();
    gui.notify(QStringLiteral("pane.input.key"), key.toJson());
    QTRY_COMPARE(rowSize(), qsizetype{3});
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tabId}}).has_value());
    gui.disconnect();
}

// A copy whose row numbers lag behind rows the daemon dropped off a full
// scrollback meanwhile (heavy output between the GUI's last screen update and
// the request) still gets the text the user selected.
// Subtabs: created under a tab, kept right after it, moved among their
// siblings, taken out of and put into a group, and promoted when the tab
// heading the group closes.
void TestIntegration::subtabs()
{
    // Each tab as {id, parent}, in order.
    const auto tabs = [this] {
        QList<std::pair<qint64, qint64>> out;

        for (const auto& value : listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray()) {
            const QJsonObject tab = value.toObject();
            out.append({tab.value(QLatin1String("id")).toInteger(), tab.value(QLatin1String("parent")).toInteger()});
        }

        return out;
    };

    // "tab <id> pane <id>".
    const auto newTab = [this](const QStringList& extra) {
        const Result created = ctl(QStringList{QStringLiteral("new-tab")} + extra);
        return created.exitCode == 0 ? created.out.trimmed().section(QLatin1Char(' '), 1, 1).toLongLong() : 0;
    };

    using Tabs = QList<std::pair<qint64, qint64>>;
    const Tabs before = tabs();
    QVERIFY(!before.isEmpty());
    const qint64 activeBefore = listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("active_tab")).toInteger();
    const qint64 head = newTab({});
    const qint64 first = newTab({QStringLiteral("--subtab-of"), QString::number(head)});
    const qint64 lone = newTab({});

    // Under a subtab is under its parent; the group stays together, before
    // the tab made after it.
    const qint64 second = newTab({QStringLiteral("--subtab-of"), QString::number(first)});
    QVERIFY(head != 0 && first != 0 && lone != 0 && second != 0);
    QCOMPARE(tabs().mid(before.size()), (Tabs{{head, 0}, {first, head}, {second, head}, {lone, 0}}));
    QCOMPARE(ctl({QStringLiteral("new-tab"), QStringLiteral("--subtab-of"), QStringLiteral("999999")}).exitCode, 1);
    QCOMPARE(ctl({QStringLiteral("new-tab"), QStringLiteral("--subtab-of"), QStringLiteral("x")}).exitCode, 2);
    QVERIFY(ctl({QStringLiteral("list")}).out.contains(QStringLiteral("[subtab of %1]").arg(head)));

    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());

    const auto move = [&gui](qint64 tab, int index) {
        return gui.call(QStringLiteral("tab.move"), {{QStringLiteral("tab"), tab}, {QStringLiteral("index"), index}}).has_value();
    };

    const auto setParent = [&gui](qint64 tab, qint64 parent) {
        return gui.call(QStringLiteral("tab.set_parent"), {{QStringLiteral("tab"), tab}, {QStringLiteral("parent"), parent}}).has_value();
    };

    // tab.move counts siblings: a subtab among its group's, the tab heading
    // a group (with its subtabs) among the tabs that aren't subtabs.
    QVERIFY(move(second, 0));
    QCOMPARE(tabs().mid(before.size()), (Tabs{{head, 0}, {second, head}, {first, head}, {lone, 0}}));
    QVERIFY(move(head, 1000));
    QCOMPARE(tabs().mid(before.size()), (Tabs{{lone, 0}, {head, 0}, {second, head}, {first, head}}));
    QVERIFY(move(head, 0));
    QCOMPARE(tabs().mid(0, 3), (Tabs{{head, 0}, {second, head}, {first, head}}));

    // Out of the group (placed after it) and back in; a tab with subtabs
    // brings them along, and nothing goes under itself.
    QVERIFY(setParent(second, 0));
    QCOMPARE(tabs().mid(0, 3), (Tabs{{head, 0}, {first, head}, {second, 0}}));
    QVERIFY(setParent(first, second));
    QCOMPARE(tabs().mid(0, 3), (Tabs{{head, 0}, {second, 0}, {first, second}}));
    QVERIFY(setParent(second, head));
    QCOMPARE(tabs().mid(0, 3), (Tabs{{head, 0}, {second, head}, {first, head}}));
    QVERIFY(setParent(head, second));
    QCOMPARE(tabs().mid(0, 3), (Tabs{{head, 0}, {second, head}, {first, head}}));
    QVERIFY(!setParent(first, 999999));

    // tab.set_collapsed folds the group a tab is in (kept by the tab heading
    // it); a tab joining the group unfolds it.
    const auto collapsed = [this](qint64 tab) {
        for (const auto& value : listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray()) {
            if (value.toObject().value(QLatin1String("id")).toInteger() == tab) {
                return value.toObject().value(QLatin1String("collapsed")).toBool();
            }
        }

        return false;
    };

    const auto setCollapsed = [&gui](qint64 tab, bool on) {
        return gui.call(QStringLiteral("tab.set_collapsed"), {{QStringLiteral("tab"), tab}, {QStringLiteral("collapsed"), on}}).has_value();
    };

    QVERIFY(!collapsed(head));
    QVERIFY(setCollapsed(first, true));
    QVERIFY(collapsed(head));
    QVERIFY(!collapsed(first));
    QVERIFY(setCollapsed(head, false));
    QVERIFY(!collapsed(head));
    QVERIFY(setCollapsed(head, true));
    QVERIFY(setParent(lone, head));
    QVERIFY(!collapsed(head));
    QVERIFY(setParent(lone, 0));
    QCOMPARE(tabs().mid(0, 4), (Tabs{{head, 0}, {second, head}, {first, head}, {lone, 0}}));
    QVERIFY(!setCollapsed(999999, true));

    // tab.promote: a subtab trades places with the tab heading its group,
    // which keeps its folding; the active tab stays, and a tab that isn't a
    // subtab is left alone.
    const auto promote = [&gui](qint64 tab) {
        return gui.call(QStringLiteral("tab.promote"), {{QStringLiteral("tab"), tab}}).has_value();
    };

    const qint64 activeThen = listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("active_tab")).toInteger();
    QVERIFY(setCollapsed(head, true));
    QVERIFY(promote(first));
    QCOMPARE(tabs().mid(0, 4), (Tabs{{first, 0}, {second, first}, {head, first}, {lone, 0}}));
    QVERIFY(collapsed(first));
    QVERIFY(!collapsed(head));
    QCOMPARE(listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("active_tab")).toInteger(), activeThen);
    QVERIFY(promote(first));
    QVERIFY(promote(lone));
    QCOMPARE(tabs().mid(0, 4), (Tabs{{first, 0}, {second, first}, {head, first}, {lone, 0}}));
    QVERIFY(promote(head));
    QVERIFY(setCollapsed(head, false));
    QCOMPARE(tabs().mid(0, 4), (Tabs{{head, 0}, {second, head}, {first, head}, {lone, 0}}));
    QVERIFY(!promote(999999));

    // A pane moved out of a split into a subtab lands right after its tab.
    const QJsonObject listed = listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray().at(1).toObject();
    const qint64 pane = listed.value(QLatin1String("focused_pane")).toInteger();
    const auto split = gui.call(QStringLiteral("pane.split"), {{QStringLiteral("pane"), pane}, {QStringLiteral("direction"), QStringLiteral("right")}});
    QVERIFY(split.has_value());
    const qint64 extra = split->toObject().value(QLatin1String("pane")).toInteger();
    const auto moved = gui.call(QStringLiteral("pane.move"), {{QStringLiteral("pane"), extra}, {QStringLiteral("new_tab"), true}, {QStringLiteral("subtab"), true}});
    QVERIFY(moved.has_value());
    const qint64 third = moved->toObject().value(QLatin1String("tab")).toInteger();
    QCOMPARE(tabs().mid(0, 4), (Tabs{{head, 0}, {second, head}, {third, head}, {first, head}}));

    // The tab heading the group closes: its first subtab takes over, and
    // being the active tab's group it keeps the active tab.
    QVERIFY(gui.call(QStringLiteral("tab.activate"), {{QStringLiteral("tab"), head}}).has_value());
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), head}}).has_value());
    QCOMPARE(tabs().mid(0, 3), (Tabs{{second, 0}, {third, second}, {first, second}}));
    QCOMPARE(listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("active_tab")).toInteger(), second);

    // The last subtab of the group closes while active: the one before it is next.
    QVERIFY(gui.call(QStringLiteral("tab.activate"), {{QStringLiteral("tab"), first}}).has_value());
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), first}}).has_value());
    QCOMPARE(listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("active_tab")).toInteger(), third);

    // Back to the tabs there were, in their order.
    for (const qint64 tab : {second, third, lone}) {
        QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    }

    QCOMPARE(tabs(), before);

    // tab.create with "subtabs" opens the whole group at once: the tab
    // stays active, each subtab with its own name, color and layout.
    const QJsonObject pair{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("orientation"), QStringLiteral("horizontal")},
        {QStringLiteral("children"), QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("pane")}}, QJsonObject{{QStringLiteral("type"), QStringLiteral("pane")}}}},
        {QStringLiteral("ratios"), QJsonArray{0.5, 0.5}},
    };

    const QJsonArray wanted{
        QJsonObject{{QStringLiteral("name"), QStringLiteral("logs")}, {QStringLiteral("color"), QStringLiteral("teal")}, {QStringLiteral("background"), QStringLiteral("ink")}, {QStringLiteral("layout"), pair}},
        QJsonObject{},
    };

    const auto group = gui.call(
        QStringLiteral("tab.create"),
        {{QStringLiteral("name"), QStringLiteral("project")}, {QStringLiteral("background"), QStringLiteral("kaleido")}, {QStringLiteral("subtabs"), wanted}}
    );

    QVERIFY(group.has_value());
    const qint64 project = group->toObject().value(QLatin1String("tab")).toInteger();
    const QJsonObject opened = listJson().value(QLatin1String("layout")).toObject();
    const QJsonArray openedTabs = opened.value(QLatin1String("tabs")).toArray();
    QCOMPARE(openedTabs.size(), before.size() + 3);
    QCOMPARE(opened.value(QLatin1String("active_tab")).toInteger(), project);
    QCOMPARE(openedTabs.at(before.size()).toObject().value(QLatin1String("background")).toString(), QStringLiteral("kaleido"));
    const QJsonObject logs = openedTabs.at(before.size() + 1).toObject();
    QCOMPARE(logs.value(QLatin1String("parent")).toInteger(), project);
    QCOMPARE(logs.value(QLatin1String("name")).toString(), QStringLiteral("logs"));
    QCOMPARE(logs.value(QLatin1String("color")).toString(), QStringLiteral("teal"));
    QCOMPARE(logs.value(QLatin1String("background")).toString(), QStringLiteral("ink"));
    QVERIFY(!openedTabs.at(before.size() + 2).toObject().contains(QLatin1String("background")));
    QCOMPARE(logs.value(QLatin1String("root")).toObject().value(QLatin1String("children")).toArray().size(), 2);
    QCOMPARE(openedTabs.at(before.size() + 2).toObject().value(QLatin1String("parent")).toInteger(), project);

    // A subtab the daemon can't accept opens nothing at all.
    const auto bad = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("subtabs"), QJsonArray{QJsonObject{{QStringLiteral("color"), QStringLiteral("nope")}}}}});
    QVERIFY(!bad.has_value());
    QVERIFY(!gui.call(QStringLiteral("tab.create"), {{QStringLiteral("subtabs"), QStringLiteral("x")}}).has_value());
    QVERIFY(!gui.call(QStringLiteral("tab.create"), {{QStringLiteral("background"), QStringLiteral("Not A Name")}}).has_value());
    QCOMPARE(listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray().size(), before.size() + 3);

    for (qsizetype i = before.size() + 2; i >= before.size(); --i) {
        QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), openedTabs.at(i).toObject().value(QLatin1String("id")).toInteger()}}).has_value());
    }

    QCOMPARE(tabs(), before);
    QVERIFY(gui.call(QStringLiteral("tab.activate"), {{QStringLiteral("tab"), activeBefore}}).has_value());
    gui.disconnect();
}

void TestIntegration::selectionTextFollowsDroppedRows()
{
    using namespace matute::protocol;

    // A new pane gets sessionConfigure's 2000-line scrollback; output: "tab <id> pane <id>".
    const Result created = ctl({QStringLiteral("new-tab")});
    QCOMPARE(created.exitCode, 0);
    const QString tab = created.out.trimmed().section(QLatin1Char(' '), 1, 1);
    const QString pane = created.out.trimmed().section(QLatin1Char(' '), 3, 3);
    const PaneId paneId = pane.toULongLong();
    const qint64 dumpId = pane.toLongLong();
    QVERIFY(paneId != 0);
    QVERIFY(waitForDump(dumpId, QStringLiteral("ready pane=") + pane));
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));

    // Later tests count panes: the tab goes away even when a check fails.
    const auto closeTab = qScopeGuard([&] {
        // Best effort: a failed close only leaks a tab into later tests, so warn
        // instead of failing from inside the guard.
        if (!gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab.toLongLong()}})) {
            qWarning("could not close the selection-copy test tab");
        }

        gui.disconnect();
    });

    // Prints count numbers, then a marker once done. The marker is built by
    // the shell, so the echoed command line doesn't match it early.
    int next = 1;
    int round = 0;

    const auto flood = [&](int count) {
        const QString done = QStringLiteral("flood-done-%1.").arg(++round);
        const QString command = QStringLiteral("run seq %1 %2; echo flood-done-$((%3)).\\n").arg(next).arg(next + count - 1).arg(round);
        next += count;
        return ctl({QStringLiteral("send-text"), pane, command}).exitCode == 0 && waitForDump(dumpId, done, 20000);
    };

    // One row as the GUI would hold it, with the numbering it was read with.
    const auto readRow = [&](std::uint32_t y) -> std::optional<RowsPage> {
        auto reply = gui.call(QStringLiteral("pane.read_rows"), ReadRowsRequest{paneId, y, 1}.toJson());

        if (!reply) {
            return std::nullopt;
        }

        auto page = RowsPage::fromJson(reply->toObject(), kMaxGridCols);

        if (!page || page->rows.size() != 1 || page->rows.front().runs.empty()) {
            return std::nullopt;
        }

        return *page;
    };

    const auto textOf = [](const RowsPage& page) {
        return page.rows.front().runs.front().text;
    };

    // Whole rows first..last, numbered with `dropped` (or as current).
    const auto selectRows = [&](std::uint32_t first, std::uint32_t last, std::optional<std::uint64_t> dropped) {
        const SelectionRequest request{paneId, ScreenPoint{0, first}, ScreenPoint{static_cast<std::uint16_t>(kMaxGridCols - 1), last}, false, dropped};
        auto reply = gui.call(QStringLiteral("pane.selection_text"), request.toJson());
        return reply ? reply->toObject().value(QLatin1String("text")).toString() : QStringLiteral("<error>");
    };

    // Counting starts with the first numbering a client sees (nothing is
    // attached to this pane, so no screen update has started it). Then fill
    // the scrollback until rows drop, and pick its newest row.
    QVERIFY(readRow(0).has_value());
    QVERIFY(flood(20000));
    const auto top = readRow(0);
    QVERIFY(top.has_value());
    QVERIFY2(top->historyDropped > 0, qPrintable(QStringLiteral("the scrollback never filled up: %1 rows").arg(top->historyRows)));
    const std::uint32_t row = top->historyRows - 1;
    const auto before = readRow(row);
    QVERIFY(before.has_value());
    const QString expected = textOf(*before);
    QCOMPARE(selectRows(row, row, before->historyDropped), expected);

    // A little more output at a time until the next prune: fewer rows drop
    // than the scrollback holds, so the selected row is still there.
    std::optional<RowsPage> after;

    for (int i = 0; i < 100; ++i) {
        QVERIFY(flood(100));
        after = readRow(0);
        QVERIFY(after.has_value());

        if (after->historyDropped > before->historyDropped) {
            break;
        }
    }

    QVERIFY2(after->historyDropped > before->historyDropped, "no rows dropped");
    const std::uint64_t moved = after->historyDropped - before->historyDropped;
    QVERIFY(moved <= row);

    // The stale numbers still copy the selected text; without the counter
    // they point at other text.
    QCOMPARE(selectRows(row, row, before->historyDropped), expected);
    QVERIFY(selectRows(row, row, std::nullopt) != expected);

    // A selection starting in dropped rows keeps the part that is left; one
    // entirely dropped copies nothing.
    const auto movedRows = static_cast<std::uint32_t>(moved);
    QCOMPARE(selectRows(0, movedRows, before->historyDropped), textOf(*after));
    QCOMPARE(selectRows(0, movedRows - 1, before->historyDropped), QString());
}

void TestIntegration::configCommands()
{
    QProcessEnvironment env;
    env.insert(QStringLiteral("MATUTE_CONFIG_DIR"), m_dir.filePath(QStringLiteral("config")));
    const QString path = m_dir.filePath(QStringLiteral("config/matute/config.toml"));

    Result result = ctl({QStringLiteral("config"), QStringLiteral("path")}, env);
    QCOMPARE(result.exitCode, 0);
    QCOMPARE(result.out.trimmed(), path);

    // No file: fine, everything is default.
    result = ctl({QStringLiteral("config"), QStringLiteral("check")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.contains(QStringLiteral("no settings file")));

    // The reference is a valid settings file.
    result = ctl({QStringLiteral("config"), QStringLiteral("default")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.contains(QStringLiteral("\nfont.size = ")));
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(result.out.toUtf8());
    file.close();
    result = ctl({QStringLiteral("config"), QStringLiteral("check")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(!result.out.contains(QStringLiteral("warning")));

    // Warnings pass, errors fail; compiler-style positions with suggestions.
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("[font]\nszie = 13\n");
    file.close();
    result = ctl({QStringLiteral("config"), QStringLiteral("check")}, env);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.contains(path + QStringLiteral(":2:1: warning: Unknown setting font.szie. Did you mean font.size?")));

    const QString other = m_dir.filePath(QStringLiteral("other.toml"));
    QFile broken(other);
    QVERIFY(broken.open(QIODevice::WriteOnly));
    broken.write("[terminal]\npadding = 100\n");
    broken.close();
    result = ctl({QStringLiteral("config"), QStringLiteral("check"), other}, env);
    QCOMPARE(result.exitCode, 1);
    QVERIFY(result.out.contains(other + QStringLiteral(":2:11: error: terminal.padding must be a whole number from 0 to 64")));

    result = ctl({QStringLiteral("config"), QStringLiteral("nonsense")}, env);
    QCOMPARE(result.exitCode, 2);
}

void TestIntegration::notifyUpdatesState()
{
    QProcessEnvironment inPane;
    inPane.insert(QStringLiteral("MATUTE_PANE_ID"), QStringLiteral("1"));

    const Result result = ctl(
        {QStringLiteral("notify"), QStringLiteral("--state"), QStringLiteral("needs_input"), QStringLiteral("--agent"), QStringLiteral("claude"), QStringLiteral("--message"), QStringLiteral("permission")},
        inPane
    );

    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.isEmpty() && result.err.isEmpty());

    const QJsonArray panes = listJson().value(QLatin1String("panes")).toArray();
    QCOMPARE(panes.size(), 1);
    const QJsonObject agent = panes.at(0).toObject().value(QLatin1String("agent")).toObject();
    QCOMPARE(agent.value(QLatin1String("state")).toString(), QStringLiteral("needs_input"));
    QCOMPARE(agent.value(QLatin1String("name")).toString(), QStringLiteral("claude"));
    QCOMPARE(agent.value(QLatin1String("message")).toString(), QStringLiteral("permission"));
}

void TestIntegration::notifyOutsideMatuteIsSilent()
{
    // No MATUTE_PANE_ID.
    Result result = ctl({QStringLiteral("notify"), QStringLiteral("--state"), QStringLiteral("done")});
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.isEmpty() && result.err.isEmpty());

    // Daemon unreachable.
    QProcessEnvironment nowhere;
    nowhere.insert(QStringLiteral("MATUTE_PANE_ID"), QStringLiteral("1"));
    nowhere.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), m_dir.filePath(QStringLiteral("nonexistent")));
    result = ctl({QStringLiteral("notify"), QStringLiteral("--state"), QStringLiteral("done")}, nowhere);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.isEmpty() && result.err.isEmpty());

    // Garbage state.
    QProcessEnvironment inPane;
    inPane.insert(QStringLiteral("MATUTE_PANE_ID"), QStringLiteral("1"));
    result = ctl({QStringLiteral("notify"), QStringLiteral("--state"), QStringLiteral("bogus")}, inPane);
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.err.isEmpty());
}

QJsonObject TestIntegration::onlyPaneAgent()
{
    const QJsonArray panes = listJson().value(QLatin1String("panes")).toArray();

    if (panes.size() != 1) {
        return {};
    }

    return panes.at(0).toObject().value(QLatin1String("agent")).toObject();
}

// Hooks an older Matute left in Claude Code's settings still run
// `notify --claude-hook` on every event: it does nothing now, quietly,
// whatever it is fed.
void TestIntegration::leftoverClaudeHookDoesNothing()
{
    QProcessEnvironment inPane;
    inPane.insert(QStringLiteral("MATUTE_PANE_ID"), QStringLiteral("1"));
    ctl({QStringLiteral("notify"), QStringLiteral("--state"), QStringLiteral("none")}, inPane);
    const QStringList hook = {QStringLiteral("notify"), QStringLiteral("--agent"), QStringLiteral("claude"), QStringLiteral("--claude-hook")};
    const Result result = ctl(hook, inPane, R"({"hook_event_name":"PermissionRequest","tool_name":"Bash"})");
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.out.isEmpty() && result.err.isEmpty());
    QCOMPARE(onlyPaneAgent().value(QLatin1String("state")).toString(), QStringLiteral("none"));

    // The commands that managed them are gone.
    QCOMPARE(ctl({QStringLiteral("install-hooks"), QStringLiteral("claude")}).exitCode, 2);
}

// What agents send by themselves (OSC 7501) sets the pane's state, with a
// word for what a blocked one waits for when it sends no message.
void TestIntegration::programStatusDrivesTheAgentState()
{
    QProcessEnvironment inPane;
    inPane.insert(QStringLiteral("MATUTE_PANE_ID"), QStringLiteral("1"));

    const auto waitForState = [this](QLatin1StringView state) {
        QDeadlineTimer deadline(5000);

        while (onlyPaneAgent().value(QLatin1String("state")).toString() != state && !deadline.hasExpired()) {
            QThread::msleep(20);
        }

        return onlyPaneAgent();
    };

    // The test shell echoes the line, so the sequence reaches the terminal.
    ctl({QStringLiteral("send-text"), QStringLiteral("1"), QStringLiteral(R"(\e]7501;state=blocked:kind=permission:app=claude-code\e\\\n)")});
    QJsonObject agent = waitForState(QLatin1StringView("needs_input"));
    QCOMPARE(agent.value(QLatin1String("state")).toString(), QStringLiteral("needs_input"));
    QCOMPARE(agent.value(QLatin1String("name")).toString(), QStringLiteral("claude"));
    QCOMPARE(agent.value(QLatin1String("message")).toString(), QStringLiteral("Permission"));
    ctl({QStringLiteral("send-text"), QStringLiteral("1"), QStringLiteral(R"(\e]7501;state=idle:app=claude-code\e\\\n)")});
    agent = waitForState(QLatin1StringView("idle"));
    QCOMPARE(agent.value(QLatin1String("state")).toString(), QStringLiteral("idle"));
    ctl({QStringLiteral("notify"), QStringLiteral("--state"), QStringLiteral("none")}, inPane);
}

void TestIntegration::sessionRestore()
{
    // A daemon of its own, restarted twice: the session file is what carries
    // the tabs from one to the next.
    const QString runtime = m_dir.filePath(QStringLiteral("restore-runtime"));
    const QString state = m_dir.filePath(QStringLiteral("restore-state"));
    const QString workPath = m_dir.filePath(QStringLiteral("restore-work"));
    const QString socket = runtime + QStringLiteral("/matuted.sock");
    const QString sessionFile = state + QStringLiteral("/session.json");
    const QString rocket = QStringLiteral("\U0001F680 deploy");
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(QDir().mkpath(workPath));
    QVERIFY(::chmod(runtime.toLocal8Bit().constData(), 0700) == 0);

    // As the daemon reports it (the temporary directory may be behind a symlink).
    const QString work = QFileInfo(workPath).canonicalFilePath();

    QProcessEnvironment env = m_env;
    env.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), runtime);
    env.insert(QStringLiteral("MATUTE_STATE_DIR"), state);
    QProcessEnvironment override;
    override.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), runtime);

    const QJsonObject attachParams{
        {QStringLiteral("create_tab_if_empty"), true},
        {QStringLiteral("restore_session"), true},
    };

    const auto start = [&](QProcess& daemon, const QProcessEnvironment& daemonEnv) {
        daemon.setProcessEnvironment(daemonEnv);
        daemon.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        daemon.start(QStringLiteral(MATUTED_PATH), {});
        QDeadlineTimer deadline(10000);

        while (!QFile::exists(socket) && !deadline.hasExpired()) {
            QThread::msleep(20);
        }

        return QFile::exists(socket);
    };

    const auto stop = [&](QProcess& daemon) {
        return ctl({QStringLiteral("shutdown")}, override).exitCode == 0 && daemon.waitForFinished(10000);
    };

    const auto tabsOf = [](const QJsonValue& attached) {
        return attached.toObject().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray();
    };

    {
        QProcess first;
        QVERIFY(start(first, env));
        TestClient gui;
        QVERIFY(gui.connect(socket, QStringLiteral("gui")));
        const auto attached = gui.call(QStringLiteral("session.attach"), attachParams);
        QVERIFY(attached.has_value());
        QCOMPARE(tabsOf(*attached).size(), 1);
        const QJsonObject tab = tabsOf(*attached).at(0).toObject();
        const qint64 tabId = tab.value(QLatin1String("id")).toInteger();
        const qint64 pane = tab.value(QLatin1String("focused_pane")).toInteger();

        // A named tab with a split whose first pane moved to another
        // directory, then a second tab left with its automatic name.
        QVERIFY(gui.call(QStringLiteral("tab.rename"), {{QStringLiteral("tab"), tabId}, {QStringLiteral("name"), rocket}}).has_value());
        QVERIFY(gui.call(QStringLiteral("tab.set_color"), {{QStringLiteral("tab"), tabId}, {QStringLiteral("color"), QStringLiteral("green")}}).has_value());
        QVERIFY(gui.call(QStringLiteral("tab.set_icon"), {{QStringLiteral("tab"), tabId}, {QStringLiteral("icon"), QStringLiteral("\uF135")}}).has_value());
        QVERIFY(gui.call(QStringLiteral("pane.split"), {{QStringLiteral("pane"), pane}, {QStringLiteral("direction"), QStringLiteral("down")}}).has_value());
        QCOMPARE(ctl({QStringLiteral("send-text"), QString::number(pane), QStringLiteral("run cd %1\\n").arg(work)}, override).exitCode, 0);

        QTRY_COMPARE_WITH_TIMEOUT(
            gui.call(QStringLiteral("pane.info"), {{QStringLiteral("pane"), pane}}).value_or(QJsonValue()).toObject().value(QLatin1String("cwd")).toString(),
            work,
            10000
        );

        QVERIFY(gui.call(QStringLiteral("tab.create"), {}).has_value());

        // And a subtab of the named tab, which sits between the two; the
        // group is then folded.
        QVERIFY(gui.call(QStringLiteral("tab.create"), {{QStringLiteral("parent"), tabId}}).has_value());
        QVERIFY(gui.call(QStringLiteral("tab.set_collapsed"), {{QStringLiteral("tab"), tabId}, {QStringLiteral("collapsed"), true}}).has_value());
        QVERIFY(gui.call(QStringLiteral("tab.activate"), {{QStringLiteral("tab"), tabId}}).has_value());
        QVERIFY(gui.call(QStringLiteral("pane.focus"), {{QStringLiteral("pane"), pane}}).has_value());

        // The file follows the session by itself, well before any shutdown.
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(sessionFile), 10000);
        gui.disconnect();
        QVERIFY(stop(first));
    }

    // Killing the panes at shutdown didn't empty the file.
    QFile file(sessionFile);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    QCOMPARE(saved.value(QLatin1String("tabs")).toArray().size(), 3);
    QCOMPARE(saved.value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("name")).toString(), rocket);
    QVERIFY(saved.value(QLatin1String("tabs")).toArray().at(1).toObject().value(QLatin1String("subtab")).toBool());
    QVERIFY(saved.value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("collapsed")).toBool());
    QVERIFY(!saved.value(QLatin1String("tabs")).toArray().at(2).toObject().contains(QLatin1String("subtab")));
    QCOMPARE(QFile::permissions(sessionFile) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());

    {
        QProcess second;
        QVERIFY(start(second, env));
        TestClient gui;
        QVERIFY(gui.connect(socket, QStringLiteral("gui")));
        const auto attached = gui.call(QStringLiteral("session.attach"), attachParams);
        QVERIFY(attached.has_value());
        const QJsonObject layout = attached->toObject().value(QLatin1String("layout")).toObject();
        const QJsonArray tabs = layout.value(QLatin1String("tabs")).toArray();
        QCOMPARE(tabs.size(), 3);
        const QJsonObject named = tabs.at(0).toObject();
        QCOMPARE(named.value(QLatin1String("name")).toString(), rocket);
        QVERIFY(named.value(QLatin1String("custom_name")).toBool());
        QCOMPARE(named.value(QLatin1String("color")).toString(), QStringLiteral("green"));
        QCOMPARE(named.value(QLatin1String("icon")).toString(), QStringLiteral("\uF135"));
        QVERIFY(!tabs.at(2).toObject().value(QLatin1String("custom_name")).toBool());
        QVERIFY(!tabs.at(2).toObject().contains(QLatin1String("color")));
        QVERIFY(!tabs.at(2).toObject().contains(QLatin1String("icon")));

        // The subtab is the named tab's again, in a group that is still
        // folded; the last tab is its own.
        QCOMPARE(tabs.at(1).toObject().value(QLatin1String("parent")).toInteger(), named.value(QLatin1String("id")).toInteger());
        QVERIFY(named.value(QLatin1String("collapsed")).toBool());
        QVERIFY(!tabs.at(2).toObject().contains(QLatin1String("parent")));
        QCOMPARE(layout.value(QLatin1String("active_tab")).toInteger(), named.value(QLatin1String("id")).toInteger());

        // The split came back stacked, focus on its first pane, which starts
        // in the directory it was left in.
        const QJsonObject root = named.value(QLatin1String("root")).toObject();
        QCOMPARE(root.value(QLatin1String("type")).toString(), QStringLiteral("split"));
        QCOMPARE(root.value(QLatin1String("orientation")).toString(), QStringLiteral("vertical"));
        const QJsonArray children = root.value(QLatin1String("children")).toArray();
        QCOMPARE(children.size(), 2);
        const qint64 pane = children.at(0).toObject().value(QLatin1String("pane")).toInteger();
        QCOMPARE(named.value(QLatin1String("focused_pane")).toInteger(), pane);
        const auto info = gui.call(QStringLiteral("pane.info"), {{QStringLiteral("pane"), pane}});
        QVERIFY(info.has_value());
        QCOMPARE(info->toObject().value(QLatin1String("cwd")).toString(), work);

        // Only a new daemon restores: attaching again doesn't add the tabs twice.
        const auto again = gui.call(QStringLiteral("session.attach"), attachParams);
        QVERIFY(again.has_value());
        QCOMPARE(tabsOf(*again).size(), 3);
        gui.disconnect();
        QVERIFY(stop(second));
    }

    // MATUTE_SESSION_RESTORE=0: the file is neither read nor written.
    {
        QFile before(sessionFile);
        QVERIFY(before.open(QIODevice::ReadOnly));
        const QByteArray contents = before.readAll();
        before.close();
        QProcessEnvironment off = env;
        off.insert(QStringLiteral("MATUTE_SESSION_RESTORE"), QStringLiteral("0"));
        QProcess third;
        QVERIFY(start(third, off));
        TestClient gui;
        QVERIFY(gui.connect(socket, QStringLiteral("gui")));
        const auto attached = gui.call(QStringLiteral("session.attach"), attachParams);
        QVERIFY(attached.has_value());
        QCOMPARE(tabsOf(*attached).size(), 1);
        QVERIFY(!tabsOf(*attached).at(0).toObject().value(QLatin1String("custom_name")).toBool());
        gui.disconnect();
        QVERIFY(stop(third));
        QVERIFY(before.open(QIODevice::ReadOnly));
        QCOMPARE(before.readAll(), contents);
    }
}

void TestIntegration::shellExitClosesTab()
{
    // Output: "tab <id> pane <id>".
    const Result created = ctl({QStringLiteral("new-tab")});
    QCOMPARE(created.exitCode, 0);
    const QString pane = created.out.trimmed().section(QLatin1Char(' '), 3, 3);
    QVERIFY(!pane.isEmpty());
    QCOMPARE(listJson().value(QLatin1String("panes")).toArray().size(), 2);
    QCOMPARE(ctl({QStringLiteral("send-text"), pane, QStringLiteral("exit\\n")}).exitCode, 0);
    QDeadlineTimer deadline(10000);

    while (listJson().value(QLatin1String("panes")).toArray().size() != 1 && !deadline.hasExpired()) {
        QThread::msleep(50);
    }

    const QJsonObject list = listJson();
    QCOMPARE(list.value(QLatin1String("panes")).toArray().size(), 1);
    QCOMPARE(list.value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray().size(), 1);
}

// pane.meta's "program": what runs in place of the shell (an exec pane's
// command here: the test shell has no job control, so a command it runs
// stays in its own process group), and nothing for a shell at its prompt.
void TestIntegration::paneMetaNamesTheRunningProgram()
{
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());

    const QJsonObject layout{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("command"), QStringLiteral("sleep 30")},
        {QStringLiteral("exec"), true},
    };

    const auto created = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), layout}});
    QVERIFY(created.has_value());
    const qint64 tab = created->toObject().value(QLatin1String("tab")).toInteger();
    const qint64 pane = created->toObject().value(QLatin1String("pane")).toInteger();

    const auto programs = [this] {
        std::map<qint64, QString> out;

        for (const auto& value : listJson().value(QLatin1String("panes")).toArray()) {
            const QJsonObject meta = value.toObject();
            out[meta.value(QLatin1String("pane")).toInteger()] = meta.value(QLatin1String("program")).toString();
        }

        return out;
    };

    QTRY_VERIFY_WITH_TIMEOUT(!programs()[pane].isEmpty(), 10000);

    for (const auto& [other, program] : programs()) {
        if (other != pane) {
            QVERIFY2(program.isEmpty(), qPrintable(program));
        }
    }

    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    QTRY_COMPARE_WITH_TIMEOUT(listJson().value(QLatin1String("panes")).toArray().size(), 1, 10000);
    gui.disconnect();
}

// pane.meta's "cwd" with a shell that reports nothing (no title, no OSC 7,
// like the test shell): a new pane is announced with its directory even when
// it never prints, and a cd shows up after the shell's next output.
void TestIntegration::paneMetaTellsTheDirectory()
{
    QTemporaryDir first;
    QTemporaryDir second;
    QVERIFY(first.isValid() && second.isValid());
    const QString firstPath = QFileInfo(first.path()).canonicalFilePath();
    const QString secondPath = QFileInfo(second.path()).canonicalFilePath();
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());

    const auto metaFor = [](qint64 pane, const QString& cwd) {
        return [pane, cwd](const QJsonObject& params) {
            return params.value(QLatin1String("pane")).toInteger() == pane && params.value(QLatin1String("cwd")).toString() == cwd;
        };
    };

    // Silent from the start: nothing but the new layout would announce it.
    const QJsonObject silent{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("cwd"), firstPath},
        {QStringLiteral("command"), QStringLiteral("sleep 30")},
        {QStringLiteral("exec"), true},
    };

    const auto quiet = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), silent}});
    QVERIFY(quiet.has_value());
    const qint64 quietTab = quiet->toObject().value(QLatin1String("tab")).toInteger();
    const qint64 quietPane = quiet->toObject().value(QLatin1String("pane")).toInteger();
    QVERIFY(gui.waitForNotification(QStringLiteral("pane.meta"), metaFor(quietPane, firstPath), 3000).has_value());

    // A shell that changes directory without saying so.
    const QJsonObject shell{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("cwd"), firstPath},
    };

    const auto created = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), shell}});
    QVERIFY(created.has_value());
    const qint64 tab = created->toObject().value(QLatin1String("tab")).toInteger();
    const qint64 pane = created->toObject().value(QLatin1String("pane")).toInteger();
    QVERIFY(gui.waitForNotification(QStringLiteral("pane.meta"), metaFor(pane, firstPath), 3000).has_value());

    TestClient ctl;
    QVERIFY(ctl.connect(socketPath(), QStringLiteral("ctl")));

    const auto sent = ctl.call(
        QStringLiteral("pane.send_text"),
        {{QStringLiteral("pane"), pane}, {QStringLiteral("text"), QStringLiteral("run cd '%1'\n").arg(secondPath)}}
    );

    QVERIFY(sent.has_value());
    QVERIFY(gui.waitForNotification(QStringLiteral("pane.meta"), metaFor(pane, secondPath), 5000).has_value());
    ctl.disconnect();
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), quietTab}}).has_value());
    QTRY_COMPARE_WITH_TIMEOUT(listJson().value(QLatin1String("panes")).toArray().size(), 1, 10000);
    gui.disconnect();
}

// A paste into a program that doesn't read, once the pane's input buffer
// is nearly full: none of it is queued, not even the bracketed-paste start
// marker (libghostty-vt writes a paste in chunks, and keeping the ones that
// fit could leave the program in paste mode for good). The next paste,
// once the program reads again, arrives whole.
void TestIntegration::pasteThatDoesNotFitIsDroppedWhole()
{
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    const QString go = m_dir.filePath(QStringLiteral("paste-go"));
    const QString out = m_dir.filePath(QStringLiteral("paste-out"));

    // Raw and silent, bracketed paste on; reads nothing until `go` exists.
    const QString command = QStringLiteral("stty raw -echo; printf '\\033[?2004harmed'; while [ ! -e '%1' ]; do sleep 0.05; done; exec cat > '%2'").arg(go, out);

    const QJsonObject layout{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("command"), command},
        {QStringLiteral("exec"), true},
    };

    const auto created = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), layout}});
    QVERIFY(created.has_value());
    const qint64 tab = created->toObject().value(QLatin1String("tab")).toInteger();
    const qint64 pane = created->toObject().value(QLatin1String("pane")).toInteger();
    QVERIFY(waitForDump(pane, QStringLiteral("armed")));

    // 16 MiB of filler: the input buffer's limit, less what the kernel took.
    constexpr int kFillerChunks = 16;
    const QString filler(qsizetype{1024} * 1024, QLatin1Char('f'));

    for (int i = 0; i < kFillerChunks; ++i) {
        QVERIFY(gui.call(QStringLiteral("pane.send_text"), {{QStringLiteral("pane"), pane}, {QStringLiteral("text"), filler}}).has_value());
    }

    const auto paneId = static_cast<matute::protocol::PaneId>(pane);
    const QString big(qsizetype{1024} * 1024, QLatin1Char('p'));
    gui.notify(QStringLiteral("pane.input.paste"), matute::protocol::TextInput{paneId, big}.toJson(true));

    // A request after the notification: answered once the paste was handled.
    QVERIFY(gui.call(QStringLiteral("session.list"), {}).has_value());
    QFile goFile(go);
    QVERIFY(goFile.open(QIODevice::WriteOnly));
    goFile.close();
    const qint64 fillerBytes = qint64{kFillerChunks} * filler.size();
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(out).size() >= fillerBytes, 60000);
    gui.notify(QStringLiteral("pane.input.paste"), matute::protocol::TextInput{paneId, QStringLiteral("tail")}.toJson(true));
    const QByteArray expectedTail = QByteArrayLiteral("\x1b[200~tail\x1b[201~");
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(out).size() >= fillerBytes + expectedTail.size(), 10000);

    QFile received(out);
    QVERIFY(received.open(QIODevice::ReadOnly));
    const QByteArray bytes = received.readAll();
    QCOMPARE(static_cast<qint64>(bytes.size()), fillerBytes + expectedTail.size());
    QVERIFY(bytes.endsWith(expectedTail));
    QCOMPARE(static_cast<qint64>(std::ranges::count(bytes, 'f')), fillerBytes);
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    QTRY_COMPARE_WITH_TIMEOUT(listJson().value(QLatin1String("panes")).toArray().size(), 1, 10000);
    gui.disconnect();
}

// A client that sends requests and never reads the answers (stopped,
// hung) is dropped once a lot is queued for it, instead of the daemon
// growing without end; the others carry on.
void TestIntegration::clientThatDoesNotReadIsDropped()
{
    TestClient ctlClient;
    QVERIFY(ctlClient.connect(socketPath(), QStringLiteral("ctl")));

    // sessionConfigure() left 2000 lines for later panes, too few for
    // these answers to add up; this pane keeps all of its 9000 lines.
    const QJsonObject roomy{{QStringLiteral("scrollback_lines"), 10000}};
    QVERIFY(ctlClient.call(QStringLiteral("session.configure"), roomy).has_value());

    const auto [tab, pane] = openBigPane(ctlClient);
    const QJsonObject usual{{QStringLiteral("scrollback_lines"), 2000}};
    QVERIFY(ctlClient.call(QStringLiteral("session.configure"), usual).has_value());
    QVERIFY(pane != 0);

    // Each answer is the whole scrollback (some 650 KB): 150 of them are
    // far past what the daemon queues for one client.
    RawClient stalled;
    QVERIFY(stalled.connect(socketPath()));
    QVERIFY(stalled.request(1, QStringLiteral("hello"), helloParams(QStringLiteral("ctl"))));
    const QJsonObject dump{{QStringLiteral("pane"), pane}, {QStringLiteral("scrollback"), true}};

    for (int i = 0; i < 150; ++i) {
        QVERIFY(stalled.request(i + 2, QStringLiteral("pane.dump"), dump));
    }

    QVERIFY(stalled.hungUp(60000));
    QVERIFY(ctlClient.call(QStringLiteral("session.list"), {}).has_value());
    QVERIFY(ctlClient.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    ctlClient.disconnect();
}

// Requests sent all at once are handled over several turns of the daemon's
// loop (so that one client can't keep it from the others): every one of
// them is still answered, in order.
void TestIntegration::requestBurstIsAnsweredInOrder()
{
    TestClient ctlClient;
    QVERIFY(ctlClient.connect(socketPath(), QStringLiteral("ctl")));
    const auto [tab, pane] = openBigPane(ctlClient);
    QVERIFY(pane != 0);

    // Each dump reads the whole scrollback: one turn's time is soon up.
    constexpr int kRequests = 40;
    RawClient busy;
    QVERIFY(busy.connect(socketPath()));
    QVERIFY(busy.request(1, QStringLiteral("hello"), helloParams(QStringLiteral("ctl"))));
    const QJsonObject dump{{QStringLiteral("pane"), pane}, {QStringLiteral("scrollback"), true}};

    for (int i = 0; i < kRequests; ++i) {
        QVERIFY(busy.request(i + 2, QStringLiteral("pane.dump"), dump));
    }

    for (int id = 1; id <= kRequests + 1; ++id) {
        const auto answer = busy.response(30000);
        QVERIFY(answer.has_value());
        QCOMPARE(answer->id, id);
        QVERIFY(answer->outcome.has_value());
    }

    QVERIFY(ctlClient.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    ctlClient.disconnect();
}

// Connections that never say hello are closed after a while, and the
// daemon takes no more than its limit (Server::kMaxConnections) at once:
// a script leaking connections can't pile them up.
void TestIntegration::silentConnectionsAreClosed()
{
    constexpr int kMaxConnections = 256;
    std::vector<RawClient> silent(kMaxConnections + 4);

    for (RawClient& client : silent) {
        QVERIFY(client.connect(socketPath()));
    }

    // Past the limit: closed at once.
    QVERIFY(silent.back().hungUp(3000));

    // The others: when they have said nothing for the hello timeout.
    for (const RawClient& client : silent) {
        QVERIFY(client.hungUp(20000));
    }

    TestClient after;
    QVERIFY(after.connect(socketPath(), QStringLiteral("ctl")));
    QVERIFY(after.call(QStringLiteral("session.list"), {}).has_value());
    after.disconnect();
}

// A connection the daemon closes after its last messages (here a mirror,
// hung up on when web.read_only changes) still goes when its peer reads
// none of what is queued for it.
void TestIntegration::closingMirrorThatDoesNotReadIsDropped()
{
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    const auto [tab, pane] = openBigPane(gui);
    QVERIFY(pane != 0);

    RawClient mirror;
    QVERIFY(mirror.connect(socketPath()));
    QVERIFY(mirror.request(1, QStringLiteral("hello"), helloParams(QStringLiteral("web"))));
    QVERIFY(mirror.response(5000).has_value());
    QVERIFY(mirror.request(2, QStringLiteral("session.attach"), {{QStringLiteral("mirror"), true}}));
    QVERIFY(mirror.response(5000).has_value());

    // Megabytes of rows it doesn't read: far more than the socket holds.
    const QJsonObject rows{{QStringLiteral("pane"), pane}, {QStringLiteral("from"), 0}, {QStringLiteral("count"), 500}};

    for (int i = 0; i < 40; ++i) {
        QVERIFY(mirror.request(i + 3, QStringLiteral("pane.read_rows"), rows));
    }

    // A whole answer (some 50 KB) in the socket is all that ever gets there:
    // an AF_UNIX socket stops polling writable at a quarter of its send
    // buffer, and Qt only writes when it does. The answers after it, given
    // the time, stay queued in the daemon.
    QTRY_VERIFY_WITH_TIMEOUT(mirror.unread() > 40000, 30000);
    QThread::msleep(500);
    QVERIFY(gui.call(QStringLiteral("session.configure"), {{QStringLiteral("web_read_only"), true}}).has_value());
    QVERIFY(mirror.hungUp(15000));
    QVERIFY(gui.call(QStringLiteral("session.configure"), {{QStringLiteral("web_read_only"), false}}).has_value());
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    gui.disconnect();
}

// A program ringing the bell, setting its title and writing the clipboard
// in a loop: the GUI gets the first at once and the last in the end, and
// not one message for each.
void TestIntegration::programEffectsAreThrottled()
{
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}}).has_value());
    constexpr int kRounds = 300;
    QByteArray effects;

    for (int i = 0; i < kRounds; ++i) {
        const QByteArray clip = "clip-" + QByteArray::number(i);
        effects += "\a\x1b]2;title-" + QByteArray::number(i) + "\x07\x1b]52;c;" + clip.toBase64() + "\x07";
    }

    effects += "\x1b]2;final\x07\x1b]52;c;" + QByteArray("clip-last").toBase64() + "\x07";
    const QString path = m_dir.filePath(QStringLiteral("effects"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(effects);
    file.close();

    const QJsonObject layout{
        {QStringLiteral("type"), QStringLiteral("pane")},
        {QStringLiteral("command"), QStringLiteral("cat '%1'; exec sleep 600").arg(path)},
        {QStringLiteral("exec"), true},
    };

    const auto created = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), layout}});
    QVERIFY(created.has_value());
    const qint64 tab = created->toObject().value(QLatin1String("tab")).toInteger();
    const qint64 pane = created->toObject().value(QLatin1String("pane")).toInteger();
    gui.receive(3000);
    int bells = 0;
    int metas = 0;
    int clips = 0;
    int layouts = 0;
    QString title;
    QString clipboard;

    for (const auto& notification : gui.pending()) {
        const QJsonObject& params = notification.params;

        if (notification.method == QLatin1String("layout.changed")) {
            layouts += 1;
            continue;
        }

        if (params.value(QLatin1String("pane")).toInteger() != pane) {
            continue;
        }

        if (notification.method == QLatin1String("pane.bell")) {
            bells += 1;
        } else if (notification.method == QLatin1String("pane.meta")) {
            metas += 1;
            title = params.value(QLatin1String("title")).toString();
        } else if (notification.method == QLatin1String("pane.clipboard")) {
            clips += 1;
            clipboard = params.value(QLatin1String("text")).toString();
        }
    }

    const QString counts = QStringLiteral("bells %1, metas %2, clipboard %3, layouts %4").arg(bells).arg(metas).arg(clips).arg(layouts);
    QVERIFY2(bells >= 1 && bells <= 10, qPrintable(counts));
    QVERIFY2(metas >= 1 && metas <= 20, qPrintable(counts));
    QVERIFY2(clips >= 1 && clips <= 10, qPrintable(counts));
    QVERIFY2(layouts <= 20, qPrintable(counts));
    QCOMPARE(title, QStringLiteral("final"));
    QCOMPARE(clipboard, QStringLiteral("clip-last"));
    QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    gui.disconnect();
}

// session.attach's "environment": new panes get the GUI's desktop session
// variables (a value sets one, null unsets it) instead of the daemon's own;
// names outside the list are ignored, and {} goes back to the daemon's own.
void TestIntegration::attachSetsSessionEnvironment()
{
    TestClient gui;
    QVERIFY(gui.connect(socketPath(), QStringLiteral("gui")));

    const QJsonObject environment{
        {QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("wayland-test")},
        {QStringLiteral("DISPLAY"), QJsonValue::Null},
        {QStringLiteral("HOME"), QStringLiteral("/not-on-the-list")},
    };

    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}, {QStringLiteral("environment"), environment}}).has_value());

    // Prints what a new pane got, then stays until its tab is closed.
    const auto openReporter = [&gui](const QString& marker) -> qint64 {
        const QJsonObject layout{
            {QStringLiteral("type"), QStringLiteral("pane")},
            {QStringLiteral("command"), QStringLiteral("echo \"%1 wl=${WAYLAND_DISPLAY-unset} dp=${DISPLAY-unset} home=$([ \"$HOME\" = /not-on-the-list ] && echo replaced || echo kept)\"; sleep 30").arg(marker)},
            {QStringLiteral("exec"), true},
        };

        const auto created = gui.call(QStringLiteral("tab.create"), {{QStringLiteral("layout"), layout}});
        return created ? created->toObject().value(QLatin1String("tab")).toInteger() : 0;
    };

    const auto paneOf = [this](qint64 tab) -> qint64 {
        for (const auto& value : listJson().value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray()) {
            if (value.toObject().value(QLatin1String("id")).toInteger() == tab) {
                return value.toObject().value(QLatin1String("focused_pane")).toInteger();
            }
        }

        return 0;
    };

    const qint64 first = openReporter(QStringLiteral("first"));
    QVERIFY(first != 0);
    QVERIFY(waitForDump(paneOf(first), QStringLiteral("first wl=wayland-test dp=unset home=kept")));

    // Back to the daemon's own (the test environment's).
    QVERIFY(gui.call(QStringLiteral("session.attach"), {{QStringLiteral("create_tab_if_empty"), false}, {QStringLiteral("environment"), QJsonObject{}}}).has_value());
    const qint64 second = openReporter(QStringLiteral("second"));
    QVERIFY(second != 0);
    const QString wayland = m_env.value(QStringLiteral("WAYLAND_DISPLAY"), QStringLiteral("unset"));
    const QString display = m_env.value(QStringLiteral("DISPLAY"), QStringLiteral("unset"));
    QVERIFY(waitForDump(paneOf(second), QStringLiteral("second wl=%1 dp=%2").arg(wayland, display)));

    for (const qint64 tab : {first, second}) {
        QVERIFY(gui.call(QStringLiteral("tab.close"), {{QStringLiteral("tab"), tab}}).has_value());
    }

    QTRY_COMPARE_WITH_TIMEOUT(listJson().value(QLatin1String("panes")).toArray().size(), 1, 10000);
    gui.disconnect();
}

// A daemon whose socket file is gone (its runtime directory was cleaned,
// its test was killed) can't be reached by anything: it must not run on.
void TestIntegration::daemonWithoutSocketExits()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString runtime = dir.filePath(QStringLiteral("runtime"));
    const QString socket = runtime + QStringLiteral("/matuted.sock");
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(::chmod(runtime.toLocal8Bit().constData(), 0700) == 0);
    QProcessEnvironment env = m_env;
    env.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), runtime);
    env.insert(QStringLiteral("MATUTE_STATE_DIR"), dir.filePath(QStringLiteral("state")));
    QProcess daemon;
    daemon.setProcessEnvironment(env);
    daemon.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    daemon.start(QStringLiteral(MATUTED_PATH), {});
    QDeadlineTimer deadline(10000);

    while (!QFile::exists(socket) && !deadline.hasExpired()) {
        QThread::msleep(20);
    }

    QVERIFY(QFile::exists(socket));

    // A pane, so that there are shells to take down too.
    QProcessEnvironment override;
    override.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), runtime);
    QCOMPARE(ctl({QStringLiteral("new-tab")}, override).exitCode, 0);

    // The daemon looks every few seconds (Server::kSocketCheckMs).
    QVERIFY(QFile::remove(socket));
    QVERIFY(daemon.waitForFinished(20000));
    QCOMPARE(daemon.exitStatus(), QProcess::NormalExit);
    QCOMPARE(daemon.exitCode(), 0);
}

void TestIntegration::secondDaemonExitsQuietly()
{
    QProcess second;
    second.setProcessEnvironment(m_env);
    second.start(QStringLiteral(MATUTED_PATH), {});
    QVERIFY(second.waitForFinished(10000));
    QCOMPARE(second.exitCode(), 0);
    QCOMPARE(m_daemon.state(), QProcess::Running);
}

void TestIntegration::shutdownStopsDaemon()
{
    QCOMPARE(ctl({QStringLiteral("shutdown")}).exitCode, 0);
    QVERIFY(m_daemon.waitForFinished(10000));
    QCOMPARE(m_daemon.exitStatus(), QProcess::NormalExit);
    QCOMPARE(m_daemon.exitCode(), 0);
    QVERIFY(!QFile::exists(m_env.value(QStringLiteral("MATUTE_RUNTIME_DIR")) + QStringLiteral("/matuted.sock")));
}

QTEST_GUILESS_MAIN(TestIntegration)
#include "test_integration.moc"
