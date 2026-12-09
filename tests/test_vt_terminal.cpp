// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/pane.h"
#include "daemon/vt_terminal.h"

#include <QTest>

using namespace matute::daemon;

class TestVtTerminal : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void writesText();
    void viewportVersusScrollback();
    void titleCallback();
    void pwdCallback();
    void bellAndNotification();
    void replyToDeviceStatusReport();
    void focusOnlyWhenEnabled();
    void programStatus();
    void resize();
    void osc7Decoding();
};

void TestVtTerminal::writesText()
{
    auto vt = VtTerminal::create(40, 5, {});
    QVERIFY(vt.has_value());
    (*vt)->write("hello \x1b[1;31mworld\x1b[0m\r\nsecond line");
    QCOMPARE((*vt)->plainText(false), QStringLiteral("hello world\nsecond line"));
}

void TestVtTerminal::viewportVersusScrollback()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());

    for (int i = 1; i <= 10; ++i) {
        (*vt)->write(QByteArray("line ") + QByteArray::number(i) + "\r\n");
    }

    const QString viewport = (*vt)->plainText(false);
    QVERIFY(!viewport.contains(QStringLiteral("line 1\n")));
    QVERIFY(viewport.contains(QStringLiteral("line 10")));
    const QString all = (*vt)->plainText(true);
    QVERIFY(all.startsWith(QStringLiteral("line 1\n")));
    QVERIFY(all.contains(QStringLiteral("line 10")));
}

void TestVtTerminal::titleCallback()
{
    int calls = 0;
    VtCallbacks callbacks;

    callbacks.titleChanged = [&calls] {
        ++calls;
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("\x1b]2;my title\x07");
    QCOMPARE(calls, 1);
    QCOMPARE((*vt)->title(), QStringLiteral("my title"));
}

void TestVtTerminal::pwdCallback()
{
    int calls = 0;
    VtCallbacks callbacks;

    callbacks.pwdChanged = [&calls] {
        ++calls;
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("\x1b]7;file://localhost/tmp/some%20dir\x1b\\");
    QCOMPARE(calls, 1);
    QCOMPARE(decodeOsc7Path((*vt)->rawPwd()), QStringLiteral("/tmp/some dir"));
}

void TestVtTerminal::bellAndNotification()
{
    int bells = 0;
    QString title;
    QString body;
    VtCallbacks callbacks;

    callbacks.bell = [&bells] {
        ++bells;
    };

    callbacks.desktopNotification = [&](const QString& t, const QString& b) {
        title = t;
        body = b;
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("\x07");
    (*vt)->write("\x1b]777;notify;Build;finished ok\x07");
    QCOMPARE(bells, 1);
    QCOMPARE(title, QStringLiteral("Build"));
    QCOMPARE(body, QStringLiteral("finished ok"));
}

void TestVtTerminal::replyToDeviceStatusReport()
{
    QByteArray replies;
    VtCallbacks callbacks;

    callbacks.writeToPty = [&replies](QByteArrayView bytes) {
        replies.append(bytes);
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("ab\x1b[6n");

    // Cursor position report: row 1, column 3.
    QCOMPARE(replies, QByteArray("\x1b[1;3R"));
}

void TestVtTerminal::focusOnlyWhenEnabled()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());
    QVERIFY((*vt)->encodeFocus(true).isEmpty());
    (*vt)->write("\x1b[?1004h");
    QCOMPARE((*vt)->encodeFocus(true), QByteArray("\x1b[I"));
    QCOMPARE((*vt)->encodeFocus(false), QByteArray("\x1b[O"));
}

void TestVtTerminal::programStatus()
{
    std::optional<ProgramStatusReport> received;
    VtCallbacks callbacks;

    callbacks.programStatus = [&received](const ProgramStatusReport& report) {
        received = report;
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());

    // msg is base64 for "Apply?".
    (*vt)->write("\x1b]7501;state=blocked:kind=permission:app=claude-code:msg=QXBwbHk/\x1b\\");
    QVERIFY(received.has_value());
    QCOMPARE(received->state, ProgramStatusReport::State::Blocked);
    QCOMPARE(received->app, QStringLiteral("claude-code"));
    QCOMPARE(received->message, QStringLiteral("Apply?"));
    QVERIFY(received->id.isEmpty());
}

void TestVtTerminal::resize()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());
    QVERIFY((*vt)->resize(100, 40, 9, 18));
    QCOMPARE((*vt)->cols(), 100);
    QCOMPARE((*vt)->rows(), 40);
    QVERIFY(!(*vt)->resize(0, 40, 9, 18));
}

void TestVtTerminal::osc7Decoding()
{
    QCOMPARE(decodeOsc7Path(QStringLiteral("file:///home/user")), QStringLiteral("/home/user"));
    QCOMPARE(decodeOsc7Path(QStringLiteral("/bare/path")), QStringLiteral("/bare/path"));
    QCOMPARE(decodeOsc7Path(QStringLiteral("file://elsewhere.example/home")), QString());
    QCOMPARE(decodeOsc7Path(QStringLiteral("http://localhost/x")), QString());
    QCOMPARE(decodeOsc7Path(QString()), QString());
}

QTEST_GUILESS_MAIN(TestVtTerminal)
#include "test_vt_terminal.moc"
