// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// The GUI against a real matuted: DaemonClient autostart, attach, first
// screen update, requests, reconnecting after the daemon goes away, and
// typing into a MainWindow (keys and IME commits) until the shell echoes it.

#include "client/action_buttons.h"
#include "client/buttons_window.h"
#include "client/command_palette.h"
#include "client/controls.h"
#include "client/daemon_client.h"
#include "client/find_bar.h"
#include "client/main_window.h"
#include "client/notifier.h"
#include "client/overlay.h"
#include "client/key_bindings.h"
#include "client/pane_frame.h"
#include "client/popup_menu.h"
#include "client/settings_store.h"
#include "client/background_switcher.h"
#include "client/sidebar.h"
#include "client/splitter.h"
#include "client/tab_list.h"
#include "client/tab_peek.h"
#include "client/terminal_area.h"
#include "client/terminal_view.h"
#include "client/theme.h"
#include "client/title_bar.h"
#include "config/color_themes.h"
#include "config/config_file.h"
#include "protocol/frame.h"
#include "protocol/rpc.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPushButton>
#include <QGuiApplication>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QInputMethodEvent>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QProcess>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QUrl>
#include <QMimeData>
#include <QPointer>

#include <array>
#include <cmath>
#include <memory>
#include <set>
#include <span>
#include <vector>

#include <sys/stat.h>
#include <csignal>
#include <unistd.h>

using matute::client::DaemonClient;

namespace {

// Records what MainWindow shows and withdraws instead of talking to D-Bus;
// click() plays the server's ActivationToken + ActionInvoked signals.
class FakeNotifier : public matute::client::Notifier {
public:
    struct Shown {
        std::uint32_t id = 0;
        QString summary;
        QString body;
    };

    using Notifier::Notifier;

    std::vector<Shown> shown;
    std::vector<std::uint32_t> closed;

    void click(std::uint32_t id, const QString& token)
    {
        handleActivationToken(id, token);
        handleActionInvoked(id, QStringLiteral("default"));
    }

protected:
    void send(std::uint32_t replacesId, const QString& summary, const QString& body, SentCallback sent) override
    {
        const std::uint32_t id = replacesId != 0 ? replacesId : m_nextId++;
        shown.push_back({id, summary, body});
        sent(id);
    }

    void close(std::uint32_t id) override { closed.push_back(id); }

private:
    std::uint32_t m_nextId = 1;
};

// Notifiers for the bookkeeping edge cases: every Notify fails, or each one
// gets a new id and close() reports the closure back at once (as a server
// answering synchronously would).
class FailingNotifier : public matute::client::Notifier {
public:
    using Notifier::Notifier;

protected:
    void send(std::uint32_t /*replacesId*/, const QString& /*summary*/, const QString& /*body*/, SentCallback sent) override { sent(0); }
    void close(std::uint32_t /*id*/) override {}
};

class EchoingNotifier : public matute::client::Notifier {
public:
    using Notifier::Notifier;

    std::vector<std::uint32_t> closed;

protected:
    void send(std::uint32_t /*replacesId*/, const QString& /*summary*/, const QString& /*body*/, SentCallback sent) override { sent(m_nextId++); }

    void close(std::uint32_t id) override
    {
        closed.push_back(id);
        handleClosed(id);
    }

private:
    std::uint32_t m_nextId = 1;
};

// What a FakeDaemon does with the requests it gets.
enum class FakeMode {
    // hello fails with a version mismatch, like a daemon from another release.
    RefuseHello,

    // hello succeeds; everything else (session.attach included) fails.
    RefuseAttach,

    // Takes the connection and never answers, like a stopped or stuck daemon.
    Silent,

    // hello succeeds and session.attach gets an empty session; the rest fails.
    Attach,
};

// A fake daemon in this process, in its own runtime dir (MATUTE_RUNTIME_DIR
// points there while it lives), answering as its FakeMode says.
class FakeDaemon {
public:
    explicit FakeDaemon(FakeMode mode)
        : m_mode(mode)
        , m_savedRuntime(qgetenv("MATUTE_RUNTIME_DIR"))
    {
        qputenv("MATUTE_RUNTIME_DIR", m_runtime.path().toLocal8Bit());
        m_listening = m_server.listen(m_runtime.filePath(QStringLiteral("matuted.sock")));

        QObject::connect(&m_server, &QLocalServer::newConnection, &m_server, [this] {
            QLocalSocket* peer = m_server.nextPendingConnection();
            auto decoder = std::make_shared<matute::protocol::FrameDecoder>();

            QObject::connect(peer, &QLocalSocket::readyRead, peer, [this, peer, decoder] {
                decoder->feed(peer->readAll());

                for (auto frame = decoder->next(); frame && *frame; frame = decoder->next()) {
                    auto message = matute::protocol::parseMessage((*frame)->payload);
                    const auto* request = message ? std::get_if<matute::protocol::Request>(&*message) : nullptr;

                    if (request != nullptr && m_mode != FakeMode::Silent) {
                        peer->write(*matute::protocol::encodeFrame(matute::protocol::FrameKind::Json, reply(*request)));
                    }
                }
            });
        });
    }

    ~FakeDaemon() { qputenv("MATUTE_RUNTIME_DIR", m_savedRuntime); }

    FakeDaemon(const FakeDaemon&) = delete;
    FakeDaemon& operator=(const FakeDaemon&) = delete;
    FakeDaemon(FakeDaemon&&) = delete;
    FakeDaemon& operator=(FakeDaemon&&) = delete;

    [[nodiscard]] bool isListening() const { return m_listening; }

private:
    [[nodiscard]] QByteArray reply(const matute::protocol::Request& request) const
    {
        using matute::protocol::ErrorCode;
        using matute::protocol::RpcError;

        if (request.method == QLatin1String("hello") && m_mode == FakeMode::RefuseHello) {
            const QJsonObject data{{QStringLiteral("protocol_version"), 1}, {QStringLiteral("daemon_version"), QStringLiteral("0.0.9")}};
            return matute::protocol::encodeError(request.id, RpcError::make(ErrorCode::VersionMismatch, QStringLiteral("protocol version mismatch"), data));
        }

        if (request.method == QLatin1String("hello")) {
            return matute::protocol::encodeResult(request.id, QJsonObject{});
        }

        if (request.method == QLatin1String("session.attach") && m_mode == FakeMode::Attach) {
            const QJsonObject layout{{QStringLiteral("tabs"), QJsonArray()}, {QStringLiteral("active_tab"), 0}};
            return matute::protocol::encodeResult(request.id, QJsonObject{{QStringLiteral("layout"), layout}, {QStringLiteral("panes"), QJsonArray()}});
        }

        return matute::protocol::encodeError(request.id, RpcError::make(ErrorCode::MethodNotFound, QStringLiteral("unknown method")));
    }

    FakeMode m_mode;
    QByteArray m_savedRuntime;
    QTemporaryDir m_runtime;
    QLocalServer m_server;
    bool m_listening = false;
};

// Sets tabs.confirm-close (off by default) in the GUI's settings; after
// MainWindow::start, which applies the settings file.
void setConfirmTabClose(bool on)
{
    matute::config::Settings settings = matute::client::theme::settings();
    settings.confirmTabClose = on;
    matute::client::theme::setSettings(settings);
}

// Sets tabs.sticky-filter (off by default) in the GUI's settings; after
// MainWindow::start, which applies the settings file.
void setStickyFilter(bool on)
{
    matute::config::Settings settings = matute::client::theme::settings();
    settings.stickyFilter = on;
    matute::client::theme::setSettings(settings);
}

// Sets tabs.peek (off by default); after MainWindow::start.
void setTabPeek(bool on)
{
    matute::config::Settings settings = matute::client::theme::settings();
    settings.tabPeek = on;
    matute::client::theme::setSettings(settings);
}

// Sets tabs.auto-collapse: whether the sidebar folds groups by itself.
void setAutoCollapse(matute::client::TabList& tabs, bool on)
{
    matute::config::Settings settings = matute::client::theme::settings();
    settings.tabAutoCollapse = on;
    matute::client::theme::setSettings(settings);
    tabs.settingsChanged();
}

// The background the pane's screen has, as the daemon last sent it.
matute::protocol::Rgb paneBackground(const matute::client::TerminalView& view)
{
    return view.model().colors().background;
}

// A settings color as the screen's colors have it (without the alpha).
matute::protocol::Rgb opaqueRgb(matute::config::Rgba color)
{
    return {static_cast<std::uint8_t>(color >> 16U), static_cast<std::uint8_t>(color >> 8U), static_cast<std::uint8_t>(color)};
}

} // namespace

class TestDaemonClient : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void autostartsAndAttaches();
    void reconnectsAfterShutdown();
    void incompatibleDaemon_data();
    void incompatibleDaemon();
    void typingReachesShell();
    void scrollbackSelectionAndClipboard();
    void tallViewFillsScrollback();
    void tabsFromTheSidebar();
    void goBackWalksRecentTabs();
    void goBackFollowsFilter();
    void goBackPrefersAttention();
    void splitsFocusAndRatios();
    void middleClickSplitsUp();
    void splitRefusedWithoutRoom();
    void zoomAndDividerKeys();
    void tabKeysAndFontZoom();
    void renameTabAndRebindKeys();
    void paneHeaders();
    void paneHeaderZoom();
    void paneDragMoves();
    void dividerMenu();
    void sidebarDoubleClicks();
    void subtabsInTheSidebar();
    void foldingGroupsByHand();
    void newAndPromotedSubtabs();
    void tabFilter();
    void tabFilterModes();
    void tabFilterBellAndMenu();
    void tabSelectionAndClose();
    void newTabPicker();
    void agentBadgesAndAttention();
    void tabPeek();
    void tabPeekFollowsTheRing();
    void focusedDoneIsAcknowledged();
    void stickyTabBell();
    void colorThemeMenuPreviews();
    void tabBackgroundFollowsTheActiveTab();
    void colorThemeMenuSaves();
    void desktopNotifications();
    void notifierBookkeeping();
    void oscNotificationsAndAttach();
    void closingABusyPaneAsks();
    void findInScrollback();
    void commandMarksAndCopies();
    void commandPaletteRunsActions();
    void customButtonsRunCommands();
    void combosRunInOrder();
    void middleGestures();
    void mainMenuAboutAndQuitAll();
    void disconnectedAndTakenOverCards();
    void silentDaemonTimesOut();
    void inputQueueIsBounded();
    void closingAGroupWithoutTheDaemon();
    void incompatibleCard();
    void reattachRestoresEverything();
    void restartsARealOldDaemon();

private:
    // The view's visible text, one line per row.
    static QString screenText(const matute::client::TerminalView& view);

    // Sizes, shows and starts a window (it connects and attaches).
    static void startWindow(matute::client::MainWindow& window, QSize size);

    // Waits until the window is attached with its first tab; false on timeout.
    static bool waitForFirstTab(const matute::client::MainWindow& window);

    // Waits until the window shows its focused pane; nullptr on timeout.
    static matute::client::TerminalView* waitForFocusedView(const matute::client::MainWindow& window);

    // Opens tabs until there is one per name and gives them the names, in
    // order; false on timeout.
    static bool openNamedTabs(matute::client::MainWindow& window, std::span<const QString> names);

    // Shuts the daemon down through the client and waits for the socket to go.
    void shutdownDaemon(DaemonClient& client);

    QTemporaryDir m_dir;
    QString m_socket;
};

void TestDaemonClient::initTestCase()
{
    QVERIFY(m_dir.isValid());
    const QString runtime = m_dir.filePath(QStringLiteral("runtime"));
    QVERIFY(QDir().mkpath(runtime));
    QVERIFY(::chmod(runtime.toLocal8Bit().constData(), 0700) == 0);
    m_socket = runtime + QStringLiteral("/matuted.sock");
    const QString shell = m_dir.filePath(QStringLiteral("shell.sh"));
    QFile script(shell);
    QVERIFY(script.open(QIODevice::WriteOnly));
    // "sleep" starts a foreground program (close confirmations need one); set -m
    // gives it its own process group, like job control in an interactive shell.
    script.write("#!/bin/sh\nset -m\necho \"client test ready\"\nwhile IFS= read -r line; do echo \"got:$line\"; [ \"$line\" = sleep ] && sleep 60; [ \"$line\" = track ] && printf '\\033[?1000h'; done\n");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    // The client finds the socket and the daemon binary through these; the
    // daemon it starts inherits them.
    qputenv("MATUTE_RUNTIME_DIR", runtime.toLocal8Bit());
    qputenv("MATUTE_DAEMON", MATUTED_PATH);
    qputenv("MATUTE_SHELL", shell.toLocal8Bit());

    // run.sh exports the dev daemon's state directory: the session file,
    // saved scrollback and web token there are not this test's to touch.
    qputenv("MATUTE_STATE_DIR", m_dir.filePath(QStringLiteral("state")).toLocal8Bit());

    // Every test starts a daemon anew in the same runtime directory: none
    // may get the previous test's tabs back.
    qputenv("MATUTE_SESSION_RESTORE", "0");

    qunsetenv("MATUTE_SOCKET");
    qunsetenv("MATUTE_LOG_FILE");

    // The user's own config.toml (keybindings, ...) must not leak in; tests
    // that save settings write them here.
    qputenv("MATUTE_CONFIG_DIR", m_dir.filePath(QStringLiteral("matute-config")).toLocal8Bit());

    // MainWindow reads (and on close writes) QSettings: keep them in the temp dir.
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_dir.filePath(QStringLiteral("config")));
}

void TestDaemonClient::cleanupTestCase()
{
    // If a test failed midway, don't leave a detached daemon behind.
    if (QFile::exists(m_socket)) {
        DaemonClient client;
        QSignalSpy attached(&client, &DaemonClient::attached);
        client.start();

        if (attached.wait(10000)) {
            shutdownDaemon(client);
        }
    }
}

void TestDaemonClient::startWindow(matute::client::MainWindow& window, QSize size)
{
    window.resize(size);
    window.show();
    window.start();
}

bool TestDaemonClient::waitForFirstTab(const matute::client::MainWindow& window)
{
    return QTest::qWaitFor(
        [&window] {
            return window.daemon().state() == DaemonClient::State::Attached && window.currentLayout().tabs.size() == 1;
        },
        15000
    );
}

matute::client::TerminalView* TestDaemonClient::waitForFocusedView(const matute::client::MainWindow& window)
{
    const auto view = [&window] {
        return window.terminalArea().viewFor(window.terminalArea().focusedPane());
    };

    const bool shown = QTest::qWaitFor(
        [&view] {
            return view() != nullptr && view()->isVisible();
        },
        15000
    );

    return shown ? view() : nullptr;
}

bool TestDaemonClient::openNamedTabs(matute::client::MainWindow& window, std::span<const QString> names)
{
    const auto& layout = window.currentLayout();

    while (layout.tabs.size() < names.size()) {
        const std::size_t wanted = layout.tabs.size() + 1;
        window.runAction(matute::client::Action::NewTab);

        const bool opened = QTest::qWaitFor([&layout, wanted] {
            return layout.tabs.size() == wanted;
        }, 10000);

        if (!opened) {
            return false;
        }
    }

    for (std::size_t i = 0; i < names.size(); ++i) {
        Q_EMIT window.tabList().renameRequested(layout.tabs.at(i).id, names[i]);
    }

    return QTest::qWaitFor([&layout, names] {
        return layout.tabs.back().name == names.back();
    }, 5000);
}

void TestDaemonClient::shutdownDaemon(DaemonClient& client)
{
    client.request(QStringLiteral("daemon.shutdown"), {});

    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(m_socket), 10000);
}

void TestDaemonClient::incompatibleDaemon_data()
{
    QTest::addColumn<bool>("refuseHello");
    QTest::newRow("version mismatch") << true;
    QTest::newRow("attach refused") << false;
}

// A fake daemon in this process: answers hello with a version mismatch (like
// a daemon from another release), or accepts hello but refuses session.attach.
// The client must stop in Incompatible with a message, not retry or sit there.
void TestDaemonClient::incompatibleDaemon()
{
    QFETCH(bool, refuseHello);
    FakeDaemon fake(refuseHello ? FakeMode::RefuseHello : FakeMode::RefuseAttach);
    QVERIFY(fake.isListening());
    DaemonClient client;
    client.start();
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), DaemonClient::State::Incompatible, 5000);
    QVERIFY(client.detail().contains(refuseHello ? QStringLiteral("protocol 1") : QStringLiteral("refused to attach")));

    // The peer is this test process, so the pid is ours; restarting refuses
    // to signal anything that isn't matuted.
    QCOMPARE(client.daemonPid(), ::getpid());
    const auto restarted = client.restartDaemon();
    QVERIFY(!restarted);
    QVERIFY(restarted.error().contains(QStringLiteral("not matuted")));

    // No retries from Incompatible, and reconnect() doesn't leave it either.
    client.reconnect();
    QTest::qWait(DaemonClient::kRetryMs + 200);
    QCOMPARE(client.state(), DaemonClient::State::Incompatible);
}

void TestDaemonClient::autostartsAndAttaches()
{
    QVERIFY(!QFile::exists(m_socket));
    DaemonClient client;
    QSignalSpy attached(&client, &DaemonClient::attached);
    QSignalSpy updates(&client, &DaemonClient::screenUpdate);
    client.start();
    QVERIFY(attached.wait(15000));
    QCOMPARE(client.state(), DaemonClient::State::Attached);

    // create_tab_if_empty: a fresh daemon gets one tab with one pane.
    const auto layout = attached.at(0).at(0).value<matute::protocol::Layout>();
    QCOMPARE(layout.tabs.size(), std::size_t{1});
    const matute::protocol::PaneId pane = layout.tabs.front().focusedPane;
    QCOMPARE(attached.at(0).at(1).value<QList<QJsonObject>>().size(), 1);

    // The first update of the visible pane is a full snapshot.
    QTRY_VERIFY_WITH_TIMEOUT(!updates.isEmpty(), 10000);
    const auto first = updates.at(0).at(0).value<matute::protocol::ScreenUpdate>();
    QCOMPARE(first.pane, pane);
    QVERIFY(first.full);

    // Requests get their replies through the callback.
    std::optional<DaemonClient::Reply> reply;

    client.request(QStringLiteral("pane.info"), {{QStringLiteral("pane"), static_cast<qint64>(pane)}}, [&reply](const DaemonClient::Reply& r) {
        reply = r;
    });

    QTRY_VERIFY_WITH_TIMEOUT(reply.has_value(), 5000);
    QVERIFY(reply->has_value());
    QVERIFY((*reply)->toObject().contains(QLatin1String("shell_pid")));

    // Errors come back as RpcError.
    std::optional<DaemonClient::Reply> error;

    client.request(QStringLiteral("pane.info"), {{QStringLiteral("pane"), 999999}}, [&error](const DaemonClient::Reply& r) {
        error = r;
    });

    QTRY_VERIFY_WITH_TIMEOUT(error.has_value(), 5000);
    QVERIFY(!error->has_value());
    QCOMPARE(error->error().code, -32003);
}

void TestDaemonClient::reconnectsAfterShutdown()
{
    DaemonClient client;
    QSignalSpy attached(&client, &DaemonClient::attached);
    QSignalSpy states(&client, &DaemonClient::stateChanged);
    client.start();
    QVERIFY(attached.wait(15000));

    // The daemon goes away: the client notices, starts a new one and attaches again.
    shutdownDaemon(client);
    QTRY_VERIFY_WITH_TIMEOUT(attached.size() == 2, 15000);

    const bool sawDisconnect = std::ranges::any_of(states, [](const QList<QVariant>& arguments) {
        return arguments.at(0).value<DaemonClient::State>() == DaemonClient::State::Disconnected;
    });

    QVERIFY(sawDisconnect);
    shutdownDaemon(client);
}

QString TestDaemonClient::screenText(const matute::client::TerminalView& view)
{
    const auto& model = view.model();
    QString text;

    for (std::uint32_t y = 0; y < model.rows(); ++y) {
        if (const auto* row = model.rowAt(model.historyRows() + y)) {
            for (const auto& styled : row->runs) {
                text += styled.run.text;
            }
        }

        text += QLatin1Char('\n');
    }

    return text;
}

void TestDaemonClient::typingReachesShell()
{
    matute::client::MainWindow window;
    window.show();
    window.start();
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(view->model().ready(), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("client test ready")), 10000);

    // Synthesized keys have no scan code: this goes through the Qt key fallback.
    QTest::keyClicks(view, QStringLiteral("hello"));
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:hello")), 10000);

    // An IME commit is typed text.
    QInputMethodEvent commit;
    commit.setCommitString(QStringLiteral("日本"));
    QCoreApplication::sendEvent(view, &commit);
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:日本")), 10000);

    // Dropped files paste their shell-quoted paths, accepted as a copy even
    // when the source proposes a move.
    QMimeData dropped;

    dropped.setUrls({
        QUrl::fromLocalFile(QStringLiteral("/tmp/shot one.png")),
        QUrl::fromLocalFile(QStringLiteral("/tmp/b.jpg")),
    });

    const QPointF center(view->width() / 2.0, view->height() / 2.0);

    // QApplication sends the drop only to the widget that accepted the
    // drag enter. Newer Qt deprecates the QPoint constructor that 6.8 has.
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    QDragEnterEvent enter(center, Qt::CopyAction | Qt::MoveAction, &dropped, Qt::LeftButton, Qt::NoModifier);
#else
    QDragEnterEvent enter(center.toPoint(), Qt::CopyAction | Qt::MoveAction, &dropped, Qt::LeftButton, Qt::NoModifier);
#endif

    QCoreApplication::sendEvent(view, &enter);
    QVERIFY(enter.isAccepted());
    QCOMPARE(enter.dropAction(), Qt::CopyAction);
    QDropEvent drop(center, Qt::CopyAction | Qt::MoveAction, &dropped, Qt::LeftButton, Qt::NoModifier);
    drop.setDropAction(Qt::MoveAction);
    QCoreApplication::sendEvent(view, &drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(drop.dropAction(), Qt::CopyAction);
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:'/tmp/shot one.png' /tmp/b.jpg")), 10000);

    // A source that can only move is refused.
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    QDragEnterEvent moveOnly(center, Qt::MoveAction, &dropped, Qt::LeftButton, Qt::NoModifier);
#else
    QDragEnterEvent moveOnly(center.toPoint(), Qt::MoveAction, &dropped, Qt::LeftButton, Qt::NoModifier);
#endif

    QCoreApplication::sendEvent(view, &moveOnly);
    QVERIFY(!moveOnly.isAccepted());

    // A second client takes over (the window stops retrying) and shuts down.
    DaemonClient other;
    QSignalSpy attached(&other, &DaemonClient::attached);
    other.start();
    QVERIFY(attached.wait(10000));
    shutdownDaemon(other);
}

