// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/session.h"
#include "daemon/session_store.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

using namespace matute::daemon;
using matute::protocol::LayoutTemplate;
using matute::protocol::Orientation;

// The session file's format (the daemon restart itself: test_integration
// sessionRestore).
class TestSessionStore : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void roundTrip();
    void keepsTabsBiggerThanALayoutTemplate();
    void skipsBrokenTabs();
    void rejectsUnusableFiles();
    void historyNames();
    void subtabs();
    void unreadableFileIsSetAside();
};

static LayoutTemplate pane(const QString& cwd, bool focus = false)
{
    LayoutTemplate out;
    out.cwd = cwd;
    out.focus = focus;
    return out;
}

static LayoutTemplate split(Orientation orientation, std::vector<LayoutTemplate> children, std::vector<double> ratios)
{
    LayoutTemplate out;
    out.orientation = orientation;
    out.children = std::move(children);
    out.ratios = std::move(ratios);
    return out;
}

// The file's JSON with its tab list replaced.
static QByteArray withTabs(const QJsonArray& tabs, int activeTab = 0)
{
    const QJsonObject root{
        {QStringLiteral("version"), kSessionFileVersion},
        {QStringLiteral("active_tab"), activeTab},
        {QStringLiteral("tabs"), tabs},
    };

    return QJsonDocument(root).toJson();
}

void TestSessionStore::roundTrip()
{
    LayoutTemplate exec = pane(QStringLiteral("/srv/app"));
    exec.command = QStringLiteral("make watch\nsecond line");
    exec.exec = true;
    exec.hold = true;
    SavedSession session;
    session.activeTab = 1;

    session.tabs = {
        SavedTab{.name = QStringLiteral("\U0001F680 deploy ñ"), .color = QStringLiteral("orange"), .icon = QStringLiteral("\uF135"), .background = QStringLiteral("mist"), .layout = pane(QStringLiteral("/home/me/code"), true)},
        SavedTab{
            .name = QString(),
            .layout = split(Orientation::Vertical, {pane(QStringLiteral("/tmp"), true), exec}, {0.25, 0.75}),
        },
    };

    const auto parsed = parseSession(serializeSession(session));
    QVERIFY2(parsed.has_value(), qPrintable(parsed ? QString() : parsed.error()));
    QCOMPARE(*parsed, session);

    // No tabs is a session too (everything was closed by hand).
    const auto empty = parseSession(serializeSession(SavedSession{}));
    QVERIFY(empty.has_value());
    QVERIFY(empty->tabs.empty());
}

void TestSessionStore::keepsTabsBiggerThanALayoutTemplate()
{
    // Splitting by hand goes past what tab.create accepts for a layout
    // (16 panes, 8 levels); such a tab still has to come back.
    std::vector<LayoutTemplate> row;
    row.reserve(40);

    for (int i = 0; i < 40; ++i) {
        row.push_back(pane(QStringLiteral("/row/%1").arg(i), i == 7));
    }

    LayoutTemplate deep = split(Orientation::Horizontal, row, std::vector<double>(row.size(), 1.0 / 40));

    for (int level = 0; level < 20; ++level) {
        const Orientation orientation = level % 2 == 0 ? Orientation::Vertical : Orientation::Horizontal;
        deep = split(orientation, {pane(QStringLiteral("/level/%1").arg(level)), deep}, {0.5, 0.5});
    }

    QVERIFY(!matute::protocol::layoutTemplateFromJson(matute::protocol::toJson(deep)).has_value());
    SavedSession session;
    session.tabs = {SavedTab{.name = QStringLiteral("big"), .layout = deep}};
    const auto parsed = parseSession(serializeSession(session));
    QVERIFY2(parsed.has_value(), qPrintable(parsed ? QString() : parsed.error()));
    QCOMPARE(parsed->tabs.size(), std::size_t{1});
    QCOMPARE(parsed->tabs.front().layout.children.size(), std::size_t{2});
    QCOMPARE(parsed->skippedTabs, std::size_t{0});
}

