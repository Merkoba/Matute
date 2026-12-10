// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// The GUI against a real matuted: DaemonClient autostart, attach, first
// screen update, requests, reconnecting after the daemon goes away, and
// typing into a MainWindow (keys and IME commits) until the shell echoes it.

#include "client/daemon_client.h"
#include "client/main_window.h"
#include "client/tab_list.h"
#include "client/terminal_view.h"
#include "protocol/frame.h"
#include "protocol/rpc.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QWheelEvent>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>
#include <unistd.h>

using matute::client::DaemonClient;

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
    void tabsFromTheSidebar();

private:
    // The view's visible text, one line per row.
    static QString screenText(const matute::client::TerminalView& view);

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
    script.write("#!/bin/sh\necho \"client test ready\"\nwhile IFS= read -r line; do echo \"got:$line\"; done\n");
    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    // The client finds the socket and the daemon binary through these; the
    // daemon it starts inherits them.
    qputenv("MATUTE_RUNTIME_DIR", runtime.toLocal8Bit());
    qputenv("MATUTE_DAEMON", MATUTED_PATH);
    qputenv("MATUTE_SHELL", shell.toLocal8Bit());
    qunsetenv("MATUTE_SOCKET");
    qunsetenv("MATUTE_LOG_FILE");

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
    const QByteArray savedRuntime = qgetenv("MATUTE_RUNTIME_DIR");
    QTemporaryDir runtime;
    QVERIFY(runtime.isValid());
    qputenv("MATUTE_RUNTIME_DIR", runtime.path().toLocal8Bit());
    QLocalServer server;
    QVERIFY(server.listen(runtime.filePath(QStringLiteral("matuted.sock"))));
    matute::protocol::FrameDecoder decoder;
    QLocalSocket* peer = nullptr;

    connect(&server, &QLocalServer::newConnection, this, [&] {
        peer = server.nextPendingConnection();

        connect(peer, &QLocalSocket::readyRead, this, [&] {
            decoder.feed(peer->readAll());

            for (auto frame = decoder.next(); frame && *frame; frame = decoder.next()) {
                auto message = matute::protocol::parseMessage((*frame)->payload);
                QVERIFY(message);
                const auto& request = std::get<matute::protocol::Request>(*message);
                QByteArray reply;

                if (request.method == QLatin1String("hello") && refuseHello) {
                    reply = matute::protocol::encodeError(
                        request.id,
                        matute::protocol::RpcError::make(
                            matute::protocol::ErrorCode::VersionMismatch,
                            QStringLiteral("protocol version mismatch"),
                            QJsonObject{{QStringLiteral("protocol_version"), 1}, {QStringLiteral("daemon_version"), QStringLiteral("0.0.9")}}
                        )
                    );
                } else if (request.method == QLatin1String("hello")) {
                    reply = matute::protocol::encodeResult(request.id, QJsonObject{});
                } else {
                    reply = matute::protocol::encodeError(
                        request.id,
                        matute::protocol::RpcError::make(matute::protocol::ErrorCode::MethodNotFound, QStringLiteral("unknown method"))
                    );
                }

                peer->write(*matute::protocol::encodeFrame(matute::protocol::FrameKind::Json, reply));
            }
        });
    });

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
    qputenv("MATUTE_RUNTIME_DIR", savedRuntime);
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
    auto* view = window.findChild<matute::client::TerminalView*>();
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible() && view->model().ready(), 15000);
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

    // A second client takes over (the window stops retrying) and shuts down.
    DaemonClient other;
    QSignalSpy attached(&other, &DaemonClient::attached);
    other.start();
    QVERIFY(attached.wait(10000));
    shutdownDaemon(other);
}

void TestDaemonClient::scrollbackSelectionAndClipboard()
{
    matute::client::MainWindow window;
    window.resize(700, 300);
    window.show();
    window.start();
    auto* view = window.findChild<matute::client::TerminalView*>();
    QVERIFY(view != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(view->isVisible() && screenText(*view).contains(QStringLiteral("client test ready")), 15000);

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

    // Typing returns to the live output.
    QTest::keyClick(view, Qt::Key_A);
    QVERIFY(model.following());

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
void TestDaemonClient::tabsFromTheSidebar()
{
    using matute::client::Action;
    using matute::protocol::TabId;

    matute::client::MainWindow window;
    window.resize(900, 500);
    window.show();
    window.start();
    const auto& layout = window.currentLayout();
    QTRY_VERIFY_WITH_TIMEOUT(window.daemon().state() == DaemonClient::State::Attached && layout.tabs.size() == 1, 15000);
    const TabId first = layout.tabs.front().id;

    // New tabs go to the end and become active (action and key binding).
    window.runAction(Action::NewTab);
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 10000);
    auto* view = window.findChild<matute::client::TerminalView*>();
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

    // A click on its row activates it; a click on its "x" closes it.
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.rowRect(layout.tabs.front().id).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.activeTab, layout.tabs.front().id, 5000);
    QTest::mouseMove(&tabs, tabs.rowRect(first).center());
    QTest::mouseClick(&tabs, Qt::LeftButton, {}, tabs.closeButtonRect(first).center());
    QTRY_COMPARE_WITH_TIMEOUT(layout.tabs.size(), std::size_t{2}, 5000);
    QVERIFY(std::ranges::find(layout.tabs, first, &matute::protocol::TabLayout::id) == layout.tabs.end());
    shutdownDaemon(window.daemon());
}
