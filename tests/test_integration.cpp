// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Starts a real matuted (foreground) in a temporary runtime directory with a
// scripted shell, and drives it through matutectl.

#include <QDeadlineTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <sys/stat.h>

class TestIntegration : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void startsWithoutTabs();
    void newTabRunsShell();
    void sendTextReachesShell();
    void notifyUpdatesState();
    void notifyOutsideMatuteIsSilent();
    void shellExitClosesTab();
    void secondDaemonExitsQuietly();
    void shutdownStopsDaemon();

private:
    struct Result {
        int exitCode = -1;
        QString out;
        QString err;
    };

    Result ctl(const QStringList& args, const QProcessEnvironment& extra = {});
    QJsonObject listJson();

    // Polls `dump` until it contains needle or the timeout expires.
    bool waitForDump(qint64 pane, const QString& needle, int timeoutMs = 10000);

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
    const QString shell = m_dir.filePath(QStringLiteral("shell.sh"));
    QFile script(shell);
    QVERIFY(script.open(QIODevice::WriteOnly));

    script.write(
        "#!/bin/sh\n"
        "echo \"ready pane=$MATUTE_PANE_ID term=$TERM program=$TERM_PROGRAM\"\n"
        "while IFS= read -r line; do\n"
        "  if [ \"$line\" = exit ]; then exit 0; fi\n"
        "  echo \"got:$line\"\n"
        "done\n"
    );

    script.close();
    QVERIFY(script.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));

    m_env = QProcessEnvironment::systemEnvironment();
    m_env.insert(QStringLiteral("MATUTE_RUNTIME_DIR"), runtime);
    m_env.insert(QStringLiteral("MATUTE_SHELL"), shell);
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

TestIntegration::Result TestIntegration::ctl(const QStringList& args, const QProcessEnvironment& extra)
{
    QProcess process;
    QProcessEnvironment env = m_env;

    for (const QString& key : extra.keys()) {
        env.insert(key, extra.value(key));
    }

    process.setProcessEnvironment(env);
    process.start(QStringLiteral(MATUTECTL_PATH), args);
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
    QCOMPARE(agent.value(QLatin1String("hooked")).toBool(), true);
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

void TestIntegration::shellExitClosesTab()
{
    QCOMPARE(ctl({QStringLiteral("new-tab")}).exitCode, 0);
    QCOMPARE(listJson().value(QLatin1String("panes")).toArray().size(), 2);
    QCOMPARE(ctl({QStringLiteral("send-text"), QStringLiteral("3"), QStringLiteral("exit\\n")}).exitCode, 0);
    QDeadlineTimer deadline(10000);

    while (listJson().value(QLatin1String("panes")).toArray().size() != 1 && !deadline.hasExpired()) {
        QThread::msleep(50);
    }

    const QJsonObject list = listJson();
    QCOMPARE(list.value(QLatin1String("panes")).toArray().size(), 1);
    QCOMPARE(list.value(QLatin1String("layout")).toObject().value(QLatin1String("tabs")).toArray().size(), 1);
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