void TestSessionStore::skipsBrokenTabs()
{
    const QJsonObject good{{QStringLiteral("type"), QStringLiteral("pane")}, {QStringLiteral("cwd"), QStringLiteral("/ok")}};
    const QJsonObject noChildren{{QStringLiteral("type"), QStringLiteral("split")}, {QStringLiteral("orientation"), QStringLiteral("vertical")}};

    const QJsonArray tabs{
        QJsonObject{{QStringLiteral("name"), QStringLiteral("first")}, {QStringLiteral("layout"), good}},
        QJsonObject{{QStringLiteral("name"), QStringLiteral("broken")}, {QStringLiteral("layout"), noChildren}},
        QJsonValue(42),
        QJsonObject{{QStringLiteral("name"), 7}, {QStringLiteral("layout"), good}},
        QJsonObject{{QStringLiteral("name"), QStringLiteral("last")}, {QStringLiteral("layout"), good}},
    };

    // The active tab is the last one: its index moves up by the three skipped.
    const auto parsed = parseSession(withTabs(tabs, 4));
    QVERIFY2(parsed.has_value(), qPrintable(parsed ? QString() : parsed.error()));
    QCOMPARE(parsed->tabs.size(), std::size_t{2});
    QCOMPARE(parsed->skippedTabs, std::size_t{3});
    QCOMPARE(parsed->tabs.at(0).name, QStringLiteral("first"));
    QCOMPARE(parsed->tabs.at(1).name, QStringLiteral("last"));
    QCOMPARE(parsed->activeTab, std::size_t{1});

    // An active tab that was skipped, or an index out of range: the first.
    QCOMPARE(parseSession(withTabs(tabs, 1))->activeTab, std::size_t{0});
    QCOMPARE(parseSession(withTabs(tabs, 99))->activeTab, std::size_t{0});
    QCOMPARE(parseSession(withTabs(tabs, -3))->activeTab, std::size_t{0});

    // An unknown color (or one that isn't a string) keeps the tab, automatic.
    const QJsonArray colored{
        QJsonObject{{QStringLiteral("color"), QStringLiteral("blue")}, {QStringLiteral("layout"), good}},
        QJsonObject{{QStringLiteral("color"), QStringLiteral("chartreuse")}, {QStringLiteral("layout"), good}},
        QJsonObject{{QStringLiteral("color"), 3}, {QStringLiteral("layout"), good}},
    };

    const auto withColors = parseSession(withTabs(colored, 0));
    QVERIFY(withColors.has_value());
    QCOMPARE(withColors->tabs.size(), std::size_t{3});
    QCOMPARE(withColors->tabs.at(0).color, QStringLiteral("blue"));
    QVERIFY(withColors->tabs.at(1).color.isEmpty());
    QVERIFY(withColors->tabs.at(2).color.isEmpty());
}

void TestSessionStore::rejectsUnusableFiles()
{
    QVERIFY(!parseSession(QByteArray()).has_value());
    QVERIFY(!parseSession(QByteArrayLiteral("not json {")).has_value());
    QVERIFY(!parseSession(QByteArrayLiteral("[1, 2]")).has_value());
    QVERIFY(!parseSession(QByteArrayLiteral("{\"tabs\": []}")).has_value());
    QVERIFY(!parseSession(QByteArrayLiteral("{\"version\": 1, \"tabs\": {}}")).has_value());
    QVERIFY(!parseSession(QByteArrayLiteral("{\"version\": 0, \"tabs\": []}")).has_value());

    // A newer format is left alone rather than half understood.
    const auto newer = parseSession(QByteArrayLiteral("{\"version\": 999, \"tabs\": []}"));
    QVERIFY(!newer.has_value());
    QVERIFY(newer.error().contains(QStringLiteral("newer")));
    QVERIFY(parseSession(QByteArrayLiteral("{\"version\": 1, \"tabs\": []}")).has_value());
}

void TestSessionStore::historyNames()
{
    QCOMPARE(historyFileName(12), QStringLiteral("pane-12.vt"));
    QVERIFY(isHistoryFileName(QStringLiteral("pane-12.vt")));

    // Never a path, and nothing but our own names.
    QVERIFY(!isHistoryFileName(QStringLiteral("../pane-12.vt")));
    QVERIFY(!isHistoryFileName(QStringLiteral("pane-12.vt/x")));
    QVERIFY(!isHistoryFileName(QStringLiteral("pane-.vt")));
    QVERIFY(!isHistoryFileName(QStringLiteral("pane-12.vt\n")));
    QVERIFY(!isHistoryFileName(QStringLiteral("/etc/passwd")));
    QVERIFY(!isHistoryFileName(QString()));

    // The names of a tab's panes round-trip, in order.
    SavedSession session;

    session.tabs.push_back(SavedTab{
        .name = {},
        .layout = split(Orientation::Horizontal, {pane(QStringLiteral("/a"), true), pane(QStringLiteral("/b"))}, {0.5, 0.5}),
        .history = {QStringLiteral("pane-1.vt"), QStringLiteral("pane-2.vt")},
    });

    const auto parsed = parseSession(serializeSession(session));
    QVERIFY2(parsed.has_value(), parsed ? "" : qPrintable(parsed.error()));
    QCOMPARE(*parsed, session);

    // A name that isn't ours is dropped (its pane restores without text);
    // the tab and the other pane's history stay.
    QJsonObject tab = QJsonDocument::fromJson(serializeSession(session)).object().value(QLatin1String("tabs")).toArray().at(0).toObject();
    tab.insert(QStringLiteral("history"), QJsonArray{QStringLiteral("../../secret"), QStringLiteral("pane-2.vt")});
    const auto tampered = parseSession(withTabs(QJsonArray{tab}));
    QVERIFY(tampered.has_value());
    QCOMPARE(tampered->tabs.size(), std::size_t{1});
    QCOMPARE(tampered->tabs.front().history, (QStringList{QString(), QStringLiteral("pane-2.vt")}));

    // Without the key (files written before 1.8, or with the setting off): none.
    tab.remove(QStringLiteral("history"));
    const auto plain = parseSession(withTabs(QJsonArray{tab}));
    QVERIFY(plain.has_value());
    QVERIFY(plain->tabs.front().history.isEmpty());
}

