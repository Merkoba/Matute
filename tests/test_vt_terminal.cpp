// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/pane.h"
#include "daemon/vt_terminal.h"

#include <QHostInfo>
#include <QProcessEnvironment>
#include <QTest>

#include <algorithm>
#include <stdexcept>
#include <utility>

using matute::protocol::ScreenUpdate;

using namespace matute::daemon;

class TestVtTerminal : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void writesText();
    void viewportVersusScrollback();
    void titleCallback();
    void throwingCallbackIsContained();
    void pwdCallback();
    void bellAndNotification();
    void clipboardWritesAreCapped();
    void replyToDeviceStatusReport();
    void sizeReports();
    void focusOnlyWhenEnabled();
    void programStatus();
    void resize();
    void osc7Decoding();
    void wrapperEnvironmentIsStripped();
    void snapshotFullThenPartial();
    void damageAccumulates();
    void stylesUseTheme();
    void blanksAndBackgrounds();
    void wideAndClusters();
    void cursorAndModes();
    void readRowsFromScrollback();
    void countsRowsDroppedFromFullScrollback();
    void countsUnknownDropsAsEverything();
    void scrollbackStopsAtTheByteLimit();
    void shrinkKeepsTextAfterSnapshots();
    void selectionText();
    void selectionFollowsDroppedRows();
    void encodeKeys();
    void encodeKittyKeys();
    void pasteBracketing();
    void encodeMouse();
    void renderHoldCallback();
    void defaultCursorStyle();
    void searchFindsMatches();
    void searchStopsPastTheLimit();
    void promptsAndCommandText();
    void hugeTextStopsAtTheLimit();
    void hyperlinkAtCell();
    void sanitizesHistory();
    void historyRoundTrip();

private:
    static matute::protocol::KeyInput key(const char* code, std::uint16_t mods = 0, const char* text = "", char32_t unshifted = 0);
    // Text of a line, with uncovered cells as spaces and trailing ones trimmed.
    static QString lineText(const matute::protocol::Line& line);

    // Takes a snapshot and builds an update from everything that changed.
    static matute::protocol::ScreenUpdate snapshot(VtTerminal& vt, ScreenDamage& damage);
};

void TestVtTerminal::writesText()
{
    auto vt = VtTerminal::create(40, 5, {});
    QVERIFY(vt.has_value());
    (*vt)->write("hello \x1b[1;31mworld\x1b[0m\r\nsecond line");
    QCOMPARE((*vt)->plainText(false).value_or(QString()), QStringLiteral("hello world\nsecond line"));
}

void TestVtTerminal::viewportVersusScrollback()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());

    for (int i = 1; i <= 10; ++i) {
        (*vt)->write(QByteArray("line ") + QByteArray::number(i) + "\r\n");
    }

    const QString viewport = (*vt)->plainText(false).value_or(QString());
    QVERIFY(!viewport.contains(QStringLiteral("line 1\n")));
    QVERIFY(viewport.contains(QStringLiteral("line 10")));
    const QString all = (*vt)->plainText(true).value_or(QString());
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