namespace {

// Checks the scrollbar of a view that has scrollback and follows the live
// output, then the terminal.scrollbar modes; leaves the settings empty and the
// view following again. Callers check QTest::currentTestFailed() afterwards.
void verifyScrollbar(matute::client::MainWindow& window, matute::client::TerminalView* view)
{
    const auto& model = view->model();

    // The scrollbar: a press at the top of its track jumps to the oldest
    // row, dragging the thumb to the bottom is the live output again. Sent
    // as events: the drag needs its moves delivered while the button is down.
    const auto sendMouse = [view](QEvent::Type type, QPointF position, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, position, view->mapToGlobal(position), button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(view, &event);
    };

    const qreal barX = view->width() - 4.0;
    QVERIFY(view->scrollbarThumb().has_value());
    sendMouse(QEvent::MouseButtonPress, QPointF(barX, 4), Qt::LeftButton, Qt::LeftButton);
    QVERIFY(!model.following());
    QCOMPARE(model.viewTop(), 0U);
    sendMouse(QEvent::MouseMove, QPointF(barX, view->height() / 2.0), Qt::NoButton, Qt::LeftButton);
    QVERIFY(model.viewTop() > 0U);
    QVERIFY(!model.following());
    sendMouse(QEvent::MouseMove, QPointF(barX, view->height() + 50.0), Qt::NoButton, Qt::LeftButton);
    QVERIFY(model.following());
    sendMouse(QEvent::MouseButtonRelease, QPointF(barX, view->height() - 4.0), Qt::LeftButton, Qt::NoButton);

    // terminal.scrollbar = "always" keeps a strip for the bar: the grid gets
    // narrower, and wide again without it. "off" has no bar at all.
    const QSize overlayGrid = view->fitGrid();
    QVERIFY(window.settingsStore().save(QStringLiteral("terminal.scrollbar = \"always\"\n")));
    QTRY_VERIFY_WITH_TIMEOUT(view->fitGrid().width() < overlayGrid.width(), 5000);
    QCOMPARE(view->fitGrid().height(), overlayGrid.height());
    QTRY_COMPARE_WITH_TIMEOUT(view->sentGrid(), view->fitGrid(), 5000);
    QVERIFY(view->scrollbarThumb().has_value());
    QVERIFY(window.settingsStore().save(QStringLiteral("terminal.scrollbar = \"off\"\n")));
    QTRY_VERIFY_WITH_TIMEOUT(!view->scrollbarThumb().has_value(), 5000);
    QCOMPARE(view->fitGrid(), overlayGrid);
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_VERIFY_WITH_TIMEOUT(view->scrollbarThumb().has_value(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(view->sentGrid(), overlayGrid, 5000);
}

} // namespace

void TestDaemonClient::scrollbackSelectionAndClipboard()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(700, 300));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("client test ready")), 15000);

    // Paste 150 lines through the Ctrl+Shift+V binding.
    QString lines;

    for (int i = 1; i <= 150; ++i) {
        lines += QStringLiteral("line-%1\n").arg(i);
    }

    QGuiApplication::clipboard()->setText(lines);
    QTest::keyClick(view, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:line-150")), 15000);
    const auto& model = view->model();
    QVERIFY(model.historyRows() > 100);

    // Wheel back into history: the view stops following and fetches the rows.
    const QPointF center(view->width() / 2.0, view->height() / 2.0);
    QWheelEvent wheel(center, view->mapToGlobal(center), QPoint(), QPoint(0, 120 * 10), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(view, &wheel);
    QVERIFY(!model.following());
    QTRY_VERIFY_WITH_TIMEOUT(model.rowAt(model.viewTop()) != nullptr, 10000);

    // Double-click a word on the top visible (scrollback) row, copy it.
    const auto& metrics = view->metrics();
    const std::uint32_t row = model.viewTop();
    QVERIFY(model.cellText(row, 0) == u"g" || model.cellText(row, 0) == u"l");
    const QPoint word(static_cast<int>((metrics.padding + (metrics.cellWidth * 2)) / metrics.dpr), static_cast<int>((metrics.padding + (metrics.cellHeight / 2.0)) / metrics.dpr));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, word);
    QTest::mouseDClick(view, Qt::LeftButton, Qt::NoModifier, word);
    QVERIFY(model.hasSelection());
    QGuiApplication::clipboard()->clear();
    QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY_WITH_TIMEOUT(!QGuiApplication::clipboard()->text().isEmpty(), 5000);
    const QString copied = QGuiApplication::clipboard()->text();
    QVERIFY2(copied.startsWith(QLatin1String("got:line-")) || copied.startsWith(QLatin1String("line-")), qPrintable(copied));
    QVERIFY(!copied.contains(QLatin1Char(' ')));

    // terminal.copy-on-select copies directly to CLIPBOARD on release. Click a
    // different row so the click counter starts fresh instead of triple-clicking.
    QVERIFY(window.settingsStore().save(QStringLiteral("[terminal]\ncopy-on-select = true\n")));
    QTRY_VERIFY_WITH_TIMEOUT(matute::client::theme::settings().copyOnSelect, 5000);
    QGuiApplication::clipboard()->clear();
    const QPoint secondWord(word.x(), word.y() + static_cast<int>(metrics.cellHeight / metrics.dpr));
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, secondWord);
    QTest::mouseDClick(view, Qt::LeftButton, Qt::NoModifier, secondWord);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, secondWord);
    QTRY_VERIFY_WITH_TIMEOUT(!QGuiApplication::clipboard()->text().isEmpty(), 5000);
    const QString autoCopied = QGuiApplication::clipboard()->text();
    QVERIFY2(autoCopied.startsWith(QLatin1String("got:line-")) || autoCopied.startsWith(QLatin1String("line-")), qPrintable(autoCopied));
    QVERIFY(!autoCopied.contains(QLatin1Char(' ')));
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_VERIFY_WITH_TIMEOUT(!matute::client::theme::settings().copyOnSelect, 5000);

    // Scrolled back, the Bottom button shows.
    QVERIFY(view->jumpButton() != nullptr);

    // Typing returns to the live output, and the button goes.
    QTest::keyClick(view, Qt::Key_A);
    QVERIFY(model.following());
    QVERIFY(view->jumpButton() == nullptr);

    // Clicking the Bottom button returns to the live output too, and
    // terminal.jump-to-bottom = false keeps it hidden.
    QCoreApplication::sendEvent(view, &wheel);
    QVERIFY(!model.following());
    QVERIFY(view->jumpButton() != nullptr);
    QTest::mouseClick(view->jumpButton(), Qt::LeftButton);
    QVERIFY(model.following());
    QVERIFY(view->jumpButton() == nullptr);
    QVERIFY(window.settingsStore().save(QStringLiteral("terminal.jump-to-bottom = false\n")));
    QTRY_VERIFY_WITH_TIMEOUT(!matute::client::theme::settings().jumpToBottom, 5000);
    QCoreApplication::sendEvent(view, &wheel);
    QVERIFY(!model.following());
    QVERIFY(view->jumpButton() == nullptr);
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_VERIFY_WITH_TIMEOUT(matute::client::theme::settings().jumpToBottom, 5000);
    QVERIFY(view->jumpButton() != nullptr);
    QTest::keyClick(view, Qt::Key_A);
    QVERIFY(model.following());

    // The scrollbar's track and thumb, and the terminal.scrollbar modes.
    verifyScrollbar(window, view);

    if (QTest::currentTestFailed()) {
        return;
    }

    // Over a mouse-tracking program Shift selects, and a plain click (the
    // program's) still clears that selection. QTest's double click is the
    // event alone, so each gets its release (the view takes a double click
    // while a press is in progress as already counted), and the selecting
    // one its first click, on a row no earlier click counted.
    QTest::keyClick(view, Qt::Key_Return);
    QTest::keyClicks(view, QStringLiteral("track"));
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(model.modes().mouseTracking, 10000);
    QTest::mouseDClick(view, Qt::LeftButton, Qt::NoModifier, word);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, word);
    QVERIFY(!model.hasSelection());
    const QPoint thirdWord(word.x(), word.y() + (2 * static_cast<int>(metrics.cellHeight / metrics.dpr)));
    QTest::mouseClick(view, Qt::LeftButton, Qt::ShiftModifier, thirdWord);
    QTest::mouseDClick(view, Qt::LeftButton, Qt::ShiftModifier, thirdWord);
    QTest::mouseRelease(view, Qt::LeftButton, Qt::ShiftModifier, thirdWord);
    QVERIFY(model.hasSelection());
    QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, word);
    QVERIFY(!model.hasSelection());

    DaemonClient other;
    QSignalSpy attached(&other, &DaemonClient::attached);
    other.start();
    QVERIFY(attached.wait(10000));
    shutdownDaemon(other);
}

QTEST_MAIN(TestDaemonClient)
#include "test_daemon_client.moc"

// Tabs through the sidebar and the bindings against a real daemon: new tab,
// cycling, rename (signal and inline editor), reorder, click to activate,
// close via the row's "x".
void TestDaemonClient::tallViewFillsScrollback()
{
    // More rows than one pane.read_rows page holds (200, less the margin
    // fetched above the view).
    matute::client::MainWindow window;
    startWindow(window, QSize(700, 4500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("client test ready")), 15000);
    const auto& model = view->model();
    QTRY_VERIFY_WITH_TIMEOUT(model.rows() > 200, 10000);

    QString lines;

    for (int i = 1; i <= 600; ++i) {
        lines += QStringLiteral("line-%1\n").arg(i);
    }

    QGuiApplication::clipboard()->setText(lines);
    QTest::keyClick(view, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:line-600")), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(model.historyRows() > 2 * std::uint32_t{model.rows()}, 10000);

    // A page back (all but one row in view is scrollback): every row
    // arrives, not only the first page's.
    QTest::keyClick(view, Qt::Key_PageUp, Qt::ShiftModifier);
    QVERIFY(!model.following());
    QTRY_VERIFY_WITH_TIMEOUT(model.missingHistory(model.viewTop(), model.rows()).empty(), 10000);
}

void TestDaemonClient::tabsFromTheSidebar()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    const TabId first = layout.tabs.front().id;

    // New tabs go to the end and become active (action and key binding).
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTest::keyClick(view, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    QCOMPARE(layout.activeTab, layout.tabs.back().id);

    // Next wraps around to the first tab; previous goes back to the last.
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, first, 5000);
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.back().id, 5000);

    // Rename, then clear the name in the inline editor: automatic again.
    matute::client::TabList& tabs = window.tabList();
    Q_EMIT tabs.renameRequested(first, QStringLiteral("renamed"));
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.front().name, QStringLiteral("renamed"), 5000);
    QVERIFY(layout.tabs.front().customName);
    tabs.startRename(first);
    auto* editor = tabs.findChild<QLineEdit*>();
    QVERIFY(editor != nullptr && editor->isVisible());
    QCOMPARE(editor->text(), QStringLiteral("renamed"));
    editor->clear();
    QTest::keyClick(editor, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!layout.tabs.front().customName, 5000);
    QVERIFY(!editor->isVisible());

    // Escape cancels.
    tabs.startRename(first);
    editor->setText(QStringLiteral("not this"));
    QTest::keyClick(editor, Qt::Key_Escape);
    QVERIFY(!editor->isVisible());
    QTest::qWait(200);
    QVERIFY(!layout.tabs.front().customName);

    // Reorder: the first tab moves to the end.
    Q_EMIT tabs.moveRequested(first, 2);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.back().id, first, 5000);

    // A click on its row activates it; a click on its "x" closes it (asking
    // with tabs.confirm-close on, even for an idle tab).
    setConfirmTabClose(true);
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(layout.tabs.front().id).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.front().id, 5000);
    QTest::mouseMove(&tabs, tabs.rowRect(first).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(first).center());

    // ... after confirming: Escape keeps the tab; Close Tab has the focus,
    // so Enter closes it.
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay()->button(QStringLiteral("Close Tab"))->hasFocus(), 5000);
    QTest::keyClick(window.overlay()->button(QStringLiteral("Close Tab")), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);
    QTest::qWait(200);
    QCOMPARE(layout.tabs.size(), std::size_t{3});
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(first).center());
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QVERIFY(window.overlay()->findChild<QLabel*>() != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay()->button(QStringLiteral("Close Tab"))->hasFocus(), 5000);
    QTest::keyClick(window.overlay()->button(QStringLiteral("Close Tab")), Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 5000);
    QVERIFY(std::ranges::find(layout.tabs, first, &matute::protocol::TabLayout::id) == layout.tabs.end());
    setConfirmTabClose(false);
    shutdownDaemon(window.daemon());
}

// Go Back (the action the sidebar button runs) against a real daemon: it
// walks the tabs by last visit, and a tab counts as visited only after the
// visit delay.
void TestDaemonClient::goBackWalksRecentTabs()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    const TabId first = layout.tabs.front().id;

    // Three tabs, the last one active after a quick pass through the first.
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, first, 5000);
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.back().id, 5000);

    // Go Back walks the tabs by last visit. Tabs passed through quicker than
    // the visit delay keep their place, so a second step goes further back
    // rather than returning.
    const TabId middle = layout.tabs.at(1).id;
    const TabId last = layout.tabs.back().id;
    QTRY_COMPARE_WITH_TIMEOUT(window.recentTabs().front(), last, 5000);
    QCOMPARE(window.recentTabs().size(), std::size_t{3});
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, window.recentTabs().at(1), 5000);
    const TabId second = layout.activeTab;
    const TabId third = second == first ? middle : first;
    QCOMPARE(window.recentTabs().at(2), third);
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, third, 5000);
    QCOMPARE(window.recentTabs().front(), last);

    // Staying on a tab for the delay makes it the most recent one; going
    // back from it then returns to the tab used before.
    QTRY_COMPARE_WITH_TIMEOUT(window.recentTabs().front(), third, 5000);
    QCOMPARE(window.recentTabs().at(1), last);
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, last, 5000);
    shutdownDaemon(window.daemon());
}

// Go Back and Next/Previous Tab while the sidebar filter is set: they walk
// only the tabs the filter shows, leave the filter alone, and do nothing with
// no other tab shown (the Go Back button is dimmed then).
void TestDaemonClient::goBackFollowsFilter()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    QLineEdit* filter = window.sidebar().filterField();

    const std::array names = {QStringLiteral("qxone"), QStringLiteral("zvtwo"), QStringLiteral("zvthree"), QStringLiteral("qxfour")};
    QVERIFY(openNamedTabs(window, names));
    const TabId qxOne = layout.tabs.at(0).id;
    const TabId zvTwo = layout.tabs.at(1).id;
    const TabId zvThree = layout.tabs.at(2).id;
    const TabId qxFour = layout.tabs.at(3).id;

    // The names are unusual on purpose: the filter also looks at pane titles
    // and directories, which must not match by accident.
    window.runAction(Action::GoToTab2);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, zvTwo, 5000);
    filter->setText(QStringLiteral("zvth"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{zvThree});
    QVERIFY(window.titleBar().actions().goBackEnabled());

    // The active tab is hidden: Go Back lands on the only tab shown, and
    // the filter stays.
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, zvThree, 5000);
    QCOMPARE(filter->text(), QStringLiteral("zvth"));

    // No other tab is shown: the button dims, and Go Back and the tab
    // cycling stay put.
    QVERIFY(!window.titleBar().actions().goBackEnabled());

    // Clicks on the dimmed button don't fall through to the title bar (a
    // double-click there maximizes the window).
    for (auto* button : window.titleBar().actions().findChildren<matute::client::IconButton*>()) {
        if (button->accessibleName() == QLatin1String("Go Back")) {
            QTest::mouseDClick(button, Qt::LeftButton);
        }
    }

    QVERIFY(!window.isMaximized());
    window.runAction(Action::GoBack);
    window.runAction(Action::NextTab);
    window.runAction(Action::PreviousTab);
    QTest::qWait(300);
    QCOMPARE(layout.activeTab, zvThree);

    // Two tabs shown: repeated Go Back only ever moves between them.
    filter->setText(QStringLiteral("qx"));
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{qxOne, qxFour}));
    QVERIFY(window.titleBar().actions().goBackEnabled());
    window.runAction(Action::GoBack);
    QTRY_VERIFY_WITH_TIMEOUT(layout.activeTab == qxOne || layout.activeTab == qxFour, 5000);
    const TabId landed = layout.activeTab;
    const TabId other = landed == qxOne ? qxFour : qxOne;
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, other, 5000);
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, landed, 5000);
    QCOMPARE(filter->text(), QStringLiteral("qx"));

    // Next and Previous Tab cycle through the tabs shown too, wrapping past
    // the hidden ones in list order.
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, other, 5000);
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, landed, 5000);
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, other, 5000);

    // From a hidden tab they go to the nearest shown one in their direction.
    filter->clear();
    window.runAction(Action::GoToTab2);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, zvTwo, 5000);
    filter->setText(QStringLiteral("qx"));
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, qxFour, 5000);
    filter->clear();
    window.runAction(Action::GoToTab3);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, zvThree, 5000);
    filter->setText(QStringLiteral("qx"));
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, qxOne, 5000);
    const TabId settled = layout.activeTab;

    // A filter matching nothing leaves nowhere to go.
    filter->setText(QStringLiteral("zzz"));
    QVERIFY(tabs.visibleTabs().empty());
    QVERIFY(!window.titleBar().actions().goBackEnabled());
    window.runAction(Action::GoBack);
    window.runAction(Action::NextTab);
    QTest::qWait(300);
    QCOMPARE(layout.activeTab, settled);

    // Clearing the filter brings every tab, and the button, back.
    filter->clear();
    QVERIFY(window.titleBar().actions().goBackEnabled());
    shutdownDaemon(window.daemon());
}

// Splits against a real daemon: split right and down, the widget tree
// follows the layout (views reused), focus moves by direction and by click,
// a dragged ratio reaches the daemon, closing a pane collapses the tree.
void TestDaemonClient::splitsFocusAndRatios()
{
    using matute::client::Action;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    matute::client::TerminalView* firstView = waitForFocusedView(window);
    QVERIFY(firstView != nullptr);
    const auto& layout = window.currentLayout();
    const auto& area = window.terminalArea();
    const PaneId first = area.focusedPane();

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    // Split right: a horizontal split, the new pane focused, the first view reused.
    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    QCOMPARE(activeRoot().orientation, matute::protocol::Orientation::Horizontal);
    const PaneId right = activeRoot().children.at(1).pane;
    QCOMPARE(area.focusedPane(), right);
    QCOMPARE(area.viewFor(first), firstView);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(right) != nullptr && area.viewFor(right)->isVisible(), 5000);
    QVERIFY(firstView->dimmed());
    QVERIFY(!area.viewFor(right)->dimmed());
    QVERIFY(area.viewFor(right)->mapTo(&window, QPoint()).x() > firstView->mapTo(&window, QPoint()).x());

    // Split the right pane down: nested vertical split under it.
    window.runAction(Action::SplitDown);
    QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(activeRoot()).size(), std::size_t{3}, 10000);
    const PaneId bottom = area.focusedPane();
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(bottom) != nullptr && area.viewFor(bottom)->isVisible(), 5000);
    QVERIFY(area.viewFor(bottom)->mapTo(&window, QPoint()).y() > area.viewFor(right)->mapTo(&window, QPoint()).y());

    // The root split keeps its 50/50 although its right child became a split.
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(area.viewFor(bottom)->width() - firstView->width()) <= firstView->width() / 20, 5000);

    // Focus moves: up, then left; left again at the edge does nothing.
    window.runAction(Action::FocusUp);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), right, 5000);
    window.runAction(Action::FocusLeft);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), first, 5000);
    window.runAction(Action::FocusLeft);
    QTest::qWait(200);
    QCOMPARE(area.focusedPane(), first);

    // Clicking a pane focuses it.
    QTest::mouseClick(area.viewFor(bottom), Qt::LeftButton, {}, QPoint(30, 30));
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), bottom, 5000);

    // A finished divider drag sends the new ratios; the layout keeps them.
    const matute::protocol::NodeId rootId = activeRoot().id;
    matute::client::Splitter* splitter = area.splitterFor(rootId);
    QVERIFY(splitter != nullptr);
    splitter->setRatios({0.3, 0.7});
    Q_EMIT splitter->dragFinished();
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.3) < 1e-6, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs((firstView->width() / static_cast<double>(splitter->width())) - 0.3) < 0.02, 5000);

    // Double-clicking the divider goes back to equal shares (a plain split
    // has no layout shares to go back to).
    QTest::mouseDClick(splitter->handle(1), Qt::LeftButton, {}, splitter->handle(1)->rect().center());
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.5) < 1e-6, 5000);
    QVERIFY(std::abs(splitter->ratios().at(0) - 0.5) < 1e-6);

    // Closing the bottom pane (only its shell runs: no question) collapses
    // the nested split; its view goes away.
    window.runAction(Action::ClosePane);
    QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(activeRoot()).size(), std::size_t{2}, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(bottom) == nullptr, 5000);
    QCOMPARE(area.viewFor(first), firstView);
    shutdownDaemon(window.daemon());
}

