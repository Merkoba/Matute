// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// The GUI against a real matuted: DaemonClient autostart, attach, first
// screen update, requests, reconnecting after the daemon goes away, and
// typing into a MainWindow (keys and IME commits) until the shell echoes it.

#include "client/daemon_client.h"
#include "client/main_window.h"
#include "client/terminal_view.h"

#include <QDir>
#include <QFile>
#include <QInputMethodEvent>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>

using matute::client::DaemonClient;

class TestDaemonClient : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void autostartsAndAttaches();
    void reconnectsAfterShutdown();
    void typingReachesShell();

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

QTEST_MAIN(TestDaemonClient)
#include "test_daemon_client.moc"