// A callback runs under libghostty-vt's (Zig) frames: an exception thrown
// by the code it reaches must stop at the callback (logged), never unwind
// into the library (std::terminate). The terminal goes on working.
void TestVtTerminal::throwingCallbackIsContained()
{
    int calls = 0;
    int bells = 0;
    VtCallbacks callbacks;

    callbacks.titleChanged = [&calls] {
        ++calls;
        throw std::runtime_error("from a title callback");
    };

    callbacks.bell = [&bells] {
        ++bells;
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("\x1b]2;first\x07" "after\x07\x1b]2;second\x07");
    QCOMPARE(calls, 2);
    QCOMPARE(bells, 1);
    QCOMPARE((*vt)->title(), QStringLiteral("second"));
    QVERIFY((*vt)->plainText(false).value_or(QString()).contains(QStringLiteral("after")));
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

void TestVtTerminal::clipboardWritesAreCapped()
{
    int writes = 0;
    QString copied;
    VtCallbacks callbacks;

    callbacks.clipboardWrite = [&](bool /*primary*/, const QString& text) {
        ++writes;
        copied = text;
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("\x1b]52;c;" + QByteArray("copied").toBase64() + "\x07");
    QCOMPARE(writes, 1);
    QCOMPARE(copied, QStringLiteral("copied"));

    // One byte past the limit never reaches the GUI (OSC 52 itself takes up to 6 MiB).
    const QByteArray huge(static_cast<qsizetype>(kMaxClipboardBytes) + 1, 'x');
    (*vt)->write("\x1b]52;c;" + huge.toBase64() + "\x07");
    QCOMPARE(writes, 1);

    // The terminal goes on as before.
    (*vt)->write("\x1b]52;c;" + QByteArray("again").toBase64() + "\x07");
    QCOMPARE(writes, 2);
    QCOMPARE(copied, QStringLiteral("again"));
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

void TestVtTerminal::sizeReports()
{
    QByteArray replies;
    VtCallbacks callbacks;

    callbacks.writeToPty = [&replies](QByteArrayView bytes) {
        replies.append(bytes);
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    VtTerminal& t = **vt;

    // No cell size yet: pixel reports would be zero, so nothing is answered.
    t.write("\x1b[16t");
    QVERIFY(replies.isEmpty());
    QVERIFY(t.resize(80, 24, 10, 20));
    t.write("\x1b[14t\x1b[16t\x1b[18t");
    QCOMPARE(replies, QByteArray("\x1b[4;480;800t\x1b[6;20;10t\x1b[8;24;80t"));
    replies.clear();

    // Enabling mode 2048 sends the current size at once, then on every resize.
    t.write("\x1b[?2048h");
    QCOMPARE(replies, QByteArray("\x1b[48;24;80;480;800t"));
    replies.clear();
    QVERIFY(t.resize(100, 30, 10, 20));
    QCOMPARE(replies, QByteArray("\x1b[48;30;100;600;1000t"));
    replies.clear();

    // A resize without a cell size (matutectl) must not report zero pixels,
    // and later queries stay quiet until a cell size is known again.
    QVERIFY(t.resize(90, 25, 0, 0));
    t.write("\x1b[16t");
    QVERIFY(replies.isEmpty());
    QVERIFY(t.resize(90, 25, 10, 20));
    QCOMPARE(replies, QByteArray("\x1b[48;25;90;500;900t"));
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

// What the Nix wrapper prefixed for Matute's programs must not reach a pane.
void TestVtTerminal::wrapperEnvironmentIsStripped()
{
    QProcessEnvironment environment;
    environment.insert(QStringLiteral("MATUTE_WRAPPER_ENV"), QStringLiteral("QT_PLUGIN_PATH=/w/a;QT_PLUGIN_PATH=/w/b;XDG_DATA_DIRS=/w/share;QML_PATH=/w/qml;GONE=/w/x;"));

    // Prefixed twice: the GUI's wrapper, then the daemon's.
    environment.insert(QStringLiteral("QT_PLUGIN_PATH"), QStringLiteral("/w/a:/w/b:/w/a:/w/b:/mine/plugins"));
    environment.insert(QStringLiteral("XDG_DATA_DIRS"), QStringLiteral("/w/share:/usr/share:/w/share-not"));
    environment.insert(QStringLiteral("QML_PATH"), QStringLiteral("/w/qml"));
    environment.insert(QStringLiteral("PATH"), QStringLiteral("/w/a:/bin"));
    matute::daemon::stripWrapperEnvironment(environment);
    QCOMPARE(environment.value(QStringLiteral("QT_PLUGIN_PATH")), QStringLiteral("/mine/plugins"));
    QCOMPARE(environment.value(QStringLiteral("XDG_DATA_DIRS")), QStringLiteral("/usr/share:/w/share-not"));
    QVERIFY(!environment.contains(QStringLiteral("QML_PATH")));
    QVERIFY(!environment.contains(QStringLiteral("GONE")));
    QVERIFY(!environment.contains(QStringLiteral("MATUTE_WRAPPER_ENV")));
    QCOMPARE(environment.value(QStringLiteral("PATH")), QStringLiteral("/w/a:/bin"));

    // Nothing listed: nothing changes.
    QProcessEnvironment plain;
    plain.insert(QStringLiteral("QT_PLUGIN_PATH"), QStringLiteral("/mine/plugins"));
    matute::daemon::stripWrapperEnvironment(plain);
    QCOMPARE(plain.value(QStringLiteral("QT_PLUGIN_PATH")), QStringLiteral("/mine/plugins"));
}

void TestVtTerminal::osc7Decoding()
{
    QCOMPARE(decodeOsc7Path(QStringLiteral("file:///home/user")), QStringLiteral("/home/user"));
    QCOMPARE(decodeOsc7Path(QStringLiteral("/bare/path")), QStringLiteral("/bare/path"));
    QCOMPARE(decodeOsc7Path(QStringLiteral("file://elsewhere.example/home")), QString());
    QCOMPARE(decodeOsc7Path(QStringLiteral("http://localhost/x")), QString());
    QCOMPARE(decodeOsc7Path(QString()), QString());

    // Another host (inside ssh) is reported separately; local ones are not.
    const auto remote = decodeOsc7Remote(QStringLiteral("file://elsewhere.example/srv/some%20dir"));
    QVERIFY(remote.has_value());
    QCOMPARE(remote->host, QStringLiteral("elsewhere.example"));
    QCOMPARE(remote->cwd, QStringLiteral("/srv/some dir"));
    QVERIFY(!decodeOsc7Remote(QStringLiteral("file:///home/user")).has_value());
    QVERIFY(!decodeOsc7Remote(QStringLiteral("file://localhost/home/user")).has_value());
    QVERIFY(!decodeOsc7Remote(QStringLiteral("/bare/path")).has_value());
    QVERIFY(!decodeOsc7Remote(QStringLiteral("http://elsewhere.example/x")).has_value());

    // This machine's name with or without a domain is still local: shells
    // differ on short and qualified hostnames.
    const QString local = QHostInfo::localHostName();

    if (!local.isEmpty()) {
        const QString qualified = QStringLiteral("file://%1.example.lan/home/user").arg(local);
        const QString shortName = QStringLiteral("file://%1/home/user").arg(local.section(QLatin1Char('.'), 0, 0));
        QVERIFY(!decodeOsc7Remote(qualified).has_value());
        QCOMPARE(decodeOsc7Path(qualified), QStringLiteral("/home/user"));
        QVERIFY(!decodeOsc7Remote(shortName).has_value());

        // A longer name that only starts with ours is another machine.
        QVERIFY(decodeOsc7Remote(QStringLiteral("file://%1x.example/home").arg(local)).has_value());
    }
}

QString TestVtTerminal::lineText(const matute::protocol::Line& line)
{
    QString text;

    for (const auto& run : line.runs) {
        while (std::cmp_less(text.size(), run.x)) {
            text.append(QLatin1Char(' '));
        }

        for (const QStringView cell : run.cells()) {
            text.append(cell);

            // Wide cells cover two columns.
            for (std::uint8_t i = 1; i < run.width; ++i) {
                text.append(QLatin1Char(' '));
            }
        }
    }

    return text.trimmed();
}

ScreenUpdate TestVtTerminal::snapshot(VtTerminal& vt, ScreenDamage& damage)
{
    ScreenUpdate update;
    vt.collectDamage(damage);
    vt.buildUpdate(damage, update);
    damage.clear();
    return update;
}

void TestVtTerminal::snapshotFullThenPartial()
{
    auto vt = VtTerminal::create(20, 4, {});
    QVERIFY(vt.has_value());
    (*vt)->write("hello");
    ScreenDamage damage;
    ScreenUpdate first = snapshot(**vt, damage);
    QVERIFY(first.full);
    QCOMPARE(first.cols, 20);
    QCOMPARE(first.rows, 4);
    QCOMPARE(first.lines.size(), std::size_t{1});
    QCOMPARE(lineText(first.lines[0]), QStringLiteral("hello"));
    QCOMPARE(first.cursor.x, 5);
    QCOMPARE(first.cursor.y, 0);

    // Nothing changed: no rows.
    ScreenUpdate idle = snapshot(**vt, damage);
    QVERIFY(!idle.full);
    QVERIFY(idle.lines.empty());

    (*vt)->write("\r\n\r\nworld");
    ScreenUpdate second = snapshot(**vt, damage);
    QVERIFY(!second.full);
    QVERIFY(!second.lines.empty());
    QCOMPARE(second.lines.back().y, 2U);
    QCOMPARE(lineText(second.lines.back()), QStringLiteral("world"));

    // The bottom row was never touched, so it is not resent.
    QVERIFY(second.lines.back().y < 3);
    QVERIFY(std::ranges::none_of(second.lines, [](const auto& line) {
        return line.y == 3;
    }));
}

void TestVtTerminal::damageAccumulates()
{
    auto vt = VtTerminal::create(20, 4, {});
    QVERIFY(vt.has_value());
    ScreenDamage damage;
    snapshot(**vt, damage);

    // Two snapshots without sending in between: the union goes out.
    (*vt)->write("a");
    (*vt)->collectDamage(damage);
    (*vt)->write("\r\n\r\n\r\nb");
    (*vt)->collectDamage(damage);
    ScreenUpdate update;
    (*vt)->buildUpdate(damage, update);
    QVERIFY(!update.full);
    QCOMPARE(update.lines.front().y, 0U);
    QCOMPARE(lineText(update.lines.front()), QStringLiteral("a"));
    QCOMPARE(update.lines.back().y, 3U);
    QCOMPARE(lineText(update.lines.back()), QStringLiteral("b"));
}

void TestVtTerminal::stylesUseTheme()
{
    auto vt = VtTerminal::create(30, 2, {});
    QVERIFY(vt.has_value());
    matute::protocol::TerminalTheme theme;
    theme.foreground = {200, 200, 200};
    theme.background = {10, 10, 10};
    theme.cursor = {255, 255, 0};
    theme.palette.fill({0, 0, 0});
    theme.palette[1] = {0x11, 0x22, 0x33};
    (*vt)->setTheme(theme);
    (*vt)->write("\x1b[1;31mred\x1b[0m \x1b[4:3;38;2;1;2;3mcurly\x1b[0m");
    ScreenDamage damage;
    ScreenUpdate update = snapshot(**vt, damage);
    QVERIFY(update.colors.has_value());
    QCOMPARE(update.colors->background, (matute::protocol::Rgb{10, 10, 10}));
    const auto& runs = update.lines.at(0).runs;
    // The default-style space between the two styled runs is left uncovered.
    QCOMPARE(runs.size(), std::size_t{2});
    const auto& red = update.styles.at(runs[0].style);
    QCOMPARE(red.fg, std::optional(matute::protocol::Rgb{0x11, 0x22, 0x33}));
    QVERIFY(red.has(matute::protocol::styleflag::kBold));
    QCOMPARE(runs[1].x, 4);
    const auto& curly = update.styles.at(runs[1].style);
    QCOMPARE(curly.fg, std::optional(matute::protocol::Rgb{1, 2, 3}));
    QCOMPARE(curly.underline(), matute::protocol::Underline::Curly);
}

void TestVtTerminal::blanksAndBackgrounds()
{
    auto vt = VtTerminal::create(20, 2, {});
    QVERIFY(vt.has_value());

    // Gaps inside default text stay in one run; a colored erase is kept.
    (*vt)->write("ab   cd\r\n\x1b[44m\x1b[K\x1b[0m");
    ScreenDamage damage;
    ScreenUpdate update = snapshot(**vt, damage);
    QCOMPARE(update.lines.size(), std::size_t{2});
    QCOMPARE(update.lines[0].runs.size(), std::size_t{1});
    QCOMPARE(update.lines[0].runs[0].text, QStringLiteral("ab   cd"));
    const auto& erased = update.lines[1].runs;
    QCOMPARE(erased.size(), std::size_t{1});
    QCOMPARE(erased[0].columns(), 20);
    QVERIFY(update.styles.at(erased[0].style).bg.has_value());
}

void TestVtTerminal::wideAndClusters()
{
    auto vt = VtTerminal::create(20, 2, {});
    QVERIFY(vt.has_value());
    (*vt)->write("a\xe6\x97\xa5\xe6\x9c\xac" "e\xcc\x81");
    ScreenDamage damage;
    ScreenUpdate update = snapshot(**vt, damage);
    const auto& runs = update.lines.at(0).runs;
    QCOMPARE(runs.size(), std::size_t{3});
    QCOMPARE(runs[1].x, 1);
    QCOMPARE(runs[1].width, 2);
    QCOMPARE(runs[1].text, QStringLiteral("日本"));
    QCOMPARE(runs[2].x, 5);
    QCOMPARE(runs[2].cells().at(0).toString(), QStringLiteral("é"));

    // Every update the daemon builds must pass the client's validation.
    update.pane = 1;
    const auto decoded = ScreenUpdate::fromJson(update.toJson());
    QVERIFY2(decoded.has_value(), decoded ? "" : qPrintable(decoded.error()));
}

void TestVtTerminal::cursorAndModes()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());
    (*vt)->write("\x1b[5 q\x1b[?1002h\x1b[?2004h\x1b[?1004h");
    ScreenDamage damage;
    ScreenUpdate update = snapshot(**vt, damage);
    QCOMPARE(update.cursor.style, matute::protocol::CursorStyle::Bar);
    QVERIFY(update.cursor.blink);
    QVERIFY(update.modes.mouseTracking);
    QCOMPARE(update.modes.mouseMotion, matute::protocol::MouseMotion::Drag);
    QVERIFY(update.modes.bracketedPaste);
    QVERIFY(update.modes.focusReporting);
    QVERIFY(!update.modes.altScreen);

    (*vt)->write("\x1b[?1049h\x1b[?25l\x1b[?1003h");
    update = snapshot(**vt, damage);
    QVERIFY(update.modes.altScreen);
    QVERIFY(!update.cursor.visible);
    QCOMPARE(update.modes.mouseMotion, matute::protocol::MouseMotion::Any);
}

void TestVtTerminal::readRowsFromScrollback()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());

    for (int i = 1; i <= 10; ++i) {
        (*vt)->write(QByteArray("\x1b[3") + QByteArray::number(i % 8) + "mline " + QByteArray::number(i) + "\x1b[0m\r\n");
    }

    ScreenDamage damage;
    ScreenUpdate update = snapshot(**vt, damage);
    const auto page = (*vt)->readRows(0, 4);
    QCOMPARE(page.historyRows, update.historyRows);
    QCOMPARE(page.totalRows, update.historyRows + 3);
    QCOMPARE(page.rows.size(), std::size_t{4});
    QCOMPARE(lineText(page.rows[0]), QStringLiteral("line 1"));
    QCOMPARE(lineText(page.rows[3]), QStringLiteral("line 4"));
    QCOMPARE(page.rows[3].y, 3U);
    QVERIFY(page.styles.at(page.rows[0].runs[0].style).fg.has_value());

    // Read a row at a time (not cell by cell), wide and combined cells
    // still come out as the live screen shows them.
    (*vt)->write("a\xe6\x97\xa5\xe6\x9c\xac" "e\xcc\x81");
    const ScreenUpdate live = snapshot(**vt, damage);
    const std::uint32_t cursorRow = live.historyRows + live.cursor.y;
    const auto wide = (*vt)->readRows(cursorRow, 1);
    QCOMPARE(wide.rows.size(), std::size_t{1});
    QCOMPARE(wide.rows[0].runs.size(), std::size_t{3});
    QCOMPARE(wide.rows[0].runs[1].x, 1);
    QCOMPARE(wide.rows[0].runs[1].width, 2);
    QCOMPARE(wide.rows[0].runs[1].text, QStringLiteral("日本"));
    QCOMPARE(wide.rows[0].runs[2].cells().at(0).toString(), QStringLiteral(u"e\u0301"));

    // Past the end: only the rows that exist.
    QCOMPARE((*vt)->readRows(page.totalRows - 1, 10).rows.size(), std::size_t{1});
    QVERIFY((*vt)->readRows(page.totalRows, 10).rows.empty());
}

void TestVtTerminal::countsRowsDroppedFromFullScrollback()
{
    // libghostty prunes whole pages (about 2,200 rows at 20 columns), so a
    // limit of several pages keeps most of them while the oldest are dropped.
    auto vt = VtTerminal::create(20, 3, {}, 8000);
    QVERIFY(vt.has_value());
    ScreenDamage damage;
    std::uint64_t previous = 0;
    int written = 0;

    // Absolute row y holds "line N" with N = dropped + y + 1, whenever the
    // counter is read.
    const auto check = [&](const ScreenUpdate& update) {
        QVERIFY(update.historyDropped >= previous);
        previous = update.historyDropped;
        const auto page = (*vt)->readRows(0, 2);
        QCOMPARE(page.historyDropped, update.historyDropped);
        QCOMPARE(page.rows.size(), std::size_t{2});
        QCOMPARE(lineText(page.rows[0]), QStringLiteral("line %1").arg(update.historyDropped + 1));
        QCOMPARE(lineText(page.rows[1]), QStringLiteral("line %1").arg(update.historyDropped + 2));
    };

    for (int batch = 0; batch < 400; ++batch) {
        for (int i = 0; i < 100; ++i) {
            (*vt)->write("line " + QByteArray::number(++written) + "\r\n");
        }

        check(snapshot(**vt, damage));

        if (QTest::currentTestFailed()) {
            return;
        }
    }

    QVERIFY(previous > 0);

    // Clearing the scrollback (ED 3) drops every history row.
    const std::uint32_t history = snapshot(**vt, damage).historyRows;
    (*vt)->write("\x1b[3J");
    const ScreenUpdate cleared = snapshot(**vt, damage);
    QCOMPARE(cleared.historyRows, 0U);
    QVERIFY(cleared.historyDropped >= previous + history);
}

void TestVtTerminal::countsUnknownDropsAsEverything()
{
    // A limit under one page: each prune takes the whole history, newest row
    // included. The exact number is unknown then, but the counter must grow
    // by at least the history there was, so clients drop all of it.
    auto vt = VtTerminal::create(20, 3, {}, 100);
    QVERIFY(vt.has_value());
    ScreenDamage damage;
    ScreenUpdate last = snapshot(**vt, damage);
    bool pruned = false;

    for (int batch = 0; batch < 100 && !pruned; ++batch) {
        for (int i = 0; i < 50; ++i) {
            (*vt)->write("line\r\n");
        }

        const ScreenUpdate update = snapshot(**vt, damage);

        if (update.historyRows < last.historyRows) {
            pruned = true;
            QVERIFY(update.historyDropped - last.historyDropped >= last.historyRows);
        }

        last = update;
    }

    QVERIFY(pruned);
}

void TestVtTerminal::scrollbackStopsAtTheByteLimit()
{
    // A million lines allowed, but only about one page (~400 KB, some 2,200
    // rows at 20 columns) of bytes: the byte limit is the one that holds.
    auto vt = VtTerminal::create(20, 3, {}, 1'000'000, std::size_t{400} * 1024);
    QVERIFY(vt.has_value());

    // Drops are counted from the first snapshot on (the history anchor is
    // set there), so take one before the output, as an attached client would.
    ScreenDamage damage;
    snapshot(**vt, damage);

    for (int i = 0; i < 20000; ++i) {
        (*vt)->write("line " + QByteArray::number(i) + "\r\n");
    }

    const ScreenUpdate update = snapshot(**vt, damage);
    QVERIFY(update.historyRows > 0);
    QVERIFY2(update.historyRows < 10000, qPrintable(QString::number(update.historyRows)));
    QVERIFY(update.historyDropped > 0);

    // The default ceiling leaves the same lines alone.
    auto roomy = VtTerminal::create(20, 3, {}, 1'000'000);
    QVERIFY(roomy.has_value());

    for (int i = 0; i < 20000; ++i) {
        (*roomy)->write("line " + QByteArray::number(i) + "\r\n");
    }

    ScreenDamage roomyDamage;
    QVERIFY(snapshot(**roomy, roomyDamage).historyRows >= 19998);
}

void TestVtTerminal::shrinkKeepsTextAfterSnapshots()
{
    // A pane starts at the default size, then the GUI shrinks it to its real
    // one. The snapshot (and the dropped-rows bookkeeping it does) must not
    // stop the blank rows below the cursor from being trimmed, or the text
    // would be pushed into the scrollback, leaving a blank screen.
    auto vt = VtTerminal::create(80, 24, {});
    QVERIFY(vt.has_value());
    (*vt)->write("client test ready\r\n");
    ScreenDamage damage;
    static_cast<void>(snapshot(**vt, damage));
    static_cast<void>((*vt)->readRows(0, 1));
    QVERIFY((*vt)->resize(36, 14, 8, 16));
    const ScreenUpdate update = snapshot(**vt, damage);
    QCOMPARE(update.historyRows, 0U);
    QCOMPARE(update.cursor.y, std::uint16_t{1});
    QVERIFY(!update.lines.empty());
    QCOMPARE(update.lines.front().y, 0U);
    QCOMPARE(lineText(update.lines.front()), QStringLiteral("client test ready"));
}

void TestVtTerminal::selectionText()
{
    auto vt = VtTerminal::create(10, 4, {});
    QVERIFY(vt.has_value());

    // "abcdefghijKLM" soft-wraps after 10 columns.
    (*vt)->write("abcdefghijKLM\r\nnext   ");
    ScreenDamage damage;
    const ScreenUpdate update = snapshot(**vt, damage);
    const std::uint32_t top = update.historyRows;
    QVERIFY(update.lines.at(0).wrapped);
    QCOMPARE((*vt)->selectionText({8, top}, {2, top + 1}, false).value_or(QString()), QStringLiteral("ijKLM"));

    // Dragged backwards: same text.
    QCOMPARE((*vt)->selectionText({2, top + 1}, {8, top}, false).value_or(QString()), QStringLiteral("ijKLM"));
    QCOMPARE((*vt)->selectionText({0, top + 2}, {9, top + 2}, false).value_or(QString()), QStringLiteral("next"));
    QCOMPARE((*vt)->selectionText({0, top}, {1, top + 2}, true).value_or(QString()), QStringLiteral("ab\nKL\nne"));
    QVERIFY((*vt)->selectionText({0, top + 100}, {1, top + 100}, false).value_or(QString()).isEmpty());
}

void TestVtTerminal::selectionFollowsDroppedRows()
{
    // Same setup as countsRowsDroppedFromFullScrollback: absolute row y holds
    // "line N" with N = dropped + y + 1.
    auto vt = VtTerminal::create(20, 3, {}, 8000);
    QVERIFY(vt.has_value());
    ScreenDamage damage;
    int written = 0;

    const auto writeLines = [&](int count) {
        for (int i = 0; i < count; ++i) {
            (*vt)->write("line " + QByteArray::number(++written) + "\r\n");
        }
    };

    // Fill until rows are being dropped, then number a selection like a client.
    ScreenUpdate before;

    for (int batch = 0; batch < 400 && before.historyDropped == 0; ++batch) {
        writeLines(100);
        before = snapshot(**vt, damage);
    }

    QVERIFY(before.historyDropped > 0);
    const std::uint32_t row = before.historyRows / 2;
    const QString expected = QStringLiteral("line %1").arg(before.historyDropped + row + 1);
    QCOMPARE((*vt)->selectionText({0, row}, {19, row}, false, before.historyDropped).value_or(QString()), expected);

    // More rows drop before the request arrives: the same text either way.
    const std::uint64_t dropped = before.historyDropped;

    while (snapshot(**vt, damage).historyDropped == dropped) {
        writeLines(100);
    }

    QCOMPARE((*vt)->selectionText({0, row}, {19, row}, false, dropped).value_or(QString()), expected);
    QCOMPARE((*vt)->selectionText({0, row}, {19, row}, true, dropped).value_or(QString()), expected);
    QVERIFY((*vt)->selectionText({0, row}, {19, row}, false).value_or(QString()) != expected);

    // A selection that starts in dropped rows keeps the part that is left;
    // one entirely dropped (or a counter from another numbering) gives nothing.
    const std::uint64_t now = snapshot(**vt, damage).historyDropped;
    const auto moved = static_cast<std::uint32_t>(now - dropped);
    QCOMPARE((*vt)->selectionText({5, 0}, {19, moved}, false, dropped).value_or(QString()), QStringLiteral("line %1").arg(now + 1));
    QVERIFY((*vt)->selectionText({0, 0}, {19, moved - 1}, false, dropped).value_or(QString()).isEmpty());
    QVERIFY((*vt)->selectionText({0, row}, {19, row}, false, now + 1).value_or(QString()).isEmpty());
}

matute::protocol::KeyInput TestVtTerminal::key(const char* code, std::uint16_t mods, const char* text, char32_t unshifted)
{
    matute::protocol::KeyInput event;
    event.pane = 1;
    event.code = QString::fromLatin1(code);
    event.mods = mods;
    event.text = QString::fromUtf8(text);
    event.unshifted = static_cast<std::uint32_t>(unshifted);
    return event;
}

void TestVtTerminal::encodeKeys()
{
    namespace mods = matute::protocol::mods;
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());
    VtTerminal& t = **vt;
    QCOMPARE(t.encodeKey(key("KeyA", 0, "a", 'a')), QByteArray("a"));
    QCOMPARE(t.encodeKey(key("KeyC", mods::kCtrl, "c", 'c')), QByteArray("\x03"));
    QCOMPARE(t.encodeKey(key("KeyB", mods::kAlt, "b", 'b')), QByteArray("\x1b" "b"));
    QCOMPARE(t.encodeKey(key("Enter")), QByteArray("\r"));
    QCOMPARE(t.encodeKey(key("ArrowUp")), QByteArray("\x1b[A"));
    QCOMPARE(t.encodeKey(key("F5")), QByteArray("\x1b[15~"));

    // Layout text the code table doesn't know still types.
    QCOMPARE(t.encodeKey(key("NoSuchKey", 0, "é")), QByteArray("é"));

    // Modifier keys alone and releases produce nothing in legacy mode.
    QVERIFY(t.encodeKey(key("ShiftLeft", mods::kShift)).isEmpty());
    auto release = key("KeyA", 0, "a", 'a');
    release.action = matute::protocol::KeyAction::Release;
    QVERIFY(t.encodeKey(release).isEmpty());

    // Application cursor keys (DECCKM).
    t.write("\x1b[?1h");
    QCOMPARE(t.encodeKey(key("ArrowUp")), QByteArray("\x1bOA"));
}

void TestVtTerminal::encodeKittyKeys()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());
    VtTerminal& t = **vt;

    // Push "disambiguate escape codes" (flag 1).
    t.write("\x1b[>1u");
    QCOMPARE(t.encodeKey(key("Escape")), QByteArray("\x1b[27u"));
    QCOMPARE(t.encodeKey(key("KeyC", matute::protocol::mods::kCtrl, "c", 'c')), QByteArray("\x1b[99;5u"));
    QCOMPARE(t.encodeKey(key("KeyA", 0, "a", 'a')), QByteArray("a"));
}