// Middle-clicking the sidebar's Split Down button splits up: the new pane
// goes above the focused one, which keeps its view; closing it gives the
// root split its shares back at once.
void TestDaemonClient::middleClickSplitsUp()
{
    using matute::client::Action;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    matute::client::TerminalView* firstView = waitForFocusedView(window);
    QVERIFY(firstView != nullptr);
    const auto& layout = window.currentLayout();
    const auto& area = window.terminalArea();
    const PaneId first = area.focusedPane();

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    // A right split to put the new pane's split inside, focus back on the left.
    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId right = area.focusedPane();
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(right) != nullptr && area.viewFor(right)->isVisible(), 5000);
    window.runAction(Action::FocusLeft);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), first, 5000);
    matute::client::Splitter* splitter = area.splitterFor(activeRoot().id);
    QVERIFY(splitter != nullptr);

    // Uneven root shares first, to see them come back when the split closes.
    splitter->setRatios({0.3, 0.7});
    Q_EMIT splitter->dragFinished();
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.3) < 1e-6, 5000);

    QAbstractButton* splitDownButton = nullptr;

    for (auto* button : window.titleBar().actions().findChildren<matute::client::IconButton*>()) {
        if (button->accessibleName() == QLatin1String("Split Down")) {
            splitDownButton = button;
        }
    }

    QVERIFY(splitDownButton != nullptr);
    QTest::mouseClick(splitDownButton, Qt::MiddleButton);
    QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(activeRoot()).size(), std::size_t{3}, 10000);
    const PaneId above = area.focusedPane();
    QCOMPARE(matute::protocol::panesInOrder(activeRoot()).front(), above);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(above) != nullptr && area.viewFor(above)->isVisible(), 5000);
    QVERIFY(area.viewFor(above)->mapTo(&window, QPoint()).y() < firstView->mapTo(&window, QPoint()).y());
    QCOMPARE(area.viewFor(first), firstView);

    // Closing it collapses the nested split back into the root, which must
    // size its children from the ratios at once, not by QSplitter's rules.
    window.runAction(Action::ClosePane);
    QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(activeRoot()).size(), std::size_t{2}, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(above) == nullptr, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs((area.frameFor(first)->width() / static_cast<double>(splitter->width())) - 0.3) < 0.02, 5000);
    shutdownDaemon(window.daemon());
}

// The keyboard-only pane actions: moving a divider and zooming a pane (and
// the zoom ending when the focus moves).
void TestDaemonClient::zoomAndDividerKeys()
{
    using matute::client::Action;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    matute::client::TerminalView* firstView = waitForFocusedView(window);
    QVERIFY(firstView != nullptr);
    const auto& layout = window.currentLayout();
    auto& area = window.terminalArea();
    const PaneId first = area.focusedPane();

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId right = area.focusedPane();
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(right) != nullptr && area.viewFor(right)->isVisible(), 5000);

    // The right pane is the last child: its divider is the one before it,
    // and Left grows it (the daemon gets the new shares).
    window.runAction(Action::ResizeLeft);
    QTRY_VERIFY_WITH_TIMEOUT(activeRoot().ratios.at(0) < 0.49, 5000);

    // Up/Down have no vertical split to move here.
    QVERIFY(!area.moveDivider(matute::client::TerminalArea::Direction::Up));

    // Zoom: the left pane hides, the right one fills the tab with its header
    // and no dimming, the title bar says so; the daemon's layout is untouched.
    window.runAction(Action::ToggleZoom);
    QCOMPARE(area.zoomedPane(layout.activeTab), right);
    QTRY_VERIFY_WITH_TIMEOUT(!area.frameFor(first)->isVisible(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(right)->width() >= area.width() - 2, 5000);
    QVERIFY(area.frameFor(right)->header()->isVisible());
    QVERIFY(window.titleBar().info().zoomed);
    QCOMPARE(matute::protocol::panesInOrder(activeRoot()).size(), std::size_t{2});
    QVERIFY(!area.moveDivider(matute::client::TerminalArea::Direction::Left));

    // Toggling again shows the split with its shares.
    window.runAction(Action::ToggleZoom);
    QCOMPARE(area.zoomedPane(layout.activeTab), PaneId{0});
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(first)->isVisible(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(right)->width() < area.width() * 0.6, 5000);

    // Moving the focus out of a zoomed pane ends the zoom.
    window.runAction(Action::ToggleZoom);
    window.runAction(Action::FocusLeft);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), first, 5000);
    QCOMPARE(area.zoomedPane(layout.activeTab), PaneId{0});
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(right)->isVisible(), 5000);
    QVERIFY(!window.titleBar().info().zoomed);
    shutdownDaemon(window.daemon());
}

// The keyboard-only tab actions: going to and moving tabs, closing the active
// tab, and the session font zoom.
void TestDaemonClient::tabKeysAndFontZoom()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& layout = window.currentLayout();
    auto& area = window.terminalArea();

    // Alt+9 is the last tab, Alt+1 the first; Ctrl+Shift+PgDn moves the
    // active tab down; Alt+N past the end does nothing.
    const TabId firstTab = layout.activeTab;
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    window.runAction(Action::GoToTab1);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, firstTab, 5000);
    window.runAction(Action::GoToLastTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.back().id, 5000);
    window.runAction(Action::GoToTab1);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, firstTab, 5000);
    window.runAction(Action::MoveTabUp);
    window.runAction(Action::MoveTabDown);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.at(1).id, firstTab, 5000);
    window.runAction(Action::GoToTab8);
    QTest::qWait(200);
    QCOMPARE(layout.activeTab, firstTab);

    // A tab with one pane has nothing to zoom.
    window.runAction(Action::GoToLastTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.back().id, 5000);
    QVERIFY(!area.toggleZoom());

    // Ctrl+Shift+Q closes the active (idle) tab without asking.
    setConfirmTabClose(false);
    const TabId closing = layout.activeTab;
    window.runAction(Action::CloseTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QVERIFY(std::ranges::find(layout.tabs, closing, &matute::protocol::TabLayout::id) == layout.tabs.end());

    // Font zoom: bigger cells, then back to font.size.
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    const int cellHeight = view->metrics().cellHeight;
    window.runAction(Action::FontBigger);
    window.runAction(Action::FontBigger);
    QCOMPARE(matute::client::theme::fontZoom(), 2);
    QVERIFY(view->metrics().cellHeight > cellHeight);
    window.runAction(Action::FontReset);
    QCOMPARE(matute::client::theme::fontZoom(), 0);
    QCOMPARE(view->metrics().cellHeight, cellHeight);
    shutdownDaemon(window.daemon());
}

// Ctrl+Shift+R renames the active tab in the sidebar, showing it for the
// edit when hidden (and hiding it again) and clearing a filter that hides
// the tab; [keybindings] saved in the settings apply at once, tooltips too.
void TestDaemonClient::renameTabAndRebindKeys()
{
    using matute::client::Action;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();
    auto* editor = tabs.findChild<QLineEdit*>();
    QVERIFY(editor != nullptr);

    // Hidden sidebar: shown for the edit, hidden again after Enter.
    window.setSidebarVisible(false);
    window.runAction(Action::RenameTab);
    QVERIFY(window.sidebarVisible());
    QTRY_VERIFY_WITH_TIMEOUT(editor->isVisible() && editor->hasFocus(), 5000);
    editor->setText(QStringLiteral("named"));
    QTest::keyClick(editor, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.front().name, QStringLiteral("named"), 5000);
    QVERIFY(!window.sidebarVisible());

    // A filter hiding the tab is cleared; a visible sidebar stays.
    window.setSidebarVisible(true);
    window.sidebar().filterField()->setText(QStringLiteral("zzz"));
    QVERIFY(tabs.rowRect(layout.activeTab).isNull());
    window.runAction(Action::RenameTab);
    QVERIFY(window.sidebar().filterField()->text().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(editor->isVisible(), 5000);
    QTest::keyClick(editor, Qt::Key_Escape);
    QVERIFY(!editor->isVisible());
    QVERIFY(window.sidebarVisible());
    QCOMPARE(layout.tabs.front().name, QStringLiteral("named"));

    // Rebinding through the settings file applies at once.
    QVERIFY(window.settingsStore().save(QStringLiteral("[keybindings]\nrename-tab = \"f2\"\nnew-tab = \"\"\n")));
    QTRY_COMPARE_WITH_TIMEOUT(matute::client::shortcutText(Action::RenameTab), QStringLiteral("F2"), 5000);
    QVERIFY(matute::client::shortcutText(Action::NewTab).isEmpty());
    QVERIFY(!window.titleBar().actions().newTabButton()->toolTip().contains(QStringLiteral("Ctrl+Shift+T")));
    view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTest::keyClick(view, Qt::Key_F2);
    QTRY_VERIFY_WITH_TIMEOUT(editor->isVisible(), 5000);
    QTest::keyClick(editor, Qt::Key_Escape);
    QTest::keyClick(view, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::qWait(300);
    QCOMPARE(layout.tabs.size(), std::size_t{1});

    // Back to the defaults.
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_COMPARE_WITH_TIMEOUT(matute::client::shortcutText(Action::NewTab), QStringLiteral("Ctrl+Shift+T"), 5000);
    QVERIFY(window.titleBar().actions().newTabButton()->toolTip().contains(QStringLiteral("Ctrl+Shift+T")));
    shutdownDaemon(window.daemon());
}

// Splitting right until a pane can't be halved: the next split is refused
// (no request, the tab row flashes) and the sidebar keeps its width instead
// of being squeezed by the panes' minimum sizes.
void TestDaemonClient::splitRefusedWithoutRoom()
{
    using matute::client::Action;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& layout = window.currentLayout();
    const auto& area = window.terminalArea();
    const int sidebarWidth = window.sidebar().width();

    const auto paneCount = [&layout] {
        return matute::protocol::panesInOrder(std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root).size();
    };

    // Each split halves the focused (newest) pane, so this ends well before the limit.
    for (int i = 0; i < 16 && area.hasRoomToSplit(area.focusedPane(), true); ++i) {
        const std::size_t before = paneCount();
        window.runAction(Action::SplitRight);
        QTRY_COMPARE_WITH_TIMEOUT(paneCount(), before + 1, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(area.focusedPane()) != nullptr && area.viewFor(area.focusedPane())->isVisible(), 5000);
    }

    QVERIFY(!area.hasRoomToSplit(area.focusedPane(), true));
    const std::size_t panes = paneCount();
    window.runAction(Action::SplitRight);
    QTest::qWait(300);
    QCOMPARE(paneCount(), panes);
    QCOMPARE(window.sidebar().width(), sidebarWidth);
    shutdownDaemon(window.daemon());
}

// Pane headers: shown only while the tab is split, labeled from pane.meta;
// a press focuses the pane, the x closes it (a shell: no question); the
// strip along a header's top edge moves the divider above it.
void TestDaemonClient::paneHeaders()
{
    using matute::client::Action;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& area = window.terminalArea();
    const auto& layout = window.currentLayout();
    const PaneId first = area.focusedPane();
    QVERIFY(!area.frameFor(first)->header()->isVisible());

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId right = activeRoot().children.at(1).pane;
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(right) != nullptr && area.frameFor(right)->header()->isVisible(), 5000);
    QVERIFY(area.frameFor(first)->header()->isVisible());
    QVERIFY(!area.frameFor(first)->header()->title().isEmpty());

    // A press on the first pane's header focuses it.
    QTest::mousePress(area.frameFor(first)->header(), Qt::LeftButton, {}, QPoint(30, 10));
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), first, 5000);

    // Its x closes it; one pane left, so the remaining header goes away.
    QTest::mouseClick(area.frameFor(first)->header()->closeButton(), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(activeRoot().isLeaf(), 10000);
    QCOMPARE(activeRoot().pane, right);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(first) == nullptr, 5000);
    QVERIFY(!area.frameFor(right)->header()->isVisible());

    // Split down: the bottom header sits right under the new divider, the
    // top one has nothing above it.
    window.runAction(Action::SplitDown);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId bottom = activeRoot().children.at(1).pane;
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(bottom) != nullptr && area.frameFor(bottom)->header()->isVisible(), 5000);
    matute::client::Splitter* splitter = area.splitterFor(activeRoot().id);
    QVERIFY(splitter != nullptr);
    QCOMPARE(matute::client::Splitter::handleAbove(area.frameFor(bottom)), splitter->handle(1));
    QCOMPARE(matute::client::Splitter::handleAbove(area.frameFor(right)), nullptr);

    // The header moves its pane; the 0px divider above it is dragged by the
    // strip along the header's top edge, which shows the resize cursor.
    matute::client::PaneHeader* header = area.frameFor(bottom)->header();
    const QPointF start = header->mapToGlobal(QPointF(30, 1));
    QWidget* strip = window.childAt(window.mapFromGlobal(start).toPoint());
    QVERIFY(strip != nullptr && strip != header);
    QCOMPARE(strip->cursor().shape(), Qt::SplitVCursor);
    QCOMPARE(window.childAt(window.mapFromGlobal(header->mapToGlobal(QPointF(30, 14))).toPoint()), header);

    // Dragging the strip up moves that divider; the daemon keeps it.
    const auto send = [strip](QEvent::Type type, QPointF global, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QMouseEvent event(type, strip->mapFromGlobal(global), global, button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(strip, &event);
    };

    send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
    send(QEvent::MouseMove, start - QPointF(0, 40), Qt::NoButton, Qt::LeftButton);
    send(QEvent::MouseMove, start - QPointF(0, 120), Qt::NoButton, Qt::LeftButton);
    send(QEvent::MouseButtonRelease, start - QPointF(0, 120), Qt::LeftButton, Qt::NoButton);
    QTRY_VERIFY_WITH_TIMEOUT(activeRoot().ratios.at(0) < 0.4, 5000);
    QVERIFY(std::abs(splitter->ratios().at(0) - activeRoot().ratios.at(0)) < 1e-6);
    shutdownDaemon(window.daemon());
}

// A double-click on a pane header zooms the pane or ends its zoom, and
// panes.headers swaps the headers for visible dividers.
void TestDaemonClient::paneHeaderZoom()
{
    using matute::client::Action;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& area = window.terminalArea();
    const auto& layout = window.currentLayout();
    const PaneId right = area.focusedPane();

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    window.runAction(Action::SplitDown);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId bottom = activeRoot().children.at(1).pane;
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(bottom) != nullptr && area.frameFor(bottom)->header()->isVisible(), 5000);
    matute::client::Splitter* splitter = area.splitterFor(activeRoot().id);
    QVERIFY(splitter != nullptr);
    matute::client::PaneHeader* header = area.frameFor(bottom)->header();

    // Double-clicking the bottom (focused) header zooms that pane: the top
    // one hides, the header stays, with nothing left above it to drag.
    const double share = activeRoot().ratios.at(0);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), bottom, 5000);
    QTest::mouseDClick(header, Qt::LeftButton, {}, QPoint(30, 10));
    QCOMPARE(area.zoomedPane(layout.activeTab), bottom);
    QTRY_VERIFY_WITH_TIMEOUT(!area.frameFor(right)->isVisible(), 5000);
    QVERIFY(header->isVisible());
    QVERIFY(window.titleBar().info().zoomed);
    QCOMPARE(matute::client::Splitter::handleAbove(area.frameFor(bottom)), nullptr);
    QVERIFY(!header->testAttribute(Qt::WA_SetCursor));

    // Double-clicking it again shows the split, shares untouched.
    QTest::mouseDClick(header, Qt::LeftButton, {}, QPoint(30, 10));
    QCOMPARE(area.zoomedPane(layout.activeTab), PaneId{0});
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(right)->isVisible(), 5000);
    QCOMPARE(activeRoot().ratios.at(0), share);
    QCOMPARE(matute::client::Splitter::handleAbove(area.frameFor(bottom)), splitter->handle(1));

    // Double-clicking the header of the other pane focuses it first; the
    // zoom starts once the daemon reports the focus.
    QTest::mouseDClick(area.frameFor(right)->header(), Qt::LeftButton, {}, QPoint(30, 10));
    QTRY_COMPARE_WITH_TIMEOUT(area.zoomedPane(layout.activeTab), right, 5000);
    QCOMPARE(area.focusedPane(), right);
    QTRY_VERIFY_WITH_TIMEOUT(!area.frameFor(bottom)->isVisible(), 5000);
    QTest::mouseDClick(area.frameFor(right)->header(), Qt::LeftButton, {}, QPoint(30, 10));
    QCOMPARE(area.zoomedPane(layout.activeTab), PaneId{0});
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(bottom)->isVisible(), 5000);

    // The divider under a header is 0px. panes.headers = false hides the
    // headers and makes it a visible double line instead; true brings both back.
    QCOMPARE(splitter->handleWidth(), 0);
    QVERIFY(splitter->handle(1)->testAttribute(Qt::WA_TransparentForMouseEvents));
    const matute::config::Settings previous = matute::client::theme::settings(); // NOLINT(performance-unnecessary-copy-initialization): a snapshot to restore; setSettings overwrites what settings() refers to
    matute::config::Settings noHeaders = previous;
    noHeaders.paneHeaders = false;
    matute::client::theme::setSettings(noHeaders);
    window.terminalArea().applySettings();
    QVERIFY(!area.frameFor(bottom)->header()->isVisible());
    QVERIFY(!area.frameFor(right)->header()->isVisible());
    QCOMPARE(splitter->handleWidth(), matute::client::theme::kPaneDividerWidth);
    QVERIFY(!splitter->handle(1)->testAttribute(Qt::WA_TransparentForMouseEvents));
    matute::client::theme::setSettings(previous);
    window.terminalArea().applySettings();
    QVERIFY(area.frameFor(bottom)->header()->isVisible());
    QCOMPARE(splitter->handleWidth(), 0);
    shutdownDaemon(window.daemon());
}

// Dragging a pane by its header moves it: onto the near half of another
// pane, into its place (a swap), out to a tab of its own (below the rows of
// the sidebar) and into another tab (onto its row); Escape calls it off.
void TestDaemonClient::paneDragMoves()
{
    using matute::client::Action;
    using matute::client::TabList;
    using matute::protocol::Orientation;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    auto& area = window.terminalArea();
    TabList& tabs = window.tabList();
    const auto& layout = window.currentLayout();
    const PaneId first = area.focusedPane();

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId second = activeRoot().children.at(1).pane;
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(second) != nullptr && area.frameFor(second)->header()->isVisible(), 5000);

    // A drag of `pane`'s header from its middle to a global point; the
    // button stays down until release().
    const auto send = [&area](PaneId pane, QEvent::Type type, QPointF global, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QWidget* header = area.frameFor(pane)->header();
        QMouseEvent event(type, header->mapFromGlobal(global), global, button, buttons, Qt::NoModifier);
        QCoreApplication::sendEvent(header, &event);
    };

    const auto dragTo = [&area, &send](PaneId pane, QPointF global) {
        const QPointF start = area.frameFor(pane)->header()->mapToGlobal(QPointF(30, 14));
        send(pane, QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        send(pane, QEvent::MouseMove, start + QPointF(0, 30), Qt::NoButton, Qt::LeftButton);
        send(pane, QEvent::MouseMove, global, Qt::NoButton, Qt::LeftButton);
    };

    const auto release = [&send](PaneId pane, QPointF global) {
        send(pane, QEvent::MouseButtonRelease, global, Qt::LeftButton, Qt::NoButton);
    };

    // A point in a pane's frame, as shares of its size.
    const auto pointIn = [&area](PaneId pane, qreal x, qreal y) {
        const QWidget* frame = area.frameFor(pane);
        return frame->mapToGlobal(QPointF(frame->width() * x, frame->height() * y));
    };

    // Over its own pane there is nowhere to drop; over the other's left
    // edge, that half lights up.
    dragTo(second, pointIn(second, 0.5, 0.5));
    QVERIFY(area.frameFor(second)->header()->dragging());
    QVERIFY(area.shownDropZone().isEmpty());
    QPointF spot = pointIn(first, 0.1, 0.5);
    send(second, QEvent::MouseMove, spot, Qt::NoButton, Qt::LeftButton);
    QVERIFY(!area.shownDropZone().isEmpty());
    QVERIFY(area.shownDropZone().width() < area.frameFor(first)->width());

    // Escape calls the drag off: the release that follows moves nothing.
    QTest::keyClick(area.viewFor(area.focusedPane()), Qt::Key_Escape);
    QVERIFY(!area.frameFor(second)->header()->dragging());
    QVERIFY(area.shownDropZone().isEmpty());
    release(second, spot);
    QTest::qWait(200);
    QCOMPARE(matute::protocol::panesInOrder(activeRoot()), (std::vector<PaneId>{first, second}));

    // Dropped there, it lands left of the first pane and has the focus.
    dragTo(second, spot);
    release(second, spot);
    QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(activeRoot()), (std::vector<PaneId>{second, first}), 5000);
    QVERIFY(area.shownDropZone().isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), second, 5000);
    QCOMPARE(activeRoot().orientation, Orientation::Horizontal);

    // On the bottom edge it goes below instead (once the frames have their
    // new places: the points are taken from them).
    QTest::qWait(200);
    spot = pointIn(first, 0.5, 0.9);
    dragTo(second, spot);
    release(second, spot);
    QTRY_VERIFY_WITH_TIMEOUT(activeRoot().orientation == Orientation::Vertical, 5000);
    QCOMPARE(matute::protocol::panesInOrder(activeRoot()), (std::vector<PaneId>{first, second}));
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(second)->header()->isVisible(), 5000);

    // In the middle the two swap, the whole pane lit up.
    QTest::qWait(200);
    spot = pointIn(first, 0.5, 0.5);
    dragTo(second, spot);
    QCOMPARE(area.shownDropZone().size(), area.frameFor(first)->size());
    release(second, spot);
    QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(activeRoot()), (std::vector<PaneId>{second, first}), 5000);
    QCOMPARE(activeRoot().orientation, Orientation::Vertical);

    // Below the sidebar's rows: a tab of its own, made active.
    const matute::protocol::TabId home = layout.activeTab;
    QTest::qWait(200);
    spot = tabs.mapToGlobal(QPointF(tabs.width() / 2.0, tabs.rowRect(home).bottom() + 20));
    dragTo(second, spot);
    QCOMPARE(tabs.paneDrop().kind, TabList::PaneDrop::Kind::NewTab);
    release(second, spot);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 5000);
    QCOMPARE(tabs.paneDrop().kind, TabList::PaneDrop::Kind::None);
    QTRY_VERIFY_WITH_TIMEOUT(layout.activeTab != home, 5000);
    QCOMPARE(activeRoot().pane, second);
    QCOMPARE(layout.tabs.at(0).root.pane, first);
    QCOMPARE(layout.tabs.at(1).id, layout.activeTab);

    // A split of that tab dragged onto the first tab's row joins it; the
    // tab being looked at stays.
    const matute::protocol::TabId away = layout.activeTab;
    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const PaneId third = activeRoot().children.at(1).pane;
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(third) != nullptr && area.frameFor(third)->header()->isVisible(), 5000);
    QTest::qWait(200);
    spot = tabs.mapToGlobal(QPointF(tabs.rowRect(away).center()));
    dragTo(third, spot);
    QCOMPARE(tabs.paneDrop().kind, TabList::PaneDrop::Kind::None);
    spot = tabs.mapToGlobal(QPointF(tabs.rowRect(home).center()));
    send(third, QEvent::MouseMove, spot, Qt::NoButton, Qt::LeftButton);
    QCOMPARE(tabs.paneDrop(), (TabList::PaneDrop{.kind = TabList::PaneDrop::Kind::Tab, .tab = home}));
    release(third, spot);
    QTRY_VERIFY_WITH_TIMEOUT(activeRoot().isLeaf(), 5000);
    QCOMPARE(layout.activeTab, away);
    QCOMPARE(matute::protocol::panesInOrder(layout.tabs.at(0).root), (std::vector<PaneId>{first, third}));
    QCOMPARE(layout.tabs.at(0).focusedPane, third);
    shutdownDaemon(window.daemon());
}