// Subtabs are saved as such, after the tab they belong to; one whose tab
// can't be read stands in for it.
void TestSessionStore::subtabs()
{
    SavedSession session;
    session.tabs.push_back(SavedTab{.name = QStringLiteral("project"), .layout = pane(QStringLiteral("/a"))});
    session.tabs.push_back(SavedTab{.name = {}, .layout = pane(QStringLiteral("/b")), .subtab = true});
    session.tabs.push_back(SavedTab{.name = {}, .layout = pane(QStringLiteral("/c"))});
    const QByteArray text = serializeSession(session);
    const auto parsed = parseSession(text);
    QVERIFY(parsed.has_value());
    QCOMPARE(*parsed, session);

    // Only subtabs carry the key.
    const QJsonArray saved = QJsonDocument::fromJson(text).object().value(QLatin1String("tabs")).toArray();
    QVERIFY(!saved.at(0).toObject().contains(QLatin1String("subtab")));
    QVERIFY(saved.at(1).toObject().value(QLatin1String("subtab")).toBool());

    // A folded group is marked on its tab, and only there: a subtab that
    // says so is read as any other.
    QVERIFY(!saved.at(0).toObject().contains(QLatin1String("collapsed")));
    SavedSession folded = session;
    folded.tabs.at(0).collapsed = true;
    QCOMPARE(parseSession(serializeSession(folded)), folded);
    folded.tabs.at(1).collapsed = true;
    const auto unfolded = parseSession(serializeSession(folded));
    QVERIFY(unfolded.has_value());
    QVERIFY(unfolded->tabs.at(0).collapsed);
    QVERIFY(!unfolded->tabs.at(1).collapsed);

    // A folded group whose subtabs can't be read comes back as a tab alone,
    // which has nothing to fold.
    const QJsonObject unreadable{{QStringLiteral("type"), QStringLiteral("split")}};

    const QJsonArray emptied{
        QJsonObject{{QStringLiteral("collapsed"), true}, {QStringLiteral("layout"), matute::protocol::toJson(pane(QStringLiteral("/a")))}},
        QJsonObject{{QStringLiteral("subtab"), true}, {QStringLiteral("layout"), unreadable}},
        QJsonObject{{QStringLiteral("layout"), matute::protocol::toJson(pane(QStringLiteral("/c")))}},
    };

    const auto alone = parseSession(withTabs(emptied, 0));
    QVERIFY(alone.has_value());
    QCOMPARE(alone->tabs.size(), std::size_t{2});
    QCOMPARE(alone->skippedTabs, std::size_t{1});
    QVERIFY(!alone->tabs.at(0).collapsed);

    const QJsonObject good{{QStringLiteral("layout"), matute::protocol::toJson(pane(QStringLiteral("/a")))}};
    QJsonObject sub = good;
    sub.insert(QStringLiteral("subtab"), true);
    const QJsonObject broken{{QStringLiteral("layout"), QStringLiteral("nope")}};

    const auto flags = [](const QByteArray& file) {
        const auto read = parseSession(file);
        std::vector<bool> out;

        for (const SavedTab& tab : read ? read->tabs : std::vector<SavedTab>{}) {
            out.push_back(tab.subtab);
        }

        return out;
    };

    // The file starts with a subtab; the tab of two subtabs is broken (the
    // first heads the group, the second stays under it); a broken subtab
    // leaves its group alone.
    QCOMPARE(flags(withTabs({sub, sub})), (std::vector<bool>{false, true}));
    QCOMPARE(flags(withTabs({good, broken, sub, sub})), (std::vector<bool>{false, false, true}));
    QJsonObject brokenSub = broken;
    brokenSub.insert(QStringLiteral("subtab"), true);
    QCOMPARE(flags(withTabs({good, brokenSub, sub})), (std::vector<bool>{false, true}));
}

// A session file the daemon can't read is moved aside (".bad") instead of
// being replaced unseen by the next write.
void TestSessionStore::unreadableFileIsSetAside()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("session.json"));
    const QByteArray saved = withTabs({QJsonObject{{QStringLiteral("layout"), QJsonObject{}}}});
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(saved), saved.size());
    file.close();
    QVERIFY(file.setPermissions(QFileDevice::Permissions()));

    if (QFile probe(path); probe.open(QIODevice::ReadOnly)) {
        QSKIP("the file stays readable (running as root)");
    }

    Session session(dir.filePath(QStringLiteral("unused.sock")));
    SessionStore store(session, path);
    store.setEnabled(true);
    store.restoreOnce();

    // Writes the (empty) session now.
    store.finish();

    QFile aside(path + QStringLiteral(".bad"));
    QVERIFY(aside.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    QVERIFY(aside.open(QIODevice::ReadOnly));
    QCOMPARE(aside.readAll(), saved);

    QFile written(path);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const auto parsed = parseSession(written.readAll());
    QVERIFY(parsed.has_value());
    QVERIFY(parsed->tabs.empty());
}

QTEST_GUILESS_MAIN(TestSessionStore)
#include "test_session_store.moc"