void TestVtTerminal::pasteBracketing()
{
    QByteArray written;
    VtCallbacks callbacks;

    callbacks.writeToPty = [&written](QByteArrayView bytes) {
        written.append(bytes);
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    VtTerminal& t = **vt;
    t.paste(QStringLiteral("ls\n"), PasteSource::Clipboard);
    QVERIFY(written.startsWith("ls"));
    QVERIFY(!written.contains("\x1b[200~"));
    written.clear();
    t.write("\x1b[?2004h");
    t.paste(QStringLiteral("hi"), PasteSource::Primary);
    QCOMPARE(written, QByteArray("\x1b[200~hi\x1b[201~"));
    written.clear();

    // Escapes inside pasted text never reach the program raw.
    t.paste(QStringLiteral("a\x1b[31mb"), PasteSource::Clipboard);
    QVERIFY(!written.contains("\x1b[31m"));
}

void TestVtTerminal::encodeMouse()
{
    auto vt = VtTerminal::create(20, 5, {});
    QVERIFY(vt.has_value());
    VtTerminal& t = **vt;
    matute::protocol::MouseInput press;
    press.pane = 1;
    press.action = matute::protocol::MouseAction::Press;
    press.button = matute::protocol::MouseButton::Left;
    press.x = 25;
    press.y = 45;

    // Tracking off: nothing is reported.
    QVERIFY(t.encodeMouse(press, 10, 20).isEmpty());

    // Normal tracking, SGR format: column 3, row 3 (1-based).
    t.write("\x1b[?1000h\x1b[?1006h");
    QCOMPARE(t.encodeMouse(press, 10, 20), QByteArray("\x1b[<0;3;3M"));
    auto release = press;
    release.action = matute::protocol::MouseAction::Release;
    QCOMPARE(t.encodeMouse(release, 10, 20), QByteArray("\x1b[<0;3;3m"));
    auto wheel = press;
    wheel.button = matute::protocol::MouseButton::WheelDown;
    QCOMPARE(t.encodeMouse(wheel, 10, 20), QByteArray("\x1b[<65;3;3M"));

    // Plain motion isn't reported in normal tracking mode.
    auto motion = press;
    motion.action = matute::protocol::MouseAction::Motion;
    motion.button = matute::protocol::MouseButton::None;
    QVERIFY(t.encodeMouse(motion, 10, 20).isEmpty());
}

void TestVtTerminal::renderHoldCallback()
{
    std::vector<bool> holds;
    VtCallbacks callbacks;

    callbacks.renderHold = [&holds](bool held) {
        holds.push_back(held);
    };

    auto vt = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(vt.has_value());
    (*vt)->write("got:\x1b[?2026h\r\n");
    (*vt)->write("held\r\n");
    (*vt)->write("\x1b[?2026l");
    QCOMPARE(holds, (std::vector<bool>{true, false}));
}

void TestVtTerminal::defaultCursorStyle()
{
    auto vt = VtTerminal::create(20, 3, {});
    QVERIFY(vt.has_value());
    ScreenDamage damage;
    QCOMPARE(snapshot(**vt, damage).cursor.style, matute::protocol::CursorStyle::Block);

    // A cursor no program touched follows the setting at once.
    (*vt)->setDefaultCursorStyle(matute::protocol::CursorStyle::Bar);
    (*vt)->write("x");
    QCOMPARE(snapshot(**vt, damage).cursor.style, matute::protocol::CursorStyle::Bar);

    // A program's own choice (DECSCUSR 4: steady underline) stays through a
    // new default, until the program resets it (CSI 0 q).
    (*vt)->write("\x1b[4 q");
    (*vt)->setDefaultCursorStyle(matute::protocol::CursorStyle::Block);
    (*vt)->write("y");
    QCOMPARE(snapshot(**vt, damage).cursor.style, matute::protocol::CursorStyle::Underline);
    (*vt)->write("\x1b[0 q");
    QCOMPARE(snapshot(**vt, damage).cursor.style, matute::protocol::CursorStyle::Block);
}

void TestVtTerminal::searchFindsMatches()
{
    auto vt = VtTerminal::create(10, 3, {});
    QVERIFY(vt.has_value());

    // Rows scroll into history; "abcdefghNEEDLE" wraps after 10 columns.
    (*vt)->write("needle one\r\nNeedle\r\nnothing\r\nabcdefghNEEDLE\r\nlast");
    const matute::protocol::SearchResult found = (*vt)->search(QStringLiteral("needle"));
    QCOMPARE(found.total, std::uint32_t{3});
    QCOMPARE(found.matches.size(), std::size_t{3});

    // Oldest first, in absolute rows; ASCII letters match in either case.
    QCOMPARE(found.matches.at(0), (matute::protocol::SearchMatch{{0, 0}, {5, 0}}));
    QCOMPARE(found.matches.at(1), (matute::protocol::SearchMatch{{0, 1}, {5, 1}}));

    // The last one starts on one row and ends on the next.
    QCOMPARE(found.matches.at(2), (matute::protocol::SearchMatch{{8, 3}, {3, 4}}));
    QCOMPARE((*vt)->selectionText(found.matches.at(2).start, found.matches.at(2).end, false).value_or(QString()), QStringLiteral("NEEDLE"));

    QCOMPARE((*vt)->search(QStringLiteral("absent")).total, std::uint32_t{0});
    QVERIFY((*vt)->search(QString()).matches.empty());

    // Searching doesn't disturb the screen.
    QCOMPARE((*vt)->plainText(false).value_or(QString()).section(QLatin1Char('\n'), -1), QStringLiteral("last"));
}

// A needle on every row of a long scrollback: the search stops once it has
// more matches than a result carries, and those are the newest ones (the
// library searches from the bottom up), not the oldest.
void TestVtTerminal::searchStopsPastTheLimit()
{
    constexpr int kLines = 20000;
    auto vt = VtTerminal::create(20, 3, {}, kLines + 100);
    QVERIFY(vt.has_value());
    QByteArray text;

    for (int i = 0; i < kLines; ++i) {
        text += "x" + QByteArray::number(i).rightJustified(5, '0') + "\r\n";
    }

    (*vt)->write(text + "end");
    const matute::protocol::SearchResult found = (*vt)->search(QStringLiteral("x"));
    QVERIFY(found.total > std::uint32_t{matute::protocol::kMaxSearchMatches});
    QVERIFY(found.total < std::uint32_t{kLines});
    QCOMPARE(found.matches.size(), std::size_t{matute::protocol::kMaxSearchMatches});

    // Oldest first: the last is the newest row, the first well past row 0.
    QCOMPARE(found.matches.back().start, (matute::protocol::ScreenPoint{0, kLines - 1}));
    QCOMPARE(found.matches.front().start, (matute::protocol::ScreenPoint{0, kLines - matute::protocol::kMaxSearchMatches}));
}

// The shell's OSC 133 marks: where prompts start, and a command's typed
// text and output, for the last command and for one further up.
void TestVtTerminal::promptsAndCommandText()
{
    using Part = VtTerminal::CommandPart;
    auto unmarked = VtTerminal::create(40, 6, {});
    auto vt = VtTerminal::create(40, 6, {});
    QVERIFY(unmarked.has_value() && vt.has_value());

    // Nothing marked: no prompts, no commands.
    (*unmarked)->write("$ echo one\r\none\r\n$ ");
    QVERIFY(!(*unmarked)->promptRow(5, true).row.has_value());
    QVERIFY(!(*unmarked)->promptRow(0, false).row.has_value());
    QVERIFY((*unmarked)->commandText(Part::Command).isEmpty());
    QVERIFY((*unmarked)->commandText(Part::Output, 1).isEmpty());

    // Rows: 0 "$ echo one", 1 "one", 2 "$ seq 2", 3 "1", 4 "2", 5 "$ " (waiting).
    (*vt)->write("\x1b]133;A\x07$ \x1b]133;B\x07" "echo one\x1b]133;C\x07\r\none\r\n\x1b]133;D;0\x07");
    (*vt)->write("\x1b]133;A\x07$ \x1b]133;B\x07seq 2\x1b]133;C\x07\r\n1\r\n2\r\n\x1b]133;D;0\x07");
    (*vt)->write("\x1b]133;A\x07$ \x1b]133;B\x07");
    QCOMPARE((*vt)->promptRow(5, true).row, std::optional<std::uint32_t>{2});
    QCOMPARE((*vt)->promptRow(2, true).row, std::optional<std::uint32_t>{0});
    QVERIFY(!(*vt)->promptRow(0, true).row.has_value());
    QCOMPARE((*vt)->promptRow(0, false).row, std::optional<std::uint32_t>{2});

    // The prompt waiting for input (row 5) is no command: from the end the
    // last one run is found, and nothing comes after it.
    QCOMPARE((*vt)->promptRow(std::nullopt, true).row, std::optional<std::uint32_t>{2});
    QVERIFY(!(*vt)->promptRow(3, false).row.has_value());
    QVERIFY(!(*vt)->promptRow(std::nullopt, false).row.has_value());

    // The last command is the one before the prompt that waits for input.
    QCOMPARE((*vt)->commandText(Part::Command), QStringLiteral("seq 2"));
    QCOMPARE((*vt)->commandText(Part::Output), QStringLiteral("1\n2"));

    // From a row: the command whose prompt is at or above it.
    QCOMPARE((*vt)->commandText(Part::Command, 1), QStringLiteral("echo one"));
    QCOMPARE((*vt)->commandText(Part::Output, 0), QStringLiteral("one"));
    QCOMPARE((*vt)->commandText(Part::Command, 4), QStringLiteral("seq 2"));
    QVERIFY((*vt)->commandText(Part::Output, 5).isEmpty());

    // Row numbers from a numbering the terminal never had are refused.
    QVERIFY((*vt)->commandText(Part::Command, 1, 99).isEmpty());
    QVERIFY(!(*vt)->promptRow(5, true, 99).row.has_value());

    // A full-screen program's screen has no commands.
    (*vt)->write("\x1b[?1049h");
    QVERIFY(!(*vt)->promptRow(5, true).row.has_value());
    QVERIFY((*vt)->commandText(Part::Output).isEmpty());
}

// A whole scrollback can be far larger than one reply: plainText() and
// selectionText() give up past kMaxFormattedText instead of building the
// text first, and a command's output keeps its end.
void TestVtTerminal::hugeTextStopsAtTheLimit()
{
    using Part = VtTerminal::CommandPart;

    // "€" is 3 bytes in one cell: past the limit with fewer cells to keep.
    constexpr int kColumns = 1000;
    constexpr int kLines = 4400;
    auto vt = VtTerminal::create(kColumns, 5, {}, kLines + 100);
    QVERIFY(vt.has_value());
    const QByteArray filler = QString(kColumns - 8, QChar(0x20AC)).toUtf8();
    (*vt)->write("\x1b]133;A\x07$ \x1b]133;B\x07" "big\x1b]133;C\x07\r\n");

    for (int i = 0; i < kLines; ++i) {
        (*vt)->write(filler + QByteArray::number(i).rightJustified(8, '0') + "\r\n");
    }

    (*vt)->write("\x1b]133;D;0\x07\x1b]133;A\x07$ \x1b]133;B\x07");
    QVERIFY(qsizetype{kLines} * filler.size() > kMaxFormattedText);

    // Everything: too long. The viewport and a row of it: as before.
    const std::uint32_t total = (*vt)->readRows(0, 1).totalRows;
    QVERIFY(total > kLines);
    QVERIFY(!(*vt)->plainText(true).has_value());
    QVERIFY(!(*vt)->selectionText({0, 0}, {kColumns - 1, total - 1}, false).has_value());
    QVERIFY((*vt)->plainText(false).value_or(QString()).contains(QStringLiteral("00004399")));
    QVERIFY((*vt)->selectionText({0, total - 3}, {kColumns - 1, total - 1}, false).value_or(QString()).contains(QStringLiteral("00004399")));

    // The output's end, as much as a reply holds; not its start.
    const QString output = (*vt)->commandText(Part::Output);
    QVERIFY(output.size() > kMaxCommandText / 2);
    QVERIFY(output.size() <= kMaxCommandText);
    QVERIFY(output.endsWith(QStringLiteral("00004399")));
    QVERIFY(!output.contains(QStringLiteral("00000000")));
}

void TestVtTerminal::hyperlinkAtCell()
{
    auto vt = VtTerminal::create(10, 4, {});
    QVERIFY(vt.has_value());

    // "ab" plain, then a link over "cdefghijKL" (wraps onto the next row), then "M".
    (*vt)->write("ab\x1b]8;;https://example.com/a\x1b\\cdefghijKL\x1b]8;;\x1b\\M");
    ScreenDamage damage;
    const std::uint32_t top = snapshot(**vt, damage).historyRows;
    const matute::protocol::Hyperlink link = (*vt)->hyperlinkAt({5, top});
    QCOMPARE(link.uri, QStringLiteral("https://example.com/a"));
    QCOMPARE(link.spans.size(), std::size_t{2});
    QCOMPARE(link.spans.at(0), (matute::protocol::Hyperlink::Span{top, 2, 9}));
    QCOMPARE(link.spans.at(1), (matute::protocol::Hyperlink::Span{top + 1, 0, 1}));

    // Asked from the continuation row: the same link, the same spans.
    QCOMPARE((*vt)->hyperlinkAt({1, top + 1}), link);

    // Cells beside the link, and beyond the screen, have none.
    QVERIFY((*vt)->hyperlinkAt({0, top}).uri.isEmpty());
    QVERIFY((*vt)->hyperlinkAt({2, top + 1}).uri.isEmpty());
    QVERIFY((*vt)->hyperlinkAt({0, top + 100}).uri.isEmpty());

    // Numbered with a counter from the future: not this screen's rows.
    QVERIFY((*vt)->hyperlinkAt({5, top}, 99).uri.isEmpty());
}

void TestVtTerminal::sanitizesHistory()
{
    // Text, line ends, tabs and SGR pass.
    QCOMPARE(sanitizeHistory("a\tb\r\n\x1b[1;38:5:1mred\x1b[0m"), QByteArray("a\tb\r\n\x1b[1;38:5:1mred\x1b[0m"));
    QCOMPARE(sanitizeHistory("h\xc3\xa9llo \xe6\x97\xa5"), QByteArray("h\xc3\xa9llo \xe6\x97\xa5"));

    // Everything that could act on the terminal is dropped: titles and
    // clipboard writes (OSC), queries, modes, cursor moves, DCS, bells.
    QCOMPARE(sanitizeHistory("a\x1b]2;title\x07" "b\x1b]52;c;AAAA\x1b\\c"), QByteArray("abc"));
    QCOMPARE(sanitizeHistory("a\x1b[6nb\x1b[?1049hc\x1b[2Jd\x1b[5;5He"), QByteArray("abcde"));
    QCOMPARE(sanitizeHistory("a\x1bPq#0\x1b\\b\x1b" "cc\x07\x08" "d"), QByteArray("abcd"));

    // Not SGR although it ends in m: private parameters, intermediates.
    QCOMPARE(sanitizeHistory("a\x1b[>4;2mb\x1b[1 mc"), QByteArray("abc"));

    // C1 controls in UTF-8 (U+009B is a CSI on its own) and cut-off sequences.
    QCOMPARE(sanitizeHistory("a\xc2\x9b" "6nb"), QByteArray("a6nb"));

    // Bytes that aren't UTF-8 never get through as they are (a lone 0x9B is
    // a CSI to an 8-bit parser), not even when two halves only meet once a
    // control between them is gone: each becomes U+FFFD.
    QCOMPARE(sanitizeHistory("a\x9b" "6nb"), QByteArray("a\xef\xbf\xbd" "6nb"));
    QCOMPARE(sanitizeHistory("a\xc2\x07\x9b" "6nb"), QByteArray("a\xef\xbf\xbd\xef\xbf\xbd" "6nb"));

    // Cleaning what is clean changes nothing.
    const QByteArray clean = sanitizeHistory("x\x1b[31m\xc2\x07\x9b\x1b]0;t\x07y");
    QCOMPARE(sanitizeHistory(clean), clean);
    QCOMPARE(sanitizeHistory("a\x1b"), QByteArray("a"));
    QCOMPARE(sanitizeHistory("a\x1b[1;3"), QByteArray("a"));
    QCOMPARE(sanitizeHistory("a\x1b]2;never ends"), QByteArray("a"));
}

void TestVtTerminal::historyRoundTrip()
{
    auto old = VtTerminal::create(20, 3, {});
    QVERIFY(old.has_value());

    for (int i = 1; i <= 8; ++i) {
        (*old)->write(QByteArray("line ") + QByteArray::number(i) + "\r\n");
    }

    (*old)->write("\x1b[31mred\x1b[0m prompt$ ");
    const QByteArray saved = (*old)->historyText(100);
    QVERIFY(saved.contains("line 1"));
    QVERIFY(saved.contains("prompt$"));

    // Only the last rows when there are more than asked for.
    const QByteArray tail = (*old)->historyText(3);
    QVERIFY(!tail.contains("line 1\r"));
    QVERIFY(tail.contains("prompt$"));

    // A full-screen program's picture isn't history.
    (*old)->write("\x1b[?1049hvim");
    QVERIFY((*old)->historyText(100).isEmpty());

    // In a new terminal: the text, then the note, and nothing sent to the
    // new shell (the saved text asks for a cursor position report).
    QByteArray replies;
    VtCallbacks callbacks;

    callbacks.writeToPty = [&replies](QByteArrayView bytes) {
        replies.append(bytes);
    };

    auto fresh = VtTerminal::create(20, 3, std::move(callbacks));
    QVERIFY(fresh.has_value());
    (*fresh)->restoreHistory(saved + "\x1b[6n", QStringLiteral("Restored history"));
    (*fresh)->write("new$ ");
    const QStringList lines = (*fresh)->plainText(true).value_or(QString()).split(QLatin1Char('\n'));
    QCOMPARE(lines.first(), QStringLiteral("line 1"));
    QVERIFY(lines.contains(QStringLiteral("red prompt$")));
    const qsizetype note = lines.indexOf(QStringLiteral(" Restored history"));
    QVERIFY(note > lines.indexOf(QStringLiteral("red prompt$")));
    QCOMPARE(lines.last(), QStringLiteral("new$"));
    QVERIFY(replies.isEmpty());

    // Restored again: the first restore's note is gone, the new one is the
    // only one, and a line that merely reads like it stays.
    (*fresh)->write("\r\n Restored history \r\n");
    auto again = VtTerminal::create(20, 3, {});
    QVERIFY(again.has_value());
    (*again)->restoreHistory((*fresh)->historyText(100), QStringLiteral("Restored later"));
    const QStringList twice = (*again)->plainText(true).value_or(QString()).split(QLatin1Char('\n'));
    QCOMPARE(twice.count(QStringLiteral(" Restored history")), 1);
    QCOMPARE(twice.count(QStringLiteral(" Restored later")), 1);
    QVERIFY(twice.contains(QStringLiteral("new$")));
    QVERIFY(twice.indexOf(QStringLiteral(" Restored later")) > twice.indexOf(QStringLiteral(" Restored history")));

    // Nothing saved: nothing shown, not even the note.
    auto empty = VtTerminal::create(20, 3, {});
    QVERIFY(empty.has_value());
    (*empty)->restoreHistory("  \r\n", QStringLiteral("Restored history"));
    QVERIFY((*empty)->plainText(true).value_or(QString()).isEmpty());
}

QTEST_GUILESS_MAIN(TestVtTerminal)
#include "test_vt_terminal.moc"