// The divider menu: a right press on a divider (or on the pane header under
// a stacked one) opens it; its items place the divider and reset the split.
void TestDaemonClient::dividerMenu()
{
    using matute::client::Action;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& area = window.terminalArea();
    const auto& layout = window.currentLayout();

    const auto activeRoot = [&layout]() -> const matute::protocol::LayoutNode& {
        return std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id)->root;
    };

    // Chooses row `index` of the open menu with the keyboard.
    const auto choose = [&window](int index) {
        QTRY_VERIFY_WITH_TIMEOUT(window.paneMenu().isVisible(), 5000);
        window.paneMenu().setCurrentItem(index);
        QTest::keyClick(&window.paneMenu(), Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(!window.paneMenu().isVisible(), 5000);
    };

    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().isLeaf(), 10000);
    const matute::protocol::NodeId root = activeRoot().id;
    matute::client::Splitter* splitter = area.splitterFor(root);
    QVERIFY(splitter != nullptr);

    // Rows on a divider: Reset, Reset All, a line, Left, Half, Right. Right
    // puts the divider a quarter in from the right end.
    QTest::mousePress(splitter->handle(1), Qt::RightButton, {}, QPoint(0, 50));
    choose(5);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.75) < 1e-6, 5000);
    QVERIFY(std::abs(splitter->ratios().at(0) - 0.75) < 1e-6);

    // Reset goes back to equal shares.
    QTest::mousePress(splitter->handle(1), Qt::RightButton, {}, QPoint(0, 50));
    choose(0);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.5) < 1e-6, 5000);

    // A stacked split inside the right half: its 0px divider can't be
    // clicked, the header of the pane below it opens the menu instead (Top,
    // Half, Bottom there).
    window.runAction(Action::SplitDown);
    QTRY_VERIFY_WITH_TIMEOUT(!activeRoot().children.at(1).isLeaf(), 10000);
    const matute::protocol::NodeId stacked = activeRoot().children.at(1).id;
    const matute::protocol::PaneId top = activeRoot().children.at(1).children.at(0).pane;
    const matute::protocol::PaneId bottom = activeRoot().children.at(1).children.at(1).pane;
    QTRY_VERIFY_WITH_TIMEOUT(area.frameFor(bottom) != nullptr && area.frameFor(bottom)->header()->isVisible(), 5000);
    QTest::mousePress(area.frameFor(bottom)->header(), Qt::RightButton, {}, QPoint(30, 10));
    choose(3);

    const auto stackedRatios = [&activeRoot]() -> const std::vector<double>& {
        return activeRoot().children.at(1).ratios;
    };

    QTRY_VERIFY_WITH_TIMEOUT(std::abs(stackedRatios().at(0) - 0.25) < 1e-6, 5000);

    // Reset All resets every split of the tab, from any divider.
    QVERIFY(window.terminalArea().setDividerShare(root, 1, 0.75));
    QVERIFY(!window.terminalArea().setDividerShare(root, 2, 0.5));
    QVERIFY(!window.terminalArea().setDividerShare(root, 1, 1.0));
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.75) < 1e-6, 5000);
    QTest::mousePress(splitter->handle(1), Qt::RightButton, {}, QPoint(0, 50));
    choose(1);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(activeRoot().ratios.at(0) - 0.5) < 1e-6, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs(stackedRatios().at(0) - 0.5) < 1e-6, 5000);
    QCOMPARE(area.splitterFor(stacked)->ratios().size(), std::size_t{2});

    // The top pane's header has no divider above it: no menu.
    QTest::mousePress(area.frameFor(top)->header(), Qt::RightButton, {}, QPoint(30, 10));
    QVERIFY(!window.paneMenu().isVisible());
    shutdownDaemon(window.daemon());
}

namespace {

// The tabs of subtabsInTheSidebar: tab A, its two subtabs, and tab B alone.
struct SubtabGroup {
    matute::protocol::TabId a = 0;
    matute::protocol::TabId a1 = 0;
    matute::protocol::TabId a2 = 0;
    matute::protocol::TabId b = 0;
};

// The steps of subtabsInTheSidebar, in the order they run: each starts from
// what the one before left. Callers check QTest::currentTestFailed() after each.

// Opens the group's tabs in a window that has one tab (A), leaving B active.
void openSubtabGroup(matute::client::MainWindow& window, SubtabGroup& group)
{
    using matute::client::Action;
    using matute::protocol::TabId;
    const auto& layout = window.currentLayout();

    // Tab A with two subtabs, then tab B alone.
    group.a = layout.activeTab;
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    group.a1 = layout.tabs.at(1).id;
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);
    QCOMPARE(layout.tabs.at(1).parent, group.a);

    // From a subtab, a new subtab is its parent's.
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    group.a2 = layout.tabs.at(2).id;
    QCOMPARE(layout.tabs.at(2).parent, group.a);
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{4}, 10000);
    group.b = layout.tabs.at(3).id;
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);
    QCOMPARE(layout.tabs.at(3).parent, TabId{0});
}

// Checks the folded and open group's rows, then the subtab and tab keys.
// Leaves A's first subtab active.
void verifySubtabRowsAndKeys(matute::client::MainWindow& window, const SubtabGroup& group)
{
    using matute::client::Action;
    using matute::protocol::TabId;
    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();

    // B is active: A's group is collapsed to one row, its subtabs still
    // count as shown (Go Back and the filter reach them).
    QVERIFY(tabs.rowRect(group.a1).isNull());
    QVERIFY(tabs.rowRect(group.a2).isNull());
    QCOMPARE(tabs.rowRect(group.b).top() - tabs.rowRect(group.a).top(), tabs.rowRect(group.a).height() + 2);
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{group.a, group.a1, group.a2, group.b}));

    // Its row goes back to the subtab used last, and the group opens: the
    // subtabs are indented rows under it.
    QCOMPARE(tabs.groupTarget(group.a), group.a2);
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(group.a).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a2, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!tabs.rowRect(group.a1).isNull(), 5000);
    QVERIFY(tabs.rowRect(group.a1).left() > tabs.rowRect(group.a).left());
    QCOMPARE(tabs.rowRect(group.a1).right(), tabs.rowRect(group.a).right());
    QVERIFY(tabs.rowRect(group.b).top() > tabs.rowRect(group.a2).top());

    // In the open group the first row is the tab itself.
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(group.a).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);

    // The subtab keys wrap around inside the group.
    window.runAction(Action::PreviousSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a2, 5000);
    window.runAction(Action::NextSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    window.runAction(Action::NextSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);

    // The tab keys step through the rows: the subtabs in sight, then the
    // next tab; a folded group is one step, back to where it was left. So
    // does Go to Tab 1.
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a2, 5000);
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);
    window.runAction(Action::NextSubtab);
    QTest::qWait(200);
    QCOMPARE(layout.activeTab, group.b);
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a2, 5000);
    window.runAction(Action::GoToLastTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);
    window.runAction(Action::GoToTab1);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a2, 5000);
    window.runAction(Action::PreviousSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);
}

// Checks moving tabs in and with a group, the filter, a folded subtab's bell,
// and a subtab leaving and joining the group. Leaves B first and active.
void verifySubtabMovesAndBell(matute::client::MainWindow& window, const SubtabGroup& group)
{
    using matute::client::Action;
    using matute::protocol::TabId;
    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();

    // Moving a subtab stays inside the group; moving the tab heading it
    // takes the group along.
    window.runAction(Action::MoveTabDown);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.at(2).id, group.a1, 5000);
    window.runAction(Action::MoveTabDown);
    QTest::qWait(200);
    QCOMPARE(layout.tabs.at(2).id, group.a1);
    QCOMPARE(layout.tabs.at(3).id, group.b);
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(group.a).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    window.runAction(Action::MoveTabDown);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.front().id, group.b, 5000);
    QCOMPARE(layout.tabs.at(1).id, group.a);
    QCOMPARE(layout.tabs.at(2).id, group.a2);
    QCOMPARE(layout.tabs.at(3).id, group.a1);

    // A filter lists subtabs like any tab.
    window.runAction(Action::GoToTab1);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);
    QVERIFY(tabs.rowRect(group.a2).isNull());
    tabs.setFilter(QStringLiteral(">"));
    QVERIFY(!tabs.rowRect(group.a2).isNull());
    tabs.setFilter({});
    QVERIFY(tabs.rowRect(group.a2).isNull());

    // ">groups" keeps the group's tabs and leaves B, a tab alone.
    tabs.setFilter(QStringLiteral(">groups"));
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{group.a, group.a2, group.a1}));
    tabs.setFilter({});

    // A bell in a folded subtab shows on the group's row, and a click on
    // the row goes to that subtab rather than the tab used last.
    QCOMPARE(tabs.groupTarget(group.a), group.a);
    tabs.markBell(group.a1);
    QVERIFY(tabs.hasBell(group.a1));
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(group.a).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!tabs.hasBell(group.a1), 5000);
    window.runAction(Action::GoToTab1);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);

    // A subtab leaves the group (placed after it) and joins it again.
    Q_EMIT tabs.parentRequested(group.a1, 0);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.back().parent, TabId{0}, 5000);
    QCOMPARE(layout.tabs.back().id, group.a1);
    QVERIFY(!tabs.rowRect(group.a1).isNull());
    Q_EMIT tabs.parentRequested(group.a1, group.a);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.back().parent, group.a, 5000);
    QVERIFY(tabs.rowRect(group.a1).isNull());
}

// Checks the card that asks what to close when a tab has subtabs; head gets
// the tab left heading the remaining group.
void verifySubtabGroupClose(matute::client::MainWindow& window, const SubtabGroup& group, matute::protocol::TabId& head)
{
    using matute::client::Action;
    using matute::protocol::TabId;
    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();

    // Closing a tab that has subtabs always asks what to close, whatever
    // tabs.confirm-close says and though nothing runs: here from the "x"
    // of the collapsed group's row. Cancel keeps everything.
    QTest::mouseMove(&tabs, tabs.rowRect(group.a).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(group.a).center());
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QVERIFY(window.overlay()->button(QStringLiteral("Close Group")) != nullptr);
    QVERIFY(window.overlay()->button(QStringLiteral("Close This")) != nullptr);
    QTest::keyClick(window.overlay()->button(QStringLiteral("Cancel")), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);
    QCOMPARE(layout.tabs.size(), std::size_t{4});

    // A middle click asks too; Close Group closes the tab and its subtabs.
    QTest::mouseClick(&tabs, Qt::MiddleButton, {}, tabs.rowRect(group.a).center());
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Close Group")), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{1}, 10000);
    QCOMPARE(layout.tabs.front().id, group.b);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);

    // Close This: the first subtab of the tab heading the group
    // then heads it. A subtab itself closes like any tab.
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{4}, 10000);
    const TabId b1 = layout.tabs.at(1).id;
    const TabId b2 = layout.tabs.at(2).id;
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(3).id, 5000);
    window.runAction(Action::CloseTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    QVERIFY(window.overlay() == nullptr);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, b2, 5000);
    QTest::mouseMove(&tabs, tabs.rowRect(group.b).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(group.b).center());
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Close This")), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QCOMPARE(layout.tabs.at(0).id, b1);
    QCOMPARE(layout.tabs.at(0).parent, TabId{0});
    QCOMPARE(layout.tabs.at(1).id, b2);
    QCOMPARE(layout.tabs.at(1).parent, b1);
    QCOMPARE(layout.activeTab, b2);
    head = b1;
}

// Checks Close All Subtabs and the card's Close Subtabs on the group headed by b1.
void verifyCloseAllSubtabs(matute::client::MainWindow& window, matute::protocol::TabId b1)
{
    using matute::client::Action;
    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();

    // Close All Subtabs always asks, though nothing runs; Cancel keeps them.
    window.runAction(Action::CloseAllSubtabs);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTest::keyClick(window.overlay()->button(QStringLiteral("Cancel")), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);
    QCOMPARE(layout.tabs.size(), std::size_t{2});

    // The card's Close Subtabs closes them at once and keeps the tab.
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    QTest::mouseMove(&tabs, tabs.rowRect(b1).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(b1).center());
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Close Subtabs")), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{1}, 10000);
    QCOMPARE(layout.tabs.front().id, b1);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);
}

} // namespace

// Subtabs: the sidebar shows them only under the active tab's group; a
// collapsed group's row leads back to where the group was left, and the tab
// keys step from group to group while the subtab keys stay inside one.
void TestDaemonClient::subtabsInTheSidebar()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 600));
    QVERIFY(waitForFirstTab(window));

    // The sidebar folds the groups itself here (tabs.auto-collapse);
    // foldingGroupsByHand covers the default.
    setAutoCollapse(window.tabList(), true);

    const auto restore = qScopeGuard([&window] {
        setAutoCollapse(window.tabList(), false);
    });

    SubtabGroup group;
    openSubtabGroup(window, group);

    if (QTest::currentTestFailed()) {
        return;
    }

    verifySubtabRowsAndKeys(window, group);

    if (QTest::currentTestFailed()) {
        return;
    }

    verifySubtabMovesAndBell(window, group);

    if (QTest::currentTestFailed()) {
        return;
    }

    matute::protocol::TabId head{0};
    verifySubtabGroupClose(window, group, head);

    if (QTest::currentTestFailed()) {
        return;
    }

    verifyCloseAllSubtabs(window, head);

    if (QTest::currentTestFailed()) {
        return;
    }

    shutdownDaemon(window.daemon());
}

// With tabs.auto-collapse off (the default) groups fold only by their
// chevron, the menu or Action::ToggleGroup, and the daemon keeps it.
void TestDaemonClient::foldingGroupsByHand()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 600));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    setAutoCollapse(tabs, false);
    SubtabGroup group;
    openSubtabGroup(window, group);

    if (QTest::currentTestFailed()) {
        return;
    }

    // The tab keys step through every row while the group is open.
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);

    // B is active and A's subtabs still show; only A's row has a chevron.
    QVERIFY(!tabs.rowRect(group.a1).isNull());
    QVERIFY(!tabs.rowRect(group.a2).isNull());
    QVERIFY(!tabs.foldButtonRect(group.a).isNull());
    QVERIFY(tabs.foldButtonRect(group.a1).isNull());
    QVERIFY(tabs.foldButtonRect(group.b).isNull());
    QVERIFY(tabs.foldButtonRect(group.a).right() < tabs.closeButtonRect(group.a).left());

    // The chevron folds the group without going to it.
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.foldButtonRect(group.a).center());
    QTRY_VERIFY_WITH_TIMEOUT(layout.tabs.front().collapsed, 5000);
    QVERIFY(tabs.rowRect(group.a1).isNull());
    QVERIFY(tabs.rowRect(group.a2).isNull());
    QCOMPARE(layout.activeTab, group.b);
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{group.a, group.a1, group.a2, group.b}));

    // A click on the folded row goes to the tab used last and leaves the
    // group folded; so do the tab keys, for which it is one step, and the
    // subtab keys.
    window.runAction(Action::PreviousTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    window.runAction(Action::NextSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);
    window.runAction(Action::NextTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(group.a).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a1, 5000);
    window.runAction(Action::NextSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a2, 5000);
    window.runAction(Action::NextSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    QVERIFY(layout.tabs.front().collapsed);
    QVERIFY(tabs.rowRect(group.a1).isNull());

    // The chevron again, then the action, both ways.
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.foldButtonRect(group.a).center());
    QTRY_VERIFY_WITH_TIMEOUT(!layout.tabs.front().collapsed, 5000);
    QVERIFY(!tabs.rowRect(group.a1).isNull());
    window.runAction(Action::ToggleGroup);
    QTRY_VERIFY_WITH_TIMEOUT(layout.tabs.front().collapsed, 5000);
    QVERIFY(tabs.rowRect(group.a1).isNull());
    shutdownDaemon(window.daemon());
}

// A new subtab unfolds its folded group; a subtab can be promoted to head
// its group; tabs.auto-collapse on takes folding back from the user. Kept
// apart from foldingGroupsByHand so neither grows past the function-size lint.
void TestDaemonClient::newAndPromotedSubtabs()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 600));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    setAutoCollapse(tabs, false);
    SubtabGroup group;
    openSubtabGroup(window, group);

    if (QTest::currentTestFailed()) {
        return;
    }

    // On A, with its group folded.
    Q_EMIT tabs.activateRequested(group.a);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.a, 5000);
    window.runAction(Action::ToggleGroup);
    QTRY_VERIFY_WITH_TIMEOUT(layout.tabs.front().collapsed, 5000);
    QVERIFY(tabs.rowRect(group.a1).isNull());

    // A new subtab unfolds its group.
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{5}, 10000);
    const TabId a3 = layout.tabs.at(3).id;
    QVERIFY(!layout.tabs.front().collapsed);
    QVERIFY(!tabs.rowRect(a3).isNull());
    QVERIFY(!tabs.rowRect(group.a1).isNull());

    // Promoting a subtab: it trades places with the tab heading the group,
    // and the active tab stays.
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, a3, 5000);
    Q_EMIT tabs.promoteRequested(group.a2);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.front().id, group.a2, 5000);
    QCOMPARE(layout.tabs.front().parent, TabId{0});
    QCOMPARE(layout.tabs.at(1).id, group.a1);
    QCOMPARE(layout.tabs.at(2).id, group.a);
    QCOMPARE(layout.tabs.at(2).parent, group.a2);
    QCOMPARE(layout.tabs.at(3).parent, group.a2);
    QCOMPARE(layout.activeTab, a3);
    QVERIFY(!tabs.foldButtonRect(group.a2).isNull());
    QVERIFY(tabs.foldButtonRect(group.a).isNull());

    // tabs.auto-collapse on: no chevron, and the active tab decides again.
    setAutoCollapse(tabs, true);

    const auto restore = qScopeGuard([&tabs] {
        setAutoCollapse(tabs, false);
    });

    QVERIFY(tabs.foldButtonRect(group.a2).isNull());
    QVERIFY(!tabs.rowRect(group.a1).isNull());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(group.b).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, group.b, 5000);
    QVERIFY(tabs.rowRect(group.a1).isNull());
    shutdownDaemon(window.daemon());
}

// Double-clicking the empty space below the tab rows opens a tab; the Go To
// Top / Go To Bottom buttons scroll a list that overflows;
// double-clicking the sidebar divider restores the default width.
void TestDaemonClient::sidebarDoubleClicks()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();

    // Below the last row (a double-click on a row renames instead).
    const QRect row = tabs.rowRect(layout.tabs.front().id);
    QTest::mouseDClick(&tabs, Qt::LeftButton, {}, QPoint(row.center().x(), row.bottom() + 40));
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QCOMPARE(layout.activeTab, layout.tabs.back().id);

    // The Go To Top / Go To Bottom row stays hidden while every tab fits.
    QVERIFY(!window.sidebar().scrollTopButton()->isVisibleTo(&window.sidebar()));

    // A list that overflows still ends in empty space to double-click: the
    // new (active, last) tab scrolls into view with the tail below it.
    while (tabs.rowRect(layout.tabs.front().id).top() >= 0) {
        const std::size_t wanted = layout.tabs.size() + 1;
        window.runAction(matute::client::Action::NewTab);
        QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), wanted, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.back().id, 5000);
    }

    const std::size_t overflowing = layout.tabs.size();
    const QRect last = tabs.rowRect(layout.tabs.back().id);
    QVERIFY(tabs.height() - last.bottom() > matute::client::theme::kTabRowHeight / 2);
    QTest::mouseDClick(&tabs, Qt::LeftButton, {}, QPoint(last.center().x(), tabs.height() - 8));
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), overflowing + 1, 10000);

    // The thin buttons under the list go to its top and its bottom, each
    // dimmed at its own end. The new tab left the list at its bottom.
    QAbstractButton* top = window.sidebar().scrollTopButton();
    QAbstractButton* bottom = window.sidebar().scrollBottomButton();
    QTRY_VERIFY_WITH_TIMEOUT(top->isEnabled() && !bottom->isEnabled(), 5000);
    QVERIFY(top->isVisibleTo(&window.sidebar()));
    QTest::mouseClick(top, Qt::LeftButton);
    QVERIFY(tabs.rowRect(layout.tabs.front().id).top() >= 0);
    QVERIFY(!top->isEnabled());
    QVERIFY(bottom->isEnabled());
    QTest::mouseClick(bottom, Qt::LeftButton);
    QVERIFY(tabs.rowRect(layout.tabs.back().id).bottom() < tabs.height());
    QVERIFY(top->isEnabled());
    QVERIFY(!bottom->isEnabled());

    // The overlay scroll indicator at the list's right edge drags: from the
    // bottom of its track up to the top, and back down past the end.
    const int strip = tabs.width() - 3;
    QTest::mousePress(&tabs, Qt::LeftButton, {}, QPoint(strip, tabs.height() - 4));
    QTest::mouseMove(&tabs, QPoint(strip, tabs.height() / 2));
    QVERIFY(top->isEnabled() && bottom->isEnabled());
    QTest::mouseMove(&tabs, QPoint(strip, -50));
    QVERIFY(tabs.rowRect(layout.tabs.front().id).top() >= 0);
    QVERIFY(!top->isEnabled());
    QTest::mouseMove(&tabs, QPoint(strip, tabs.height() + 50));
    QTest::mouseRelease(&tabs, Qt::LeftButton, {}, QPoint(strip, tabs.height() + 50));
    QVERIFY(!bottom->isEnabled());

    // A press on its track above the thumb jumps there, and neither that
    // nor a double-click on it opens a tab or goes to one.
    const auto active = layout.activeTab;
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, QPoint(strip, 2));
    QVERIFY(!top->isEnabled());
    QTest::mouseDClick(&tabs, Qt::LeftButton, {}, QPoint(strip, tabs.height() - 2));
    QVERIFY(!bottom->isEnabled());
    QTest::qWait(200);
    QCOMPARE(layout.tabs.size(), overflowing + 1);
    QCOMPARE(layout.activeTab, active);

    auto* splitter = qobject_cast<matute::client::Splitter*>(window.sidebar().parentWidget());
    QVERIFY(splitter != nullptr);
    splitter->setSizes({matute::client::theme::kSidebarMaxWidth, splitter->width() - matute::client::theme::kSidebarMaxWidth});
    QCOMPARE(window.sidebar().width(), matute::client::theme::kSidebarMaxWidth);
    QTest::mouseDClick(splitter->handle(1), Qt::LeftButton, {}, QPoint(0, 100));
    QTRY_COMPARE_WITH_TIMEOUT(window.sidebar().width(), matute::client::theme::kSidebarWidth, 5000);
    shutdownDaemon(window.daemon());
}

// The sidebar filter narrows the list: Enter picks the first match, Up/Down
// move a highlight through the matches, a click on a row clears it.
void TestDaemonClient::tabFilter()
{
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    QLineEdit* filter = window.sidebar().filterField();

    const std::array names = {QStringLiteral("alpha"), QStringLiteral("beta"), QStringLiteral("gamma"), QStringLiteral("delta"), QStringLiteral("epsilon")};
    QVERIFY(openNamedTabs(window, names));
    const TabId alpha = layout.tabs.at(0).id;
    const TabId beta = layout.tabs.at(1).id;
    const TabId gamma = layout.tabs.at(2).id;

    // Typing filters (case-insensitive); with tabs.sticky-filter off (the default), Enter
    // activates the first match and clears the field.
    setStickyFilter(false);
    filter->setText(QStringLiteral("BET"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{beta});
    QTest::keyClick(filter, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, beta, 5000);
    QVERIFY(filter->text().isEmpty());
    QCOMPARE(tabs.visibleTabs().size(), std::size_t{5});

    // A filter starts highlighted on its first match; Down/Up move through
    // the matches (wrapping) and Enter goes to the highlighted one.
    filter->setFocus();
    filter->setText(QStringLiteral("a"));
    const std::vector<TabId> matches = tabs.visibleTabs();
    QVERIFY(matches.size() > 2);
    QCOMPARE(tabs.highlightedTab(), matches.front());
    QTest::keyClick(filter, Qt::Key_Up);
    QCOMPARE(tabs.highlightedTab(), matches.back());
    QTest::keyClick(filter, Qt::Key_Down);
    QCOMPARE(tabs.highlightedTab(), matches.front());
    QTest::keyClick(filter, Qt::Key_Down);
    QTest::keyClick(filter, Qt::Key_Down);
    QCOMPARE(tabs.highlightedTab(), gamma);
    QCOMPARE(filter->text(), QStringLiteral("a"));
    QTest::keyClick(filter, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, gamma, 5000);
    QVERIFY(filter->text().isEmpty());
    QCOMPARE(tabs.highlightedTab(), TabId{0});

    // Without a filter the arrows start from the active tab.
    filter->setFocus();
    QTest::keyClick(filter, Qt::Key_Down);
    QCOMPARE(tabs.highlightedTab(), layout.tabs.at(3).id);
    QTest::keyClick(filter, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(3).id, 5000);

    // Clicking a filtered row activates it and clears the filter.
    filter->setText(QStringLiteral("a"));
    QVERIFY(tabs.visibleTabs().size() > 1);
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(alpha).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, alpha, 5000);
    QVERIFY(filter->text().isEmpty());

    // tabs.sticky-filter = true keeps the filter through a click and
    // through Enter; Escape still clears it.
    setStickyFilter(true);
    filter->setText(QStringLiteral("a"));
    const std::vector<TabId> kept = tabs.visibleTabs();
    QVERIFY(kept.size() > 1 && kept.front() == alpha);
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(gamma).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, gamma, 5000);
    QCOMPARE(filter->text(), QStringLiteral("a"));
    QCOMPARE(tabs.visibleTabs(), kept);
    filter->setFocus();
    QTest::keyClick(filter, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, alpha, 5000);
    QCOMPARE(filter->text(), QStringLiteral("a"));
    QCOMPARE(tabs.visibleTabs(), kept);
    QTest::keyClick(filter, Qt::Key_Escape);
    QVERIFY(filter->text().isEmpty());
    shutdownDaemon(window.daemon());
}

// A filter starting with ">" keeps tabs by what their agents are doing, and
// the button beside the field offers them in a menu.
void TestDaemonClient::tabFilterModes()
{
    using matute::protocol::AgentState;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    QLineEdit* filter = window.sidebar().filterField();

    const std::array names = {QStringLiteral("alpha"), QStringLiteral("beta"), QStringLiteral("gamma"), QStringLiteral("delta")};
    QVERIFY(openNamedTabs(window, names));
    const TabId alpha = layout.tabs.at(0).id;
    const TabId beta = layout.tabs.at(1).id;
    const TabId gamma = layout.tabs.at(2).id;
    const TabId delta = layout.tabs.at(3).id;

    // The agents sit in background tabs: a done pane that has the focus is
    // acknowledged (back to idle) at once.
    Q_EMIT tabs.activateRequested(delta);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, delta, 5000);

    const auto paneOf = [&layout](std::size_t index) {
        return matute::protocol::panesInOrder(layout.tabs.at(index).root).front();
    };

    const auto notify = [&window](PaneId pane, const char* state) {
        window.daemon().request(
            QStringLiteral("agent.notify"),
            {{QStringLiteral("pane"), static_cast<qint64>(pane)}, {QStringLiteral("state"), QLatin1String(state)}, {QStringLiteral("agent"), QStringLiteral("claude")}}
        );
    };

    const auto stateOf = [&window](PaneId pane) {
        const auto found = window.paneInfo().find(pane);
        return found == window.paneInfo().end() ? AgentState::None : found->second.agentState;
    };

    notify(paneOf(0), "working");
    notify(paneOf(1), "done");
    notify(paneOf(2), "needs_input");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(0)), AgentState::Working, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(1)), AgentState::Done, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(2)), AgentState::NeedsInput, 5000);

    filter->setText(QStringLiteral(">working"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{alpha});
    filter->setText(QStringLiteral(">done"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{beta});
    filter->setText(QStringLiteral(">input"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{gamma});
    filter->setText(QStringLiteral(">tasks"));
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{alpha, beta, gamma}));
    filter->setText(QStringLiteral(">agents"));
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{alpha, beta, gamma}));
    filter->setText(QStringLiteral(">split"));
    QVERIFY(tabs.visibleTabs().empty());

    // A prefix is enough while typing (any case), a bare ">" hides nothing,
    // an unknown mode shows nothing, and more words filter as usual.
    filter->setText(QStringLiteral(">W"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{alpha});
    filter->setText(QStringLiteral(">"));
    QCOMPARE(tabs.visibleTabs().size(), std::size_t{4});
    filter->setText(QStringLiteral(">nope"));
    QVERIFY(tabs.visibleTabs().empty());
    filter->setText(QStringLiteral(">tasks bet"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{beta});

    // The list follows the agents while the filter stays.
    filter->setText(QStringLiteral(">working"));
    notify(paneOf(2), "working");
    QTRY_COMPARE_WITH_TIMEOUT(tabs.visibleTabs(), (std::vector<TabId>{alpha, gamma}), 5000);
    notify(paneOf(0), "none");
    QTRY_COMPARE_WITH_TIMEOUT(tabs.visibleTabs(), std::vector<TabId>{gamma}, 5000);
    filter->clear();

    // A tab gone to keeps its row while it is active: opening the done tab
    // acknowledges it (no longer ">done"), and it only leaves the list once
    // another tab is active.
    filter->setText(QStringLiteral(">done"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{beta});
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(beta).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, beta, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(stateOf(paneOf(1)) != AgentState::Done, 5000);
    QCOMPARE(filter->text(), QStringLiteral(">done"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{beta});
    Q_EMIT tabs.activateRequested(delta);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, delta, 5000);
    QVERIFY(tabs.visibleTabs().empty());
    filter->clear();
    shutdownDaemon(window.daemon());
}

// The ">bell" mode, and the menu of modes beside the filter field.
void TestDaemonClient::tabFilterBellAndMenu()
{
    using matute::protocol::AgentState;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    QLineEdit* filter = window.sidebar().filterField();

    const std::array names = {QStringLiteral("alpha"), QStringLiteral("beta"), QStringLiteral("gamma"), QStringLiteral("delta")};
    QVERIFY(openNamedTabs(window, names));
    const TabId alpha = layout.tabs.at(0).id;
    const TabId beta = layout.tabs.at(1).id;
    const TabId gamma = layout.tabs.at(2).id;
    const TabId delta = layout.tabs.at(3).id;
    Q_EMIT tabs.activateRequested(delta);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, delta, 5000);

    // One working agent, in a background tab, for the menu's first mode.
    const PaneId working = matute::protocol::panesInOrder(layout.tabs.at(2).root).front();

    window.daemon().request(
        QStringLiteral("agent.notify"),
        {{QStringLiteral("pane"), static_cast<qint64>(working)}, {QStringLiteral("state"), QStringLiteral("working")}, {QStringLiteral("agent"), QStringLiteral("claude")}}
    );

    const auto isWorking = [&window, working] {
        const auto found = window.paneInfo().find(working);
        return found != window.paneInfo().end() && found->second.agentState == AgentState::Working;
    };

    QTRY_VERIFY_WITH_TIMEOUT(isWorking(), 5000);

    // ">bell": the tabs holding a sticky bell, until they are opened.
    tabs.markBell(beta);
    filter->setText(QStringLiteral(">bell"));
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{beta});
    tabs.markBell(alpha);
    QCOMPARE(tabs.visibleTabs(), (std::vector<TabId>{alpha, beta}));
    tabs.clearBells();
    QVERIFY(tabs.visibleTabs().empty());
    filter->clear();

    // The button beside the field opens the menu of modes: the first item,
    // Working, types ">working"; Clear Filter (the last) takes it away.
    matute::client::IconButton* filterButton = nullptr;

    for (auto* button : window.sidebar().findChildren<matute::client::IconButton*>()) {
        if (button->accessibleName() == QLatin1String("Filter Menu")) {
            filterButton = button;
        }
    }

    QVERIFY(filterButton != nullptr);
    matute::client::PopupMenu& menu = window.sidebar().filterMenu();
    QTest::mouseClick(filterButton, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QTest::keyClick(&menu, Qt::Key_Down);
    QTest::keyClick(&menu, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(filter->text(), QStringLiteral(">working"), 5000);
    QCOMPARE(tabs.visibleTabs(), std::vector<TabId>{gamma});
    QCOMPARE(layout.activeTab, delta);
    QTest::mouseClick(filterButton, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QTest::keyClick(&menu, Qt::Key_Up);
    QTest::keyClick(&menu, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(filter->text().isEmpty(), 5000);
    QCOMPARE(tabs.visibleTabs().size(), std::size_t{4});
    QCOMPARE(layout.activeTab, delta);
    shutdownDaemon(window.daemon());
}

// Shift+click selects a range of tabs that "x" or Delete closes after one
// confirmation, and a filter drops; with tabs.confirm-close off, "x" and a
// middle-click close an idle tab without asking.
void TestDaemonClient::tabSelectionAndClose()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    matute::client::TabList& tabs = window.tabList();
    QLineEdit* filter = window.sidebar().filterField();
    const std::array names = {QStringLiteral("alpha"), QStringLiteral("beta"), QStringLiteral("gamma"), QStringLiteral("delta"), QStringLiteral("epsilon")};
    QVERIFY(openNamedTabs(window, names));
    const TabId alpha = layout.tabs.at(0).id;
    const TabId beta = layout.tabs.at(1).id;
    const TabId gamma = layout.tabs.at(2).id;
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(alpha).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, alpha, 5000);

    // Shift+click selects from the active tab to the clicked one.
    QTest::mouseClick(&tabs, Qt::LeftButton, Qt::ShiftModifier, tabs.rowRect(gamma).center());
    QCOMPARE(tabs.selectedTabs(), (std::vector<TabId>{alpha, beta, gamma}));
    QTRY_VERIFY_WITH_TIMEOUT(tabs.hasFocus(), 5000);

    // Its "x" asks once for all three (tabs.confirm-close on); Escape keeps them.
    setConfirmTabClose(true);
    QTest::mouseMove(&tabs, tabs.rowRect(beta).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(beta).center());
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QCOMPARE(window.overlay()->title(), QStringLiteral("Close 3 tabs?"));
    QVERIFY(window.overlay()->button(QStringLiteral("Close 3 Tabs")) != nullptr);
    QTest::keyClick(window.overlay()->button(QStringLiteral("Cancel")), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);
    QCOMPARE(layout.tabs.size(), std::size_t{5});

    // Delete asks the same (the selection survived the cancel).
    QCOMPARE(tabs.selectedTabs().size(), std::size_t{3});
    QTest::keyClick(&tabs, Qt::Key_Delete);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QCOMPARE(window.overlay()->title(), QStringLiteral("Close 3 tabs?"));
    QTest::keyClick(window.overlay()->button(QStringLiteral("Cancel")), Qt::Key_Return, Qt::ControlModifier);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QVERIFY(tabs.selectedTabs().empty());

    // A new filter drops the selection.
    QTest::mouseClick(&tabs, Qt::LeftButton, Qt::ShiftModifier, tabs.rowRect(layout.tabs.back().id).center());
    QVERIFY(!tabs.selectedTabs().empty());
    filter->setText(QStringLiteral("e"));
    QVERIFY(tabs.selectedTabs().empty());
    filter->clear();

    // tabs.confirm-close off (the default): the "x" of an idle tab closes it at once.
    setConfirmTabClose(false);
    const TabId idle = layout.tabs.back().id;
    QTest::mouseMove(&tabs, tabs.rowRect(idle).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(idle).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{1}, 10000);
    QVERIFY(window.overlay() == nullptr);
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);

    // Middle-click on an idle tab: gone, no confirmation.
    QTest::mouseClick(&tabs, Qt::MiddleButton, {}, tabs.rowRect(layout.tabs.back().id).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{1}, 10000);
    QVERIFY(window.overlay() == nullptr);
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);

    // A quick second middle click arrives as a double-click, not a press:
    // it closes the tab under it all the same.
    const QPoint spot = tabs.rowRect(layout.tabs.back().id).center();
    QMouseEvent second(QEvent::MouseButtonDblClick, QPointF(spot), QPointF(tabs.mapToGlobal(spot)), Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QApplication::sendEvent(&tabs, &second);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{1}, 10000);

    shutdownDaemon(window.daemon());
}

// New Tab without layouts opens a single pane; with layouts it opens a
// picker (Single Pane first), and the last choice is preselected.
void TestDaemonClient::newTabPicker()
{
    using matute::client::PopupMenu;
    namespace theme = matute::client::theme;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));

    // A copy on purpose: theme::settings() is the global the test replaces.
    const matute::config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)

    const auto openMenu = [&window]() -> PopupMenu* {
        for (PopupMenu* menu : window.findChildren<PopupMenu*>()) {
            if (menu->isVisible()) {
                return menu;
            }
        }

        return nullptr;
    };

    matute::config::Settings settings = previous;
    settings.layouts.clear();
    theme::setSettings(settings);
    window.openNewTab(false);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QVERIFY(layout.tabs.back().root.isLeaf());
    QVERIFY(openMenu() == nullptr);

    const auto parsed = matute::config::parseSettings(QStringLiteral("[layouts.trio]\nshape = \"a | (b / c)\"\nname = \"trio\"\n"));
    QCOMPARE(parsed.settings.layouts.size(), std::size_t{1});
    settings.layouts = parsed.settings.layouts;
    theme::setSettings(settings);

    // Nothing chosen yet: Single Pane is highlighted; Down skips the line
    // to the layout.
    window.openNewTab(false);
    PopupMenu* menu = openMenu();
    QVERIFY(menu != nullptr);
    QTest::keyClick(menu, Qt::Key_Down);
    QTest::keyClick(menu, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    QCOMPARE(layout.tabs.back().name, QStringLiteral("trio"));
    QCOMPARE(matute::protocol::panesInOrder(layout.tabs.back().root).size(), std::size_t{3});

    // Now the layout is the last choice: Enter repeats it.
    window.openNewTab(false);
    menu = openMenu();
    QVERIFY(menu != nullptr);
    QTest::keyClick(menu, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{4}, 10000);
    QCOMPARE(matute::protocol::panesInOrder(layout.tabs.back().root).size(), std::size_t{3});
    theme::setSettings(previous);
    shutdownDaemon(window.daemon());
}

// Ctrl+Shift+W on a pane running a program asks first (Escape keeps it),
// then closes it once confirmed.
void TestDaemonClient::agentBadgesAndAttention()
{
    using matute::client::Action;
    using matute::protocol::AgentState;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& area = window.terminalArea();
    const auto& tabs = window.tabList();
    const PaneId first = area.focusedPane();

    // What a hook would send, through the same request.
    const auto notify = [&window](PaneId pane, const char* state) {
        window.daemon().request(
            QStringLiteral("agent.notify"),
            {{QStringLiteral("pane"), static_cast<qint64>(pane)}, {QStringLiteral("state"), QLatin1String(state)}, {QStringLiteral("agent"), QStringLiteral("claude")}}
        );
    };

    const auto stateOf = [&window](PaneId pane) {
        const auto found = window.paneInfo().find(pane);
        return found == window.paneInfo().end() ? AgentState::None : found->second.agentState;
    };

    // One pane: needs_input animates the tab, but no attention line.
    notify(first, "needs_input");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(first), AgentState::NeedsInput, 5000);
    QVERIFY(tabs.isAnimating());
    QVERIFY(!area.viewFor(first)->attention());

    // Split: now the pane gets the line, the new pane none.
    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(area.focusedPane() != first && area.viewFor(area.focusedPane()) != nullptr, 10000);
    const PaneId second = area.focusedPane();
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(first)->attention(), 5000);
    QVERIFY(!area.viewFor(second)->attention());

    // Done: no line, nothing moving (a still check).
    notify(first, "done");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(first), AgentState::Done, 5000);
    QVERIFY(!area.viewFor(first)->attention());
    QVERIFY(!tabs.isAnimating());

    // Moving focus to the finished pane acknowledges it (daemon side).
    window.runAction(Action::FocusLeft);
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(first), AgentState::Idle, 5000);

    // Working animates only while the window is shown.
    notify(second, "working");
    QTRY_VERIFY_WITH_TIMEOUT(tabs.isAnimating(), 5000);
    window.hide();
    QTRY_VERIFY_WITH_TIMEOUT(!tabs.isAnimating(), 5000);
    window.show();
    QTRY_VERIFY_WITH_TIMEOUT(tabs.isAnimating(), 5000);

    // SessionEnd: back to nothing.
    notify(second, "none");
    QTRY_VERIFY_WITH_TIMEOUT(!tabs.isAnimating(), 5000);
    shutdownDaemon(window.daemon());
}

// The tab peek against a real daemon: resting on another tab's row opens the
// card on its pane after the delay, the card follows that pane's output
// though its tab isn't shown, and a click on it goes there.
void TestDaemonClient::tabPeek()
{
    using matute::client::Action;
    using matute::client::TabList;
    using matute::client::TabPeek;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& layout = window.currentLayout();
    const auto& area = window.terminalArea();
    TabList& tabs = window.tabList();
    TabPeek& peek = window.tabPeek();
    const PaneId first = area.focusedPane();
    const TabId firstTab = layout.activeTab;
    window.runAction(Action::NewTab);
    QTRY_VERIFY_WITH_TIMEOUT(area.focusedPane() != first && area.focusedPane() != 0, 10000);
    const TabId secondTab = layout.activeTab;

    // Off by default: resting on a row does nothing.
    Q_EMIT tabs.hoverChanged(firstTab);
    QTest::qWait(TabPeek::kOpenDelayMs + 150);
    QCOMPARE(peek.pane(), PaneId{0});
    Q_EMIT tabs.hoverChanged(0);
    setTabPeek(true);

    // The tab you are on has nothing to peek at.
    Q_EMIT tabs.hoverChanged(secondTab);
    QTest::qWait(TabPeek::kOpenDelayMs + 150);
    QCOMPARE(peek.pane(), PaneId{0});

    // The other tab's row opens the card, after the delay.
    Q_EMIT tabs.hoverChanged(firstTab);
    QCOMPARE(peek.pane(), PaneId{0});
    QTRY_COMPARE_WITH_TIMEOUT(peek.pane(), first, 2000);
    QVERIFY(peek.isVisible());

    // Its pane's output arrives while the card is open (session.watch).
    window.daemon().request(QStringLiteral("pane.send_text"), {{QStringLiteral("pane"), static_cast<qint64>(first)}, {QStringLiteral("text"), QStringLiteral("peeked\r")}});
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*area.viewFor(first)).contains(QStringLiteral("got:peeked")), 10000);

    // Off the row it closes after a moment, and stops watching: output that
    // comes now doesn't reach the hidden view.
    Q_EMIT tabs.hoverChanged(0);
    QTRY_COMPARE_WITH_TIMEOUT(peek.pane(), PaneId{0}, 2000);
    QTest::qWait(100);
    window.daemon().request(QStringLiteral("pane.send_text"), {{QStringLiteral("pane"), static_cast<qint64>(first)}, {QStringLiteral("text"), QStringLiteral("unseen\r")}});
    QTest::qWait(500);
    QVERIFY(!screenText(*area.viewFor(first)).contains(QStringLiteral("got:unseen")));

    // A click on the card goes to its pane and closes it.
    Q_EMIT tabs.hoverChanged(firstTab);
    QTRY_COMPARE_WITH_TIMEOUT(peek.pane(), first, 2000);
    QTest::mouseClick(&peek, Qt::LeftButton, {}, peek.rect().center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, firstTab, 5000);
    QCOMPARE(peek.pane(), PaneId{0});
    setTabPeek(false);
    shutdownDaemon(window.daemon());
}

// The tab peek on a collapsed group's row shows the pane its ring is about,
// also when that agent is working in a subtab other than the one a click
// opens, and follows the ring as the agents change; the tooltip makes way
// for the card only where the card opens. The card takes no clicks outside
// itself.
void TestDaemonClient::tabPeekFollowsTheRing()
{
    using matute::client::TabPeek;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFirstTab(window));
    setAutoCollapse(window.tabList(), true);
    setTabPeek(true);

    const auto restore = qScopeGuard([&window] {
        setTabPeek(false);
        setAutoCollapse(window.tabList(), false);
    });

    SubtabGroup group;
    openSubtabGroup(window, group);

    if (QTest::currentTestFailed()) {
        return;
    }

    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();
    TabPeek& peek = window.tabPeek();

    const auto paneOf = [&layout](TabId tab) {
        const auto found = std::ranges::find(layout.tabs, tab, &matute::protocol::TabLayout::id);
        return found == layout.tabs.end() ? PaneId{0} : found->focusedPane;
    };

    const PaneId a1 = paneOf(group.a1);
    const PaneId a2 = paneOf(group.a2);
    QVERIFY(a1 != 0 && a2 != 0);

    // No agents: the subtab the row opens (used last), and nothing on the
    // active tab's row.
    QCOMPARE(tabs.groupTarget(group.a), group.a2);
    QCOMPARE(tabs.peekPane(group.a), a2);
    QCOMPARE(tabs.peekPane(group.b), PaneId{0});
    Q_EMIT tabs.hoverChanged(group.a);
    QTRY_COMPARE_WITH_TIMEOUT(peek.pane(), a2, 2000);

    // Clicks around the card go through to what is under it.
    QVERIFY(peek.mask().contains(peek.rect().center()));
    QVERIFY(!peek.mask().contains(QPoint(1, 1)));

    // An agent working in the other subtab: the row's spinner is about it,
    // so the open card moves there though a click still opens A2.
    window.daemon().request(
        QStringLiteral("agent.notify"),
        {{QStringLiteral("pane"), static_cast<qint64>(a1)}, {QStringLiteral("state"), QStringLiteral("working")}, {QStringLiteral("agent"), QStringLiteral("claude")}}
    );

    QTRY_COMPARE_WITH_TIMEOUT(peek.pane(), a1, 5000);
    QCOMPARE(tabs.peekPane(group.a), a1);
    Q_EMIT tabs.hoverChanged(0);
    QTRY_COMPARE_WITH_TIMEOUT(peek.pane(), PaneId{0}, 2000);
    shutdownDaemon(window.daemon());
}

// Go Back goes to the panes asking for attention first (needing input before
// done, the longest-waiting first, each once), clearing a filter that hides
// them, and only then walks the tabs used before.
void TestDaemonClient::goBackPrefersAttention()
{
    using matute::client::Action;
    using matute::protocol::AgentState;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const auto& layout = window.currentLayout();
    QVERIFY(waitForFirstTab(window));
    const std::array names = {QStringLiteral("qxone"), QStringLiteral("zvtwo"), QStringLiteral("zvthree"), QStringLiteral("qxfour")};
    QVERIFY(openNamedTabs(window, names));
    const matute::client::ActionButtons& buttons = window.titleBar().actions();
    QLineEdit* filter = window.sidebar().filterField();

    const auto paneOf = [&layout](std::size_t index) {
        return layout.tabs.at(index).focusedPane;
    };

    const auto notify = [&window](PaneId pane, const char* state) {
        window.daemon().request(
            QStringLiteral("agent.notify"),
            {{QStringLiteral("pane"), static_cast<qint64>(pane)}, {QStringLiteral("state"), QLatin1String(state)}, {QStringLiteral("agent"), QStringLiteral("claude")}}
        );
    };

    const auto stateOf = [&window](PaneId pane) {
        const auto found = window.paneInfo().find(pane);
        return found == window.paneInfo().end() ? AgentState::None : found->second.agentState;
    };

    // On the last tab: the first is done, then the third and the second need
    // input, in that order.
    window.runAction(Action::GoToTab4);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(3).id, 5000);
    QVERIFY(!buttons.goBackAttention());
    notify(paneOf(0), "done");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(0)), AgentState::Done, 5000);
    notify(paneOf(2), "needs_input");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(2)), AgentState::NeedsInput, 5000);
    notify(paneOf(1), "needs_input");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(1)), AgentState::NeedsInput, 5000);
    QVERIFY(buttons.goBackAttention());

    // A filter hiding the waiting tab is cleared by the jump.
    filter->setText(QStringLiteral("qx"));
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(2).id, 5000);
    QVERIFY(filter->text().isEmpty());
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(1).id, 5000);

    // Then the done one, which arriving acknowledges.
    QVERIFY(buttons.goBackAttention());
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(0).id, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(0)), AgentState::Idle, 5000);

    // The two still wait, but each was offered once: back to the visit order.
    QVERIFY(!buttons.goBackAttention());
    QVERIFY(buttons.goBackEnabled());
    const TabId before = layout.activeTab;
    window.runAction(Action::GoBack);
    QTRY_VERIFY_WITH_TIMEOUT(layout.activeTab != before, 5000);

    // A new state is a new reason: answered and waiting again.
    const TabId here = layout.activeTab;
    const std::size_t away = here == layout.tabs.at(2).id ? 1 : 2;
    notify(paneOf(away), "working");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(away)), AgentState::Working, 5000);
    QVERIFY(!buttons.goBackAttention());
    notify(paneOf(away), "needs_input");
    QTRY_COMPARE_WITH_TIMEOUT(stateOf(paneOf(away)), AgentState::NeedsInput, 5000);
    QVERIFY(buttons.goBackAttention());
    window.runAction(Action::GoBack);
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.at(away).id, 5000);
    shutdownDaemon(window.daemon());
}

// A tab's own background (the tab menu's Background) stands in for the
// setting while that tab is the active one; its subtabs share it unless
// they have their own.
void TestDaemonClient::tabBackgroundFollowsTheActiveTab()
{
    namespace theme = matute::client::theme;
    using matute::client::Action;

    // Not shown: the offscreen platform has no OpenGL for the background.
    matute::client::MainWindow window;
    window.resize(900, 500);
    window.start();
    const matute::protocol::Layout& layout = window.currentLayout();

    // The window is never shown, so its views never become visible: wait for
    // the daemon's first layout instead of waitForFocusedView.
    QTRY_VERIFY_WITH_TIMEOUT(window.daemon().state() == DaemonClient::State::Attached && !layout.tabs.empty(), 15000);

    const std::size_t tabs = layout.tabs.size();
    const matute::protocol::TabId first = layout.activeTab;
    const QString setting = theme::settings().backgroundAnimation;
    QVERIFY(theme::tabBackground().isEmpty());

    Q_EMIT window.tabList().backgroundRequested(first, QStringLiteral("mist"));
    QTRY_COMPARE_WITH_TIMEOUT(theme::tabBackground(), QStringLiteral("mist"), 5000);
    QCOMPARE(theme::backgroundAnimation(), QStringLiteral("mist"));
    QVERIFY(theme::backgroundAnimated());
    QCOMPARE(window.sidebar().backgroundSwitcher()->label(), QStringLiteral("Tab · Mist"));
    QCOMPARE(theme::settings().backgroundAnimation, setting);

    // Another tab shows the setting again.
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), tabs + 1, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(theme::tabBackground().isEmpty(), 5000);
    QCOMPARE(theme::backgroundAnimation(), setting);

    // Back on the first one, and in a subtab of it.
    Q_EMIT window.tabList().activateRequested(first);
    QTRY_COMPARE_WITH_TIMEOUT(theme::tabBackground(), QStringLiteral("mist"), 5000);
    window.runAction(Action::NewSubtab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), tabs + 2, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(layout.activeTab != first, 5000);
    const matute::protocol::TabId subtab = layout.activeTab;
    QCOMPARE(theme::tabBackground(), QStringLiteral("mist"));

    // The subtab's own wins, "off" included: a plain tab among animated ones.
    Q_EMIT window.tabList().backgroundRequested(subtab, QStringLiteral("off"));
    QTRY_COMPARE_WITH_TIMEOUT(theme::tabBackground(), QStringLiteral("off"), 5000);
    QVERIFY(!theme::backgroundAnimated());
    QCOMPARE(theme::terminalBackgroundAlpha(), 1.0);
    QCOMPARE(window.sidebar().backgroundSwitcher()->label(), QStringLiteral("Tab · Off"));

    // Default again: the parent's, then the setting.
    Q_EMIT window.tabList().backgroundRequested(subtab, QString());
    QTRY_COMPARE_WITH_TIMEOUT(theme::tabBackground(), QStringLiteral("mist"), 5000);
    Q_EMIT window.tabList().backgroundRequested(first, QString());
    QTRY_VERIFY_WITH_TIMEOUT(theme::tabBackground().isEmpty(), 5000);
    shutdownDaemon(window.daemon());
}

// The Color Theme menu by keyboard: a theme highlighted in a group's submenu
// shows in the terminal at once without being saved, and the saved colors
// return when the highlight leaves or the menu closes.
void TestDaemonClient::colorThemeMenuPreviews()
{
    using matute::client::theme::settings;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    matute::client::TerminalView* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    matute::client::PopupMenu& menu = window.mainMenu();

    // The default theme, then the first two of the first group's submenu.
    const std::span<const matute::config::ColorTheme> themes = matute::config::colorThemes();
    const matute::config::ColorTheme& first = themes[0];
    const matute::config::ColorTheme& second = themes[1];
    const matute::config::ColorTheme& third = themes[2];
    QVERIFY(first.group.isEmpty());
    QCOMPARE(second.group, third.group);
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), opaqueRgb(first.background), 5000);

    // The menu opens on the saved theme. A group's row previews nothing;
    // Right moves into its submenu, where the highlighted theme shows in the
    // terminal at once (no key press in the pane) without being saved.
    window.openColorThemeMenu(false);
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QCOMPARE(menu.openSubmenu(), -1);
    QTest::keyClick(&menu, Qt::Key_Down);
    QCOMPARE(menu.openSubmenu(), 2);
    QCOMPARE(settings().colorTheme, QString(first.name));
    QTest::keyClick(&menu, Qt::Key_Right);
    QCOMPARE(settings().colorTheme, QString(second.name));
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), opaqueRgb(second.background), 5000);
    QCOMPARE(window.settingsStore().settings().colorTheme, QString(first.name));

    // Back on the group's row, or with the pointer off the menu, no theme
    // is highlighted: the saved colors return.
    QTest::keyClick(&menu, Qt::Key_Left);
    QCOMPARE(settings().colorTheme, QString(first.name));
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), opaqueRgb(first.background), 5000);
    QTest::keyClick(&menu, Qt::Key_Right);
    QCOMPARE(settings().colorTheme, QString(second.name));
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(&menu, &leave);
    QCOMPARE(settings().colorTheme, QString(first.name));

    // The submenu itself closes a moment after the pointer left.
    QCOMPARE(menu.openSubmenu(), 2);
    QTRY_COMPARE_WITH_TIMEOUT(menu.openSubmenu(), -1, 5000);

    // Escape closes the whole menu and drops a preview. With no highlight
    // left, Down starts from the top again: the default theme, then the group.
    QTest::keyClick(&menu, Qt::Key_Down);
    QTest::keyClick(&menu, Qt::Key_Down);
    QTest::keyClick(&menu, Qt::Key_Right);
    QCOMPARE(settings().colorTheme, QString(second.name));
    QTest::keyClick(&menu, Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(!menu.isVisible(), 5000);
    QCOMPARE(settings().colorTheme, QString(first.name));
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), opaqueRgb(first.background), 5000);
    shutdownDaemon(window.daemon());
}

// Choosing in the Color Theme menu: Enter saves the highlighted theme to the
// settings file, the menu then opens on it, and colors the file sets itself
// stay under a preview.
void TestDaemonClient::colorThemeMenuSaves()
{
    using matute::client::theme::settings;
    using matute::protocol::Rgb;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    matute::client::TerminalView* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    matute::client::PopupMenu& menu = window.mainMenu();
    const std::span<const matute::config::ColorTheme> themes = matute::config::colorThemes();
    const matute::config::ColorTheme& first = themes[0];
    const matute::config::ColorTheme& second = themes[1];
    const matute::config::ColorTheme& third = themes[2];
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), opaqueRgb(first.background), 5000);

    // Enter saves the highlighted theme to the file, and the menu then
    // opens inside its group.
    window.openColorThemeMenu(false);
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QTest::keyClick(&menu, Qt::Key_Down);
    QTest::keyClick(&menu, Qt::Key_Return);
    QTest::keyClick(&menu, Qt::Key_Down);
    QCOMPARE(settings().colorTheme, QString(third.name));
    QTest::keyClick(&menu, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(window.settingsStore().settings().colorTheme, QString(third.name), 5000);
    QVERIFY(window.settingsStore().text().contains(QStringLiteral("theme = \"%1\"").arg(QString(third.name))));
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), opaqueRgb(third.background), 5000);
    window.openColorThemeMenu(false);
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QCOMPARE(menu.openSubmenu(), 2);
    QTest::keyClick(&menu, Qt::Key_Up);
    QCOMPARE(settings().colorTheme, QString(second.name));
    QTest::keyClick(&menu, Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(!menu.isVisible(), 5000);
    QCOMPARE(settings().colorTheme, QString(third.name));

    // The file's own colors stay under a preview.
    QVERIFY(window.settingsStore().save(QStringLiteral("[colors]\nbackground = \"#010203\"\n")));
    QTRY_COMPARE_WITH_TIMEOUT(paneBackground(*view), (Rgb{1, 2, 3}), 5000);
    window.openColorThemeMenu(false);
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QTest::keyClick(&menu, Qt::Key_Down);
    QTest::keyClick(&menu, Qt::Key_Right);
    QCOMPARE(settings().colorTheme, QString(second.name));
    QCOMPARE(settings().background, matute::config::Rgba{0xFF010203});
    QCOMPARE(settings().foreground, second.foreground);
    QTest::keyClick(&menu, Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(!menu.isVisible(), 5000);
    QVERIFY(settings() == window.settingsStore().settings());

    // Restore defaults.
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_COMPARE_WITH_TIMEOUT(settings().colorTheme, QString(first.name), 5000);
    shutdownDaemon(window.daemon());
}

// A bell in an inactive tab sets a sticky indicator (tabs.bell = "sticky" by
// default) that clears when clicked; switching tabs.bell to "flash" or "off"
// clears existing indicators and stops new ones from sticking.
void TestDaemonClient::stickyTabBell()
{
    using matute::client::Action;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& layout = window.currentLayout();
    matute::client::TabList& tabs = window.tabList();
    const TabId firstTab = layout.activeTab;
    const PaneId firstPane = window.terminalArea().focusedPane();

    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    const TabId secondTab = layout.activeTab;
    const PaneId secondPane = window.terminalArea().focusedPane();
    QVERIFY(secondTab != firstTab);

    // Active tab: flashes only, never sticks.
    Q_EMIT window.daemon().paneBell(secondPane);
    QVERIFY(!tabs.hasBell(secondTab));

    // Inactive tab: sticky bell sticks until clicked.
    Q_EMIT window.daemon().paneBell(firstPane);
    QVERIFY(tabs.hasBell(firstTab));
    const QRect firstRow = tabs.rowRect(firstTab);
    QVERIFY(!firstRow.isNull());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, firstRow.center());
    QVERIFY(!tabs.hasBell(firstTab));
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, firstTab, 5000);

    // Changing tabs.bell to "flash" clears existing sticky bells and stops new ones.
    Q_EMIT window.daemon().paneBell(secondPane);
    QVERIFY(tabs.hasBell(secondTab));
    QVERIFY(window.settingsStore().save(QStringLiteral("[tabs]\nbell = \"flash\"\n")));
    QTRY_VERIFY_WITH_TIMEOUT(!tabs.hasBell(secondTab), 5000);
    Q_EMIT window.daemon().paneBell(secondPane);
    QVERIFY(!tabs.hasBell(secondTab));

    // "off" also leaves no sticky indicator.
    QVERIFY(window.settingsStore().save(QStringLiteral("[tabs]\nbell = \"off\"\n")));
    QTRY_COMPARE_WITH_TIMEOUT(matute::client::theme::settings().tabBell, QStringLiteral("off"), 5000);
    Q_EMIT window.daemon().paneBell(secondPane);
    QVERIFY(!tabs.hasBell(secondTab));

    // Restore defaults.
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_COMPARE_WITH_TIMEOUT(matute::client::theme::settings().tabBell, QStringLiteral("sticky"), 5000);
    shutdownDaemon(window.daemon());
}

namespace {

// What a hook would send, through the window's own connection.
void notifyAgent(matute::client::MainWindow& window, matute::protocol::PaneId pane, const char* state, const QString& message = {})
{
    window.daemon().request(
        QStringLiteral("agent.notify"),
        {{QStringLiteral("pane"), static_cast<qint64>(pane)},
         {QStringLiteral("state"), QLatin1String(state)},
         {QStringLiteral("agent"), QStringLiteral("claude")},
         {QStringLiteral("message"), message}}
    );
}

bool agentStateIs(const matute::client::MainWindow& window, matute::protocol::PaneId pane, matute::protocol::AgentState state)
{
    const auto found = window.paneInfo().find(pane);
    return found != window.paneInfo().end() && found->second.agentState == state;
}

} // namespace

// No daemon needed: the Notifier base class's entry bookkeeping.
void TestDaemonClient::notifierBookkeeping()
{
    // A failed Notify leaves nothing behind that looks shown.
    FailingNotifier failing;
    failing.show(7, QStringLiteral("s"), QStringLiteral("b"));
    QVERIFY(failing.shownPanes().empty());

    // Replacing and withdrawing while close() reports back synchronously
    // (ASan would catch a use of the erased entry).
    EchoingNotifier echoing;
    echoing.show(1, QStringLiteral("first"), {});
    echoing.show(1, QStringLiteral("second"), {});
    QCOMPARE(echoing.closed, (std::vector<std::uint32_t>{1}));
    QCOMPARE(echoing.shownPanes(), (std::set<matute::protocol::PaneId>{1}));
    echoing.withdraw(1);
    QCOMPARE(echoing.closed, (std::vector<std::uint32_t>{1, 2}));
    QVERIFY(echoing.shownPanes().empty());
}

void TestDaemonClient::desktopNotifications()
{
    using matute::client::Action;
    using matute::protocol::PaneId;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    auto* notifier = new FakeNotifier(&window);
    window.setNotifier(notifier);
    window.resize(1000, 600);
    window.show();
    window.activateWindow();
    window.start();
    QVERIFY(waitForFocusedView(window) != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);
    const auto& layout = window.currentLayout();
    const auto& area = window.terminalArea();
    const PaneId agentPane = area.focusedPane();
    const TabId agentTab = layout.activeTab;

    const auto notify = [&window](PaneId pane, const char* state, const QString& message = {}) {
        notifyAgent(window, pane, state, message);
    };

    // Visible pane (active tab, active window): nothing.
    notify(agentPane, "needs_input");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, agentPane, matute::protocol::AgentState::NeedsInput), 5000);
    QVERIFY(notifier->shown.empty());

    // In a background tab: done notifies; working again withdraws it.
    window.runAction(Action::NewTab);
    QTRY_VERIFY_WITH_TIMEOUT(layout.activeTab != agentTab && area.focusedPane() != 0, 10000);
    notify(agentPane, "done");
    QTRY_COMPARE_WITH_TIMEOUT(notifier->shown.size(), std::size_t{1}, 5000);
    QCOMPARE(notifier->shown.back().summary, QStringLiteral("Claude is done"));
    notify(agentPane, "working");
    QTRY_COMPARE_WITH_TIMEOUT(notifier->closed.size(), std::size_t{1}, 5000);
    QVERIFY(notifier->shownPanes().empty());

    // needs_input with a message; clicking selects the pane's tab and pane.
    notify(agentPane, "needs_input", QStringLiteral("Permission: Bash"));
    QTRY_COMPARE_WITH_TIMEOUT(notifier->shown.size(), std::size_t{2}, 5000);
    QCOMPARE(notifier->shown.back().summary, QStringLiteral("Claude needs your input"));
    QVERIFY(notifier->shown.back().body.startsWith(QStringLiteral("Permission: Bash\n")));
    notifier->click(notifier->shown.back().id, QStringLiteral("token-from-the-server"));
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, agentTab, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), agentPane, 5000);
    qunsetenv("XDG_ACTIVATION_TOKEN");

    // Window not active: even the active tab's pane notifies; coming back
    // to the window withdraws what is now on screen.
    QWidget other;
    other.show();
    other.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isActiveWindow(), 5000);
    notify(agentPane, "done");
    QTRY_COMPARE_WITH_TIMEOUT(notifier->shown.size(), std::size_t{3}, 5000);
    const std::size_t closedBefore = notifier->closed.size();
    window.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(notifier->closed.size(), closedBefore + 1, 5000);

    shutdownDaemon(window.daemon());
}

// A pane the user is on (focused, in the active window) doesn't keep a done
// mark: the window tells the daemon it was seen. A done pane beside it, or
// one behind another window, waits until the user is on it.
void TestDaemonClient::focusedDoneIsAcknowledged()
{
    using matute::client::Action;
    using matute::protocol::AgentState;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    window.resize(1000, 600);
    window.show();
    window.activateWindow();
    window.start();
    QVERIFY(waitForFocusedView(window) != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);
    const auto& area = window.terminalArea();
    const PaneId first = area.focusedPane();

    const auto notify = [&window](PaneId pane, const char* state) {
        notifyAgent(window, pane, state, {});
    };

    // Finished in front of the user: working, then idle again by itself.
    notify(first, "working");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, first, AgentState::Working), 5000);
    notify(first, "done");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, first, AgentState::Idle), 5000);

    // The pane beside the focused one keeps its mark until focus gets there.
    window.runAction(Action::SplitRight);
    QTRY_VERIFY_WITH_TIMEOUT(area.focusedPane() != first && area.viewFor(area.focusedPane()) != nullptr, 10000);
    const PaneId second = area.focusedPane();
    notify(first, "done");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, first, AgentState::Done), 5000);
    QTest::qWait(300);
    QVERIFY(agentStateIs(window, first, AgentState::Done));
    window.runAction(Action::FocusLeft);
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, first, AgentState::Idle), 5000);
    window.runAction(Action::FocusRight);
    QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), second, 5000);

    // Behind another window even the focused pane waits, until the user
    // comes back to this one.
    QWidget other;
    other.show();
    other.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(!window.isActiveWindow(), 5000);
    notify(second, "done");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, second, AgentState::Done), 5000);
    QTest::qWait(300);
    QVERIFY(agentStateIs(window, second, AgentState::Done));
    window.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, second, AgentState::Idle), 5000);
    shutdownDaemon(window.daemon());
}

void TestDaemonClient::oscNotificationsAndAttach()
{
    using matute::client::Action;
    using matute::protocol::AgentState;
    using matute::protocol::PaneId;

    matute::client::MainWindow window;
    auto* notifier = new FakeNotifier(&window);
    window.setNotifier(notifier);
    window.resize(1000, 600);
    window.show();
    window.activateWindow();
    window.start();
    QVERIFY(waitForFocusedView(window) != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);
    const PaneId background = window.terminalArea().focusedPane();
    const matute::protocol::TabId backgroundTab = window.currentLayout().activeTab;
    window.runAction(Action::NewTab);
    QTRY_VERIFY_WITH_TIMEOUT(window.terminalArea().focusedPane() != background && window.terminalArea().focusedPane() != 0, 10000);

    // The test shell echoes the line, so the sequence reaches the terminal.
    const auto osc = [&window](PaneId pane, const QString& title) {
        window.daemon().request(
            QStringLiteral("pane.send_text"),
            {{QStringLiteral("pane"), static_cast<qint64>(pane)}, {QStringLiteral("text"), QStringLiteral("\x1b]777;notify;%1;finished\x07\r").arg(title)}}
        );
    };

    // OSC 777 from a background pane with no agent in it: notifies and marks sticky bell.
    osc(background, QStringLiteral("Build"));
    QTRY_COMPARE_WITH_TIMEOUT(notifier->shown.size(), std::size_t{1}, 5000);
    QCOMPARE(notifier->shown.back().summary, QStringLiteral("Build"));
    QVERIFY(notifier->shown.back().body.startsWith(QStringLiteral("finished")));
    QVERIFY(window.tabList().hasBell(backgroundTab));

    // Once an agent reports from the pane, its own OSC notifications are dropped (no sticky bell either).
    window.tabList().clearBells();
    notifyAgent(window, background, "idle");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, background, AgentState::Idle), 5000);
    osc(background, QStringLiteral("Again"));
    QTest::qWait(500);
    QCOMPARE(notifier->shown.size(), std::size_t{1});
    QVERIFY(!window.tabList().hasBell(backgroundTab));

    // A new window attaching to a pane already waiting doesn't notify for it.
    notifyAgent(window, background, "needs_input");
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(window, background, AgentState::NeedsInput), 5000);
    matute::client::MainWindow second;
    auto* secondNotifier = new FakeNotifier(&second);
    second.setNotifier(secondNotifier);
    second.show();
    second.start();
    QVERIFY(waitForFocusedView(second) != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(agentStateIs(second, background, AgentState::NeedsInput), 5000);
    QTest::qWait(300);
    QVERIFY(secondNotifier->shown.empty());
    shutdownDaemon(second.daemon());
}

void TestDaemonClient::closingABusyPaneAsks()
{
    using matute::client::Action;

    matute::client::MainWindow window;
    startWindow(window, QSize(1000, 600));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& layout = window.currentLayout();
    const auto& area = window.terminalArea();

    const auto paneCount = [&layout] {
        const auto active = std::ranges::find(layout.tabs, layout.activeTab, &matute::protocol::TabLayout::id);
        return active == layout.tabs.end() ? std::size_t{0} : matute::protocol::panesInOrder(active->root).size();
    };

    window.runAction(Action::SplitRight);
    QTRY_COMPARE_WITH_TIMEOUT(paneCount(), std::size_t{2}, 10000);
    matute::client::TerminalView* busy = waitForFocusedView(window);
    QVERIFY(busy != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*busy).contains(QStringLiteral("client test ready")), 10000);
    QTest::keyClicks(busy, QStringLiteral("sleep"));
    QTest::keyClick(busy, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*busy).contains(QStringLiteral("got:sleep")), 10000);

    // The question names the program; Escape cancels.
    window.runAction(Action::ClosePane);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QVERIFY(window.overlay()->findChildren<QLabel*>().at(1)->text().contains(QStringLiteral("sleep")));
    QTest::keyClick(window.overlay()->button(QStringLiteral("Cancel")), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);
    QTest::qWait(200);
    QCOMPARE(paneCount(), std::size_t{2});

    // Confirming closes it.
    window.runAction(Action::ClosePane);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Close Pane")), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(paneCount(), std::size_t{1}, 10000);
    QVERIFY(area.viewFor(area.focusedPane()) != nullptr);

    // The tab's last pane, only its shell running: the tab closes without a
    // question (tabs.confirm-close is off by default), like its x button.
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QVERIFY(waitForFocusedView(window) != nullptr);
    window.runAction(Action::ClosePane);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{1}, 10000);
    QVERIFY(window.overlay() == nullptr);
    shutdownDaemon(window.daemon());
}

// The main menu by keyboard (Down, Enter runs New Tab), the About card
// (Enter presses its focused Close), then Quit and Kill All Sessions: the
// daemon goes away, the window closes and no new daemon is started.
// Previous / Next Command mark the commands the shell marked (OSC 133), Copy
// Command and Copy Command Output copy the marked one's (the last one's
// without a mark), and a note says what happened.
void TestDaemonClient::commandMarksAndCopies()
{
    using matute::client::Action;

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("client test ready")), 10000);

    // Nothing marked by the shell yet: a note, no mark.
    view->runAction(Action::PreviousCommand);
    QTRY_VERIFY_WITH_TIMEOUT(view->noteText().startsWith(QStringLiteral("No commands here")), 5000);
    QVERIFY(!view->markedCommand().has_value());

    // The test shell answers each line with "got:<line>", so the marks in a
    // line reach the terminal: two commands, each with a line of output.
    const auto send = [&window, view](const QString& line) {
        window.daemon().request(QStringLiteral("pane.send_text"), {{QStringLiteral("pane"), static_cast<qint64>(view->pane())}, {QStringLiteral("text"), line + QLatin1Char('\r')}});
    };

    const QString prompt = QStringLiteral("\x1b]133;A\x07$ \x1b]133;B\x07%1\x1b]133;C\x07");
    send(prompt.arg(QStringLiteral("first")));
    send(QStringLiteral("alpha"));
    send(QStringLiteral("\x1b]133;D\x07") + prompt.arg(QStringLiteral("second")));
    send(QStringLiteral("beta"));
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:beta")), 10000);

    // Without a mark: the last command.
    QGuiApplication::clipboard()->clear();
    view->runAction(Action::CopyCommand);
    QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::clipboard()->text(), QStringLiteral("second"), 5000);
    QCOMPARE(view->noteText(), QStringLiteral("Copied command"));

    // Previous Command marks the last one, then the one before it.
    view->runAction(Action::PreviousCommand);
    QTRY_VERIFY_WITH_TIMEOUT(view->markedCommand().has_value(), 5000);
    const std::uint32_t second = view->markedCommand().value_or(0);
    view->runAction(Action::PreviousCommand);
    QTRY_VERIFY_WITH_TIMEOUT(view->markedCommand().value_or(second) < second, 5000);
    const std::uint32_t first = view->markedCommand().value_or(0);

    // The copies follow the mark.
    view->runAction(Action::CopyCommand);
    QTRY_COMPARE_WITH_TIMEOUT(QGuiApplication::clipboard()->text(), QStringLiteral("first"), 5000);
    view->runAction(Action::CopyCommandOutput);
    QTRY_VERIFY_WITH_TIMEOUT(QGuiApplication::clipboard()->text().contains(QStringLiteral("got:alpha")), 5000);
    QVERIFY(!QGuiApplication::clipboard()->text().contains(QStringLiteral("got:beta")));
    QVERIFY(view->noteText().startsWith(QStringLiteral("Copied output")));

    // No command before the first: a note, the mark stays.
    view->runAction(Action::PreviousCommand);
    QTRY_COMPARE_WITH_TIMEOUT(view->noteText(), QStringLiteral("No earlier command"), 5000);
    QCOMPARE(view->markedCommand(), std::optional<std::uint32_t>{first});

    // Next Command goes forward, and past the last one the mark is gone.
    view->runAction(Action::NextCommand);
    QTRY_COMPARE_WITH_TIMEOUT(view->markedCommand(), std::optional<std::uint32_t>{second}, 5000);
    view->runAction(Action::NextCommand);
    QTRY_VERIFY_WITH_TIMEOUT(!view->markedCommand().has_value(), 5000);

    // Typing drops a mark.
    view->runAction(Action::PreviousCommand);
    QTRY_VERIFY_WITH_TIMEOUT(view->markedCommand().has_value(), 5000);
    QTest::keyClick(view, Qt::Key_X);
    QVERIFY(!view->markedCommand().has_value());
    shutdownDaemon(window.daemon());
}

void TestDaemonClient::findInScrollback()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("client test ready")), 10000);

    // The test shell answers each line with "got:<line>".
    for (int i = 0; i < 2; ++i) {
        QTest::keyClicks(view, QStringLiteral("needle"));
        QTest::keyClick(view, Qt::Key_Return);
    }

    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).count(QStringLiteral("got:needle")) == 2, 10000);

    // Find has no default key: bind Ctrl+Shift+F, which opens the bar with
    // the focus in its field.
    QVERIFY(matute::client::shortcutText(matute::client::Action::Find).isEmpty());
    QVERIFY(window.settingsStore().save(QStringLiteral("[keybindings]\nfind = \"ctrl+shift+f\"\n")));
    QTRY_COMPARE_WITH_TIMEOUT(matute::client::shortcutText(matute::client::Action::Find), QStringLiteral("Ctrl+Shift+F"), 5000);
    QVERIFY(view->findBar() == nullptr);
    QTest::keyClick(view, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
    matute::client::FindBar* bar = view->findBar();
    QVERIFY(bar != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(bar->field()->hasFocus(), 5000);

    // Typing searches the pane; the bar starts on the last match.
    QTest::keyClicks(bar->field(), QStringLiteral("GOT:needle"));
    QTRY_COMPARE_WITH_TIMEOUT(view->matches().size(), std::size_t{2}, 10000);
    QCOMPARE(view->currentMatch(), std::optional<std::size_t>{1});
    QCOMPARE(bar->countText(), QStringLiteral("2 of 2"));
    QVERIFY(view->matches().at(0).start.y < view->matches().at(1).start.y);

    // Enter goes up (and wraps), Shift+Enter back down.
    QTest::keyClick(bar->field(), Qt::Key_Return);
    QCOMPARE(view->currentMatch(), std::optional<std::size_t>{0});
    QCOMPARE(bar->countText(), QStringLiteral("1 of 2"));
    QTest::keyClick(bar->field(), Qt::Key_Return);
    QCOMPARE(view->currentMatch(), std::optional<std::size_t>{1});
    QTest::keyClick(bar->field(), Qt::Key_Return, Qt::ShiftModifier);
    QCOMPARE(view->currentMatch(), std::optional<std::size_t>{0});

    // The binding again, from the field: the bar stays, its text selected.
    QTest::keyClick(bar->field(), Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY(view->findBar() == bar);
    QCOMPARE(bar->field()->selectedText(), QStringLiteral("GOT:needle"));

    // Text that isn't there.
    QTest::keyClicks(bar->field(), QStringLiteral("nowhere to be found"));
    QTRY_COMPARE_WITH_TIMEOUT(bar->countText(), QStringLiteral("No results"), 10000);
    QVERIFY(view->matches().empty());

    // Escape closes it and the terminal types again.
    QTest::keyClick(bar->field(), Qt::Key_Escape);
    QVERIFY(view->findBar() == nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(view->hasFocus(), 5000);
    QTest::keyClicks(view, QStringLiteral("after"));
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:after")), 10000);

    // Back to the defaults.
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_VERIFY_WITH_TIMEOUT(matute::client::shortcutText(matute::client::Action::Find).isEmpty(), 5000);
}

void TestDaemonClient::commandPaletteRunsActions()
{
    using matute::client::PaletteItem;

    // Every word must match; a label starting with the filter comes first,
    // then one with a word starting with it.
    const std::vector<PaletteItem> items = {
        PaletteItem{.label = QStringLiteral("Toggle Sidebar"), .detail = {}, .run = {}},
        PaletteItem{.label = QStringLiteral("Split Right"), .detail = {}, .run = {}},
        PaletteItem{.label = QStringLiteral("Go to Tab: split-test"), .detail = {}, .run = {}},
        PaletteItem{.label = QStringLiteral("Split Down"), .detail = {}, .run = {}},
    };

    QCOMPARE(matute::client::filterPaletteItems(items, QString()), (std::vector<std::size_t>{0, 1, 2, 3}));
    QCOMPARE(matute::client::filterPaletteItems(items, QStringLiteral("split")), (std::vector<std::size_t>{1, 3, 2}));
    QCOMPARE(matute::client::filterPaletteItems(items, QStringLiteral("SPLIT do")), (std::vector<std::size_t>{3}));
    QCOMPARE(matute::client::filterPaletteItems(items, QStringLiteral("side")), (std::vector<std::size_t>{0}));
    QVERIFY(matute::client::filterPaletteItems(items, QStringLiteral("nothing")).empty());

    // The rows run recently lead their group, the last one run first; a
    // label that is no longer a row is skipped.
    const QStringList recent = {QStringLiteral("Split Down"), QStringLiteral("Gone"), QStringLiteral("Go to Tab: split-test")};
    QCOMPARE(matute::client::filterPaletteItems(items, QString(), recent), (std::vector<std::size_t>{3, 2, 0, 1}));
    QCOMPARE(matute::client::filterPaletteItems(items, QStringLiteral("split"), recent), (std::vector<std::size_t>{3, 1, 2}));

    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QVERIFY(window.sidebar().isVisible());

    // Ctrl+Shift+P is left to the programs in the panes (no default key) and
    // the title bar has no palette button by default; the action (main menu,
    // a user binding or button) opens it. Every action is listed, not itself.
    window.runAction(matute::client::Action::CommandPalette);
    matute::client::CommandPalette* palette = window.commandPalette();
    QVERIFY(palette != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(palette->field()->hasFocus(), 5000);
    QVERIFY(palette->shownLabels().contains(QStringLiteral("Split Right")));
    QVERIFY(palette->shownLabels().contains(QStringLiteral("Find")));
    QVERIFY(!palette->shownLabels().contains(QStringLiteral("Command Palette")));
    QCOMPARE(palette->highlightedLabel(), palette->shownLabels().first());

    // Down and Up move the highlight; Up from the first row wraps to the last.
    QTest::keyClick(palette->field(), Qt::Key_Down);
    QCOMPARE(palette->highlightedLabel(), palette->shownLabels().at(1));
    QTest::keyClick(palette->field(), Qt::Key_Up);
    QTest::keyClick(palette->field(), Qt::Key_Up);
    QCOMPARE(palette->highlightedLabel(), palette->shownLabels().last());

    // Typing narrows the list; Enter runs the highlighted row and closes.
    QTest::keyClicks(palette->field(), QStringLiteral("toggle side"));
    QCOMPARE(palette->shownLabels(), QStringList{QStringLiteral("Toggle Sidebar")});
    QTest::keyClick(palette->field(), Qt::Key_Return);
    QVERIFY(window.commandPalette() == nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(!window.sidebar().isVisible(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(view->hasFocus(), 5000);

    // A pane's own action reaches the focused pane.
    window.openCommandPalette();
    palette = window.commandPalette();
    QVERIFY(palette != nullptr);
    QTest::keyClicks(palette->field(), QStringLiteral("find"));
    QCOMPARE(palette->highlightedLabel(), QStringLiteral("Find"));
    QTest::keyClick(palette->field(), Qt::Key_Return);
    QVERIFY(window.commandPalette() == nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(view->findBar() != nullptr, 5000);
    view->closeFind();

    // Escape closes it without running anything; the binding toggles it.
    // The two rows run above now lead the list, the last one first.
    window.openCommandPalette();
    QVERIFY(window.commandPalette() != nullptr);
    QCOMPARE(window.commandPalette()->shownLabels().mid(0, 2), (QStringList{QStringLiteral("Find"), QStringLiteral("Toggle Sidebar")}));
    QTest::keyClick(window.commandPalette()->field(), Qt::Key_Escape);
    QVERIFY(window.commandPalette() == nullptr);
    window.openCommandPalette();
    window.openCommandPalette();
    QVERIFY(window.commandPalette() == nullptr);

    // A key bound in the settings opens it.
    QVERIFY(window.settingsStore().save(QStringLiteral("[keybindings]\ncommand-palette = \"ctrl+shift+p\"\n")));
    QTRY_COMPARE_WITH_TIMEOUT(matute::client::shortcutText(matute::client::Action::CommandPalette), QStringLiteral("Ctrl+Shift+P"), 5000);
    QTest::keyClick(view, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    QVERIFY(window.commandPalette() != nullptr);
    QTest::keyClick(window.commandPalette()->field(), Qt::Key_Escape);
    QVERIFY(window.settingsStore().save(QString()));
    QTRY_VERIFY_WITH_TIMEOUT(matute::client::shortcutText(matute::client::Action::CommandPalette).isEmpty(), 5000);

    // The sidebar's visibility is remembered: put it back for the next test.
    window.runAction(matute::client::Action::ToggleSidebar);
    QVERIFY(window.sidebar().isVisible());
}

// A middle drag over a pane runs the action or custom shortcut its gesture
// is bound to; a still middle click or a turn runs nothing.
void TestDaemonClient::middleGestures()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QVERIFY(window.sidebar().isVisible());

    const QString bindings = QStringLiteral(
        "[keybindings]\n"
        "toggle-sidebar = \"middle up\"\n"
        "custom = [ { keys = \"middle left-right\", run = \"echo gesture-ran\" } ]\n"
    );

    QVERIFY(window.settingsStore().save(bindings));

    // Presses, moves through `path` and releases the middle button.
    const auto drag = [view](QPointF from, std::initializer_list<QPointF> path) {
        const auto send = [view](QEvent::Type type, QPointF at, Qt::MouseButtons held) {
            const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::MiddleButton;
            QMouseEvent event(type, at, view->mapToGlobal(at), button, held, Qt::NoModifier);
            QCoreApplication::sendEvent(view, &event);
        };

        send(QEvent::MouseButtonPress, from, Qt::MiddleButton);
        QPointF last = from;

        for (const QPointF point : path) {
            send(QEvent::MouseMove, point, Qt::MiddleButton);
            last = point;
        }

        send(QEvent::MouseButtonRelease, last, Qt::NoButton);
    };

    const QPointF middle = QRectF(view->rect()).center();

    // Up runs the action.
    drag(middle, {middle + QPointF(0, -30), middle + QPointF(2, -80)});
    QTRY_VERIFY_WITH_TIMEOUT(!window.sidebar().isVisible(), 5000);

    // Left and back right runs the shortcut (before any still click, whose
    // paste would land in its command line).
    drag(middle, {middle + QPointF(-60, 0), middle + QPointF(10, 0)});
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).count(QStringLiteral("gesture-ran")) >= 2, 10000);

    // A still click and a turn run nothing.
    drag(middle, {middle + QPointF(3, -2)});
    drag(middle, {middle + QPointF(0, -60), middle + QPointF(-60, -60)});
    QVERIFY(!window.sidebar().isVisible());
    window.runAction(matute::client::Action::ToggleSidebar);

    QVERIFY(window.settingsStore().save(QString()));
    QTRY_VERIFY_WITH_TIMEOUT(!matute::client::hasGestureBindings(), 5000);
    shutdownDaemon(window.daemon());
}

void TestDaemonClient::combosRunInOrder()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* first = waitForFocusedView(window);
    QVERIFY(first != nullptr);
    const auto& layout = window.currentLayout();
    const matute::protocol::PaneId firstPane = window.terminalArea().focusedPane();

    const QString settings = QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"C\", combo = \"new-subtab => run echo combo-in-subtab\" },\n"
        "    { icon = \"S\", run = \"ls\", middle = { combo = \"split-right => wait 50ms => type echo combo-waits => focus-left\" } },\n"
        "]\n"
        "\n"
        "[keybindings]\n"
        "custom = [\n"
        "    { keys = \"f9\", combo = \"new-tab => run echo combo-by-key\" },\n"
        "]\n"
    );

    QVERIFY(window.settingsStore().save(settings));
    const auto& buttons = window.titleBar().actions().buttons();
    QCOMPARE(buttons.size(), std::size_t{2});
    QCOMPARE(buttons.front()->accessibleName(), QStringLiteral("new-subtab => run echo combo-in-subtab"));

    // The command is typed into the subtab the step before it opened, not
    // into the pane the click found focused.
    QTest::mouseClick(buttons.front(), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    QCOMPARE(layout.tabs.at(1).parent, layout.tabs.at(0).id);
    auto* subtab = waitForFocusedView(window);
    QVERIFY(subtab != nullptr && subtab != first);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*subtab).count(QStringLiteral("combo-in-subtab")) >= 2, 10000);
    QVERIFY(!screenText(*first).contains(QStringLiteral("combo-in-subtab")));

    // A middle click's combo: the split's new pane gets the text (left at
    // its prompt), then the focus goes back to the pane on its left.
    const matute::protocol::PaneId subtabPane = window.terminalArea().focusedPane();
    QVERIFY(subtabPane != firstPane);
    QTest::mouseClick(buttons.back(), Qt::MiddleButton);

    // Focus back on the left pane, with the new one on its right.
    QTRY_VERIFY_WITH_TIMEOUT(
        window.terminalArea().focusedPane() == subtabPane && window.terminalArea().neighbor(matute::client::TerminalArea::Direction::Right).has_value(),
        10000
    );

    const matute::protocol::PaneId rightPane = window.terminalArea().neighbor(matute::client::TerminalArea::Direction::Right).value_or(0);
    auto* right = window.terminalArea().viewFor(rightPane);
    QVERIFY(right != nullptr);
    QTRY_COMPARE_WITH_TIMEOUT(screenText(*right).count(QStringLiteral("combo-waits")), 1, 10000);
    QVERIFY(!screenText(*subtab).contains(QStringLiteral("combo-waits")));

    // A custom shortcut's combo, from the palette's row.
    window.openCommandPalette();
    QVERIFY(window.commandPalette() != nullptr);
    QVERIFY(window.commandPalette()->shownLabels().contains(QStringLiteral("Combo: new-subtab => run echo combo-in-subtab")));
    QVERIFY(window.commandPalette()->shownLabels().contains(QStringLiteral("Combo: new-tab => run echo combo-by-key")));
    QTest::keyClick(window.commandPalette()->field(), Qt::Key_Escape);
    window.runCustomShortcut(0);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{3}, 10000);
    auto* keyed = waitForFocusedView(window);
    QVERIFY(keyed != nullptr && keyed != subtab);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*keyed).count(QStringLiteral("combo-by-key")) >= 2, 10000);
}

void TestDaemonClient::customButtonsRunCommands()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    auto* view = waitForFocusedView(window);
    QVERIFY(view != nullptr);
    QVERIFY(window.sidebar().isVisible());

    // Without the setting: Go Back, New Tab, Command Palette and the splits.
    QCOMPARE(window.titleBar().actions().buttons().size(), std::size_t{5});
    QCOMPARE(window.titleBar().actions().buttons().front()->accessibleName(), QStringLiteral("Go Back"));
    QCOMPARE(window.titleBar().actions().buttons().back()->accessibleName(), QStringLiteral("Split Right"));
    QVERIFY(window.titleBar().actions().newTabButton() != nullptr);

    // interface.buttons replaces them, in both sets, with what each runs as
    // its tooltip.
    const QString buttons = QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"md-rocket\", action = \"toggle-sidebar\", middle = { run = \"echo custom-middle-ran\" } },\n"
        "    { icon = \"T\", run = \"echo custom-button-ran\" },\n"
        "    { icon = \"W\", run = \"echo custom-button-waits\", enter = false },\n"
        "]\n"
    );

    QVERIFY(window.settingsStore().save(buttons));
    const auto& custom = window.titleBar().actions().buttons();
    QCOMPARE(custom.size(), std::size_t{3});
    QVERIFY(window.titleBar().actions().newTabButton() == nullptr);
    QCOMPARE(window.sidebar().actions().buttons().size(), std::size_t{3});
    QCOMPARE(custom.at(0)->accessibleName(), QStringLiteral("Toggle Sidebar"));
    QCOMPARE(custom.at(1)->accessibleName(), QStringLiteral("echo custom-button-ran"));
    QCOMPARE(custom.at(1)->glyph(), QStringLiteral("T"));
    QVERIFY(window.titleBar().actions().geometry().right() < window.titleBar().minimizeButton().geometry().left());

    // An action button runs its action.
    QTest::mouseClick(custom.at(0), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(!window.sidebar().isVisible(), 5000);
    window.runAction(matute::client::Action::ToggleSidebar);
    QVERIFY(window.sidebar().isVisible());

    // Its middle click runs its middle command; a button without one ignores it.
    QVERIFY(custom.at(0)->toolTip().contains(QStringLiteral("Middle-click: echo custom-middle-ran")));
    QTest::mouseClick(custom.at(0), Qt::MiddleButton);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).count(QStringLiteral("custom-middle-ran")) >= 2, 10000);
    QTest::mouseClick(custom.at(1), Qt::MiddleButton);
    QVERIFY(window.sidebar().isVisible());

    // A run button types its command into the focused pane and presses Enter.
    QTest::mouseClick(window.titleBar().actions().buttons().at(1), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).count(QStringLiteral("custom-button-ran")) >= 2, 10000);

    // With enter = false the command is typed and left at the prompt, until
    // Enter is pressed.
    QTest::mouseClick(window.titleBar().actions().buttons().at(2), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(screenText(*view).count(QStringLiteral("custom-button-waits")), 1, 10000);
    QTest::qWait(300);
    QCOMPARE(screenText(*view).count(QStringLiteral("custom-button-waits")), 1);
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(screenText(*view).count(QStringLiteral("custom-button-waits")), 2, 10000);

    // The palette lists the shell command too, and "Buttons…" opens the editor.
    window.openCommandPalette();
    QVERIFY(window.commandPalette() != nullptr);
    QVERIFY(window.commandPalette()->shownLabels().contains(QStringLiteral("Run: echo custom-button-ran")));
    QTest::keyClicks(window.commandPalette()->field(), QStringLiteral("buttons"));
    QTest::keyClick(window.commandPalette()->field(), Qt::Key_Return);
    QVERIFY(window.buttonsWindow() != nullptr);
    QCOMPARE(window.buttonsWindow()->buttons().size(), std::size_t{3});
    window.buttonsWindow()->close();

    // An empty list shows none; without the setting the default ones are back.
    QVERIFY(window.settingsStore().save(QStringLiteral("interface.buttons = []\n")));
    QVERIFY(window.titleBar().actions().buttons().empty());
    QVERIFY(window.settingsStore().save(QString()));
    QCOMPARE(window.titleBar().actions().buttons().size(), std::size_t{5});
}

void TestDaemonClient::mainMenuAboutAndQuitAll()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    QVERIFY(waitForFocusedView(window) != nullptr);
    const auto& layout = window.currentLayout();
    QCOMPARE(layout.tabs.size(), std::size_t{1});

    window.openMainMenu(false);
    matute::client::PopupMenu& menu = window.mainMenu();
    QTRY_VERIFY_WITH_TIMEOUT(menu.isVisible(), 5000);
    QTest::keyClick(&menu, Qt::Key_Down);
    QTest::keyClick(&menu, Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(!menu.isVisible(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);

    // The offscreen platform leaves the closed popup as the active window (a
    // compositor gives activation back to the main window).
    window.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);

    window.showAbout();
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay()->button(QStringLiteral("Close"))->hasFocus(), 5000);
    QTest::keyClick(window.overlay()->button(QStringLiteral("Close")), Qt::Key_Return);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);

    // Opening the Keyboard Shortcuts card; Escape closes it.
    window.runAction(matute::client::Action::Shortcuts);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QCOMPARE(window.overlay()->title(), QStringLiteral("Keyboard Shortcuts"));
    QTest::keyClick(window.overlay(), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);

    // Right-click pane context menu opens and closes cleanly on Escape.
    auto* focused = waitForFocusedView(window);
    QVERIFY(focused != nullptr);
    window.openPaneContextMenu(focused->pane(), focused->mapToGlobal(focused->rect().center()), false);
    QTRY_VERIFY_WITH_TIMEOUT(window.paneMenu().isVisible(), 5000);
    QTest::keyClick(&window.paneMenu(), Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(!window.paneMenu().isVisible(), 5000);
    window.activateWindow();
    QTRY_VERIFY_WITH_TIMEOUT(window.isActiveWindow(), 5000);

    window.confirmQuitAll();
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Kill All Sessions")), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(!window.isVisible(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(m_socket), 10000);
    QTest::qWait(DaemonClient::kRetryMs * 2);
    QVERIFY(!QFile::exists(m_socket));
}

// The daemon goes away: the window keeps its terminals behind a
// "Daemon disconnected" card and reattaches by itself (a new daemon). A
// second window takes over: "Open in another window" with Reattach Here.
void TestDaemonClient::disconnectedAndTakenOverCards()
{
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    const QPointer<matute::client::TerminalView> oldView = waitForFocusedView(window);
    QVERIFY(!oldView.isNull());

    window.daemon().request(QStringLiteral("daemon.shutdown"), {});
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr && window.overlay()->button(QStringLiteral("Reconnect")) != nullptr, 10000);
    QVERIFY(window.overlay()->findChild<QLabel*>()->text().contains(QStringLiteral("disconnected")));

    // Retrying starts a new daemon; once attached the card goes away.
    QTRY_COMPARE_WITH_TIMEOUT(window.daemon().state(), DaemonClient::State::Attached, 15000);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);

    // The new daemon's ids start over, so its first pane has the old one's
    // id: it still gets a view of its own, not the old pane's (and its
    // cached scrollback).
    QTRY_VERIFY_WITH_TIMEOUT(oldView.isNull(), 5000);
    const QPointer<matute::client::TerminalView> view = waitForFocusedView(window);
    QVERIFY(!view.isNull());

    DaemonClient other;
    other.start();
    QTRY_COMPARE_WITH_TIMEOUT(other.state(), DaemonClient::State::Attached, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr && window.overlay()->button(QStringLiteral("Reattach Here")) != nullptr, 10000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Reattach Here")), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(window.daemon().state(), DaemonClient::State::Attached, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(other.state(), DaemonClient::State::TakenOver, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() == nullptr, 5000);

    // Taken back from the same daemon: the same views.
    QVERIFY(!view.isNull());
    QCOMPARE(waitForFocusedView(window), view.data());
    shutdownDaemon(window.daemon());
}

// A daemon that takes the connection but never answers hello (stopped,
// stuck): after kAttachTimeoutMs the window counts it as lost and shows
// the card that says so, with Reconnect, instead of "Connecting…" forever.
void TestDaemonClient::silentDaemonTimesOut()
{
    FakeDaemon fake(FakeMode::Silent);
    QVERIFY(fake.isListening());
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));
    QTRY_COMPARE_WITH_TIMEOUT(window.daemon().state(), DaemonClient::State::Attaching, 5000);
    QVERIFY(window.overlay() == nullptr);

    const auto reconnect = [&window] {
        return window.overlay() != nullptr ? window.overlay()->button(QStringLiteral("Reconnect")) : nullptr;
    };

    QTRY_VERIFY_WITH_TIMEOUT(reconnect() != nullptr, DaemonClient::kAttachTimeoutMs + 5000);
    QVERIFY(window.overlay()->findChildren<QLabel*>().at(1)->text().contains(QStringLiteral("did not answer")));

    // The disconnect the abort caused keeps the reason.
    QVERIFY(window.daemon().detail().contains(QStringLiteral("did not answer")));
}

// Input for a daemon that doesn't read it (here: nothing runs the event loop
// while it is sent) stops queueing at kMaxQueuedInput instead of growing the
// socket's buffer without end.
void TestDaemonClient::inputQueueIsBounded()
{
    FakeDaemon fake(FakeMode::Attach);
    QVERIFY(fake.isListening());
    DaemonClient client;
    client.start();
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), DaemonClient::State::Attached, 5000);

    constexpr qint64 kChunk = qint64{1024} * 1024;
    const QString text(kChunk, QLatin1Char('x'));
    const QJsonObject paste{{QStringLiteral("pane"), 999}, {QStringLiteral("text"), text}, {QStringLiteral("bracketed"), true}};

    for (qint64 sent = 0; sent < 2 * DaemonClient::kMaxQueuedInput; sent += kChunk) {
        client.notify(QStringLiteral("pane.input.paste"), paste);
    }

    QVERIFY(client.queuedBytes() > DaemonClient::kMaxQueuedInput / 2);
    QVERIFY(client.queuedBytes() <= DaemonClient::kMaxQueuedInput + (2 * kChunk));
}

// Closing a tab that has subtabs asks the daemon about every tab of the
// group first. With no daemon those requests fail at once: nothing may
// happen (no card, no close), and above all no endless asking again (it
// recursed until the stack overflowed).
void TestDaemonClient::closingAGroupWithoutTheDaemon()
{
    matute::protocol::TabLayout parent;
    parent.id = 1;
    parent.name = QStringLiteral("parent");
    parent.focusedPane = 1;
    parent.root.pane = 1;
    matute::protocol::TabLayout subtab;
    subtab.id = 2;
    subtab.name = QStringLiteral("subtab");
    subtab.focusedPane = 2;
    subtab.root.pane = 2;
    subtab.parent = parent.id;
    matute::protocol::Layout layout;
    layout.tabs = {parent, subtab};
    layout.activeTab = parent.id;

    matute::client::MainWindow window;
    window.resize(900, 500);
    window.show();
    window.preview(layout, {});
    QCOMPARE(window.daemon().state(), DaemonClient::State::Disconnected);

    Q_EMIT window.tabList().closeRequested(parent.id);
    window.runAction(matute::client::Action::CloseTab);
    window.runAction(matute::client::Action::ClosePane);
    QTest::qWait(100);
    QVERIFY(window.overlay() == nullptr);
    QCOMPARE(window.currentLayout().tabs.size(), std::size_t{2});
}

// An incompatible daemon: the card names both versions; Restart Daemon…
// asks first (Cancel brings the card back); a failed restart (the fake
// daemon is this test process, not matuted) is reported, then the card is back.
void TestDaemonClient::incompatibleCard()
{
    FakeDaemon fake(FakeMode::RefuseHello);
    QVERIFY(fake.isListening());
    matute::client::MainWindow window;
    startWindow(window, QSize(900, 500));

    const auto restartButton = [&window] {
        return window.overlay() != nullptr ? window.overlay()->button(QStringLiteral("Restart Daemon…")) : nullptr;
    };

    QTRY_VERIFY_WITH_TIMEOUT(restartButton() != nullptr, 10000);
    QVERIFY(window.overlay()->findChildren<QLabel*>().at(1)->text().contains(QStringLiteral("protocol 1")));
    QTest::mouseClick(restartButton(), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr && window.overlay()->button(QStringLiteral("Restart Daemon")) != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Cancel")), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(restartButton() != nullptr, 5000);

    QTest::mouseClick(restartButton(), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr && window.overlay()->button(QStringLiteral("Restart Daemon")) != nullptr, 5000);
    QTest::mouseClick(window.overlay()->button(QStringLiteral("Restart Daemon")), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(window.overlay() != nullptr && window.overlay()->button(QStringLiteral("OK")) != nullptr, 5000);
    QVERIFY(window.overlay()->findChildren<QLabel*>().at(1)->text().contains(QStringLiteral("not matuted")));
    QTest::mouseClick(window.overlay()->button(QStringLiteral("OK")), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(restartButton() != nullptr, 5000);
    QCOMPARE(window.daemon().state(), DaemonClient::State::Incompatible);
}

// Opt-in: MATUTE_TEST_OLD_DAEMON=<a matuted from an older protocol> (e.g.
// built from main before a protocol bump). The client must report it as
// incompatible, find its pid and replace it with this build's daemon.
void TestDaemonClient::restartsARealOldDaemon()
{
    const QString old = qEnvironmentVariable("MATUTE_TEST_OLD_DAEMON");

    if (old.isEmpty()) {
        QSKIP("set MATUTE_TEST_OLD_DAEMON to an older matuted to run this");
    }

    const QByteArray savedRuntime = qgetenv("MATUTE_RUNTIME_DIR");
    QTemporaryDir runtime;
    QVERIFY(runtime.isValid());
    QVERIFY(::chmod(runtime.path().toLocal8Bit().constData(), 0700) == 0);
    qputenv("MATUTE_RUNTIME_DIR", runtime.path().toLocal8Bit());
    QCOMPARE(QProcess::execute(old, {QStringLiteral("--detach")}), 0);

    DaemonClient client;
    client.start();
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), DaemonClient::State::Incompatible, 10000);
    qInfo() << "old daemon:" << client.detail();
    const pid_t oldPid = client.daemonPid();
    QVERIFY(oldPid > 0);
    QVERIFY(client.restartDaemon());
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), DaemonClient::State::Attached, 15000);
    QVERIFY(client.daemonPid() != oldPid);
    QVERIFY(::kill(oldPid, 0) != 0);
    client.request(QStringLiteral("daemon.shutdown"), {});
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(runtime.filePath(QStringLiteral("matuted.sock"))), 10000);
    qputenv("MATUTE_RUNTIME_DIR", savedRuntime);
}

namespace {

// Checks that a pane in a tab never shown in this window keeps the daemon's
// grid: its view still has the minimum size, so neither the attach nor a
// settings change may send that as the pane's grid. Hidden panes aren't
// streamed, so the view's model can't show the daemon's grid; check what the
// view sent instead. Shown, it sends its real grid, `cols` wide. Leaves the
// first tab active. Callers check QTest::currentTestFailed() afterwards.
void verifyHiddenTabKeepsGrid(matute::client::MainWindow& window, matute::protocol::PaneId hidden, std::uint16_t cols)
{
    const auto& area = window.terminalArea();
    QVERIFY(!area.viewFor(hidden)->isVisible());
    window.terminalArea().applySettings();
    QTest::qWait(500);
    QVERIFY(area.viewFor(hidden)->sentGrid().isEmpty());
    window.runAction(matute::client::Action::PreviousTab);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(hidden)->isVisible(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(area.viewFor(hidden)->model().cols(), cols, 10000);
    QCOMPARE(area.viewFor(hidden)->sentGrid().width(), int{cols});
}

} // namespace

// Closing the window detaches: the daemon and every shell keep running. A
// new window rebuilds the same tabs, names, split tree, ratios, active tab
// and focused pane, and the panes still show what they printed before.
void TestDaemonClient::reattachRestoresEverything()
{
    using matute::client::Action;
    using matute::protocol::PaneId;

    matute::protocol::Layout before;
    PaneId marked = 0;
    PaneId hidden = 0;
    std::uint16_t hiddenCols = 0;

    {
        auto window = std::make_unique<matute::client::MainWindow>();
        window->resize(1000, 600);
        window->show();
        window->start();
        QVERIFY(waitForFocusedView(*window) != nullptr);
        const auto& layout = window->currentLayout();
        const auto& area = window->terminalArea();
        const auto firstTab = layout.tabs.front().id;
        hidden = layout.tabs.front().root.pane;

        // The grid this window gives the pane, not the daemon's default it
        // starts with: wait for the view's own size to come back.
        const matute::client::TerminalView* first = area.viewFor(hidden);
        QTRY_VERIFY_WITH_TIMEOUT(!first->sentGrid().isEmpty() && int{first->model().cols()} == first->sentGrid().width(), 10000);
        hiddenCols = first->model().cols();

        // Tab 2: three panes (right, then down), custom ratios; a marker in one.
        window->runAction(Action::NewTab);
        QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
        window->runAction(Action::SplitRight);
        QTRY_VERIFY_WITH_TIMEOUT(!layout.tabs.back().root.isLeaf(), 10000);
        window->runAction(Action::SplitDown);
        QTRY_COMPARE_WITH_TIMEOUT(matute::protocol::panesInOrder(layout.tabs.back().root).size(), std::size_t{3}, 10000);
        matute::client::TerminalView* view = waitForFocusedView(*window);
        QVERIFY(view != nullptr);
        marked = view->pane();
        QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("client test ready")), 10000);
        QTest::keyClicks(view, QStringLiteral("before-detach"));
        QTest::keyClick(view, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(screenText(*view).contains(QStringLiteral("got:before-detach")), 10000);
        const auto rootId = layout.tabs.back().root.id;
        area.splitterFor(rootId)->setRatios({0.35, 0.65});
        Q_EMIT area.splitterFor(rootId)->dragFinished();
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(layout.tabs.back().root.ratios.at(0) - 0.35) < 1e-6, 5000);

        // Focus the left pane, name the first tab, and leave tab 2 active.
        window->runAction(Action::FocusLeft);
        QTRY_COMPARE_WITH_TIMEOUT(area.focusedPane(), layout.tabs.back().root.children.at(0).pane, 5000);
        Q_EMIT window->tabList().renameRequested(firstTab, QStringLiteral("kept name"));
        QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.front().name, QStringLiteral("kept name"), 5000);
        before = layout;
        window->close();
    }

    // Detached: the daemon still runs and still has every pane.
    QVERIFY(QFile::exists(m_socket));
    QTest::qWait(300);

    matute::client::MainWindow window;
    window.resize(1000, 600);
    window.show();

    // Offscreen, a new window isn't activated on its own (a compositor would).
    window.activateWindow();

    window.start();

    QTRY_COMPARE_WITH_TIMEOUT(window.daemon().state(), DaemonClient::State::Attached, 15000);
    QTRY_COMPARE_WITH_TIMEOUT(window.currentLayout(), before, 5000);
    const auto& area = window.terminalArea();
    const auto& active = window.currentLayout().tabs.back();

    // Same widget tree: the split ratios, every pane of the active tab
    // visible, the focused pane focused and undimmed.
    QVERIFY(waitForFocusedView(window) != nullptr);
    QCOMPARE(area.focusedPane(), active.root.children.at(0).pane);
    QVERIFY(std::abs(area.splitterFor(active.root.id)->ratios().at(0) - 0.35) < 1e-6);
    QTRY_VERIFY_WITH_TIMEOUT(area.viewFor(area.focusedPane())->hasFocus(), 5000);
    QVERIFY(!area.viewFor(area.focusedPane())->dimmed());

    for (const PaneId pane : matute::protocol::panesInOrder(active.root)) {
        QVERIFY(area.viewFor(pane) != nullptr);
        QVERIFY(area.viewFor(pane)->isVisible());
    }

    const matute::client::TerminalView* left = area.viewFor(active.root.children.at(0).pane);
    QTRY_VERIFY_WITH_TIMEOUT(std::abs((left->width() / static_cast<double>(area.splitterFor(active.root.id)->width())) - 0.35) < 0.02, 5000);

    // The shell kept running while detached: its output is still there.
    QTRY_VERIFY_WITH_TIMEOUT(screenText(*area.viewFor(marked)).contains(QStringLiteral("got:before-detach")), 10000);

    // The first tab was never shown in this window.
    verifyHiddenTabKeepsGrid(window, hidden, hiddenCols);

    if (QTest::currentTestFailed()) {
        return;
    }

    shutdownDaemon(window.daemon());
}
