// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/layout.h"

#include <QJsonArray>
#include <QTest>

#include <utility>

using namespace matute::protocol;

class TestLayout : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void splitLeafCreatesSplit();
    void splitSameOrientationAddsSibling();
    void splitOtherOrientationNests();
    void splitMissingPaneFails();
    void splitBeforeGoesFirst();
    void withinLimitsMatchesTheParser();
    void removeLastPaneEmptiesTree();
    void removeCollapsesSingleChild();
    void removeMergesSameOrientation();
    void removeRedistributesRatios();
    void setRatiosValidates();
    void resetRatiosUseDefaultsWhileTheyFit();
    void jsonRoundTrip();
    void jsonRejectsBadInput_data();
    void jsonRejectsBadInput();
    void jsonRejectsDeepNesting();
    void templateRoundTrip();
    void templateRejectsBadInput();
};

static bool near(double a, double b)
{
    return std::abs(a - b) < 1e-9;
}

void TestLayout::templateRoundTrip()
{
    LayoutTemplate editor;
    editor.command = QStringLiteral("nvim .");
    editor.focus = true;
    LayoutTemplate logs;
    logs.cwd = QStringLiteral("log");
    LayoutTemplate row;
    row.orientation = Orientation::Horizontal;
    row.children = {LayoutTemplate{}, logs};
    row.ratios = {0.5, 0.5};
    LayoutTemplate root;
    root.orientation = Orientation::Vertical;
    root.children = {editor, row};
    root.ratios = {0.6, 0.4};

    auto parsed = layoutTemplateFromJson(toJson(root));
    QVERIFY2(parsed, parsed ? "" : qPrintable(parsed.error()));
    QCOMPARE(*parsed, root);

    // Ratios are rescaled to sum 1.
    QJsonObject scaled = toJson(row);
    scaled.insert(QStringLiteral("ratios"), QJsonArray{2.0, 6.0});
    parsed = layoutTemplateFromJson(scaled);
    QVERIFY(parsed);
    QVERIFY(near(parsed->ratios.at(0), 0.25) && near(parsed->ratios.at(1), 0.75));
}

void TestLayout::templateRejectsBadInput()
{
    const QJsonObject pane{{QStringLiteral("type"), QStringLiteral("pane")}};

    const auto split = [](QJsonArray children, QJsonArray ratios) {
        return QJsonObject{
            {QStringLiteral("type"), QStringLiteral("split")},
            {QStringLiteral("orientation"), QStringLiteral("horizontal")},
            {QStringLiteral("children"), children},
            {QStringLiteral("ratios"), ratios},
        };
    };

    QVERIFY(layoutTemplateFromJson(pane));
    QVERIFY(!layoutTemplateFromJson(QJsonObject{{QStringLiteral("type"), QStringLiteral("tab")}}));
    QVERIFY(!layoutTemplateFromJson(split({pane}, {1.0})));
    QVERIFY(!layoutTemplateFromJson(split({pane, pane}, {1.0})));
    QVERIFY(!layoutTemplateFromJson(split({pane, pane}, {1.0, 0.0})));
    QVERIFY(!layoutTemplateFromJson(split({pane, pane}, {1.0, QStringLiteral("x")})));

    // Wrong field types, an overlong command, two focused panes.
    QJsonObject badCwd = pane;
    badCwd.insert(QStringLiteral("cwd"), 5);
    QVERIFY(!layoutTemplateFromJson(badCwd));
    QJsonObject longCommand = pane;
    longCommand.insert(QStringLiteral("command"), QString(kMaxTemplateText + 1, QLatin1Char('x')));
    QVERIFY(!layoutTemplateFromJson(longCommand));
    QJsonObject focused = pane;
    focused.insert(QStringLiteral("focus"), true);
    QVERIFY(layoutTemplateFromJson(split({focused, pane}, {1.0, 1.0})));
    QVERIFY(!layoutTemplateFromJson(split({focused, focused}, {1.0, 1.0})));

    // Too many panes, too deep.
    QJsonArray many;
    QJsonArray ratios;

    for (int i = 0; i <= kMaxTemplatePanes; ++i) {
        many.append(pane);
        ratios.append(1.0);
    }

    QVERIFY(!layoutTemplateFromJson(split(many, ratios)));
    QJsonObject deep = pane;

    for (int i = 0; i <= kMaxTemplateDepth; ++i) {
        deep = split({deep, pane}, {1.0, 1.0});
    }

    QVERIFY(!layoutTemplateFromJson(deep));
}

void TestLayout::splitLeafCreatesSplit()
{
    LayoutNode root = LayoutNode::leaf(1);
    QVERIFY(splitPane(root, 1, 2, Orientation::Horizontal, 100));
    QVERIFY(!root.isLeaf());
    QCOMPARE(root.id, 100U);
    QCOMPARE(root.orientation, Orientation::Horizontal);
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{1, 2}));
    QVERIFY(near(root.ratios[0], 0.5) && near(root.ratios[1], 0.5));
}

void TestLayout::splitSameOrientationAddsSibling()
{
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    QVERIFY(splitPane(root, 1, 3, Orientation::Horizontal, 101));
    QCOMPARE(root.children.size(), 3U);
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{1, 3, 2}));
    QVERIFY(near(root.ratios[0], 0.25) && near(root.ratios[1], 0.25) && near(root.ratios[2], 0.5));
}

void TestLayout::splitOtherOrientationNests()
{
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    QVERIFY(splitPane(root, 2, 3, Orientation::Vertical, 101));
    QCOMPARE(root.children.size(), 2U);
    QVERIFY(root.children[0].isLeaf());
    const LayoutNode& nested = root.children[1];
    QCOMPARE(nested.id, 101U);
    QCOMPARE(nested.orientation, Orientation::Vertical);
    QCOMPARE(panesInOrder(nested), (std::vector<PaneId>{2, 3}));
}

// before = true: the new pane lands left of / above the target, both when
// a new split is made and when it joins a split of the same orientation.
void TestLayout::splitBeforeGoesFirst()
{
    LayoutNode root = LayoutNode::leaf(1);
    QVERIFY(splitPane(root, 1, 2, Orientation::Vertical, 100, true));
    QCOMPARE(root.orientation, Orientation::Vertical);
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{2, 1}));
    QVERIFY(near(root.ratios[0], 0.5) && near(root.ratios[1], 0.5));

    QVERIFY(splitPane(root, 1, 3, Orientation::Vertical, 101, true));
    QCOMPARE(root.children.size(), 3U);
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{2, 3, 1}));
    QVERIFY(near(root.ratios[0], 0.5) && near(root.ratios[1], 0.25) && near(root.ratios[2], 0.25));

    QVERIFY(splitPane(root, 2, 4, Orientation::Horizontal, 102, true));
    const LayoutNode& nested = root.children[0];
    QCOMPARE(nested.id, 102U);
    QCOMPARE(panesInOrder(nested), (std::vector<PaneId>{4, 2}));
}

void TestLayout::splitMissingPaneFails()
{
    LayoutNode root = LayoutNode::leaf(1);
    QVERIFY(!splitPane(root, 9, 2, Orientation::Horizontal, 100));
    QCOMPARE(root, LayoutNode::leaf(1));
}

void TestLayout::withinLimitsMatchesTheParser()
{
    // Alternating splits nest one level each; the parser takes depth 32.
    LayoutNode deep = LayoutNode::leaf(1);
    PaneId next = 2;

    while (withinLimits(deep)) {
        const Orientation orientation = next % 2 == 0 ? Orientation::Horizontal : Orientation::Vertical;
        QVERIFY(splitPane(deep, next - 1, next, orientation, 1000 + next));
        ++next;
    }

    QVERIFY(!layoutNodeFromJson(toJson(deep)));

    // One split too wide is rejected too; one at the limit is accepted.
    LayoutNode wide = LayoutNode::leaf(1);

    for (PaneId pane = 2; std::cmp_less_equal(pane, kMaxSplitChildren); ++pane) {
        splitPane(wide, pane - 1, pane, Orientation::Horizontal, 100);
    }

    QVERIFY(withinLimits(wide));
    QVERIFY(layoutNodeFromJson(toJson(wide)));
    splitPane(wide, 1, 999, Orientation::Horizontal, 100);
    QVERIFY(!withinLimits(wide));
    QVERIFY(!layoutNodeFromJson(toJson(wide)));
}

void TestLayout::removeLastPaneEmptiesTree()
{
    LayoutNode root = LayoutNode::leaf(1);
    QCOMPARE(removePane(root, 2), RemoveResult::NotFound);
    QCOMPARE(removePane(root, 1), RemoveResult::Empty);
}

void TestLayout::removeCollapsesSingleChild()
{
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    QCOMPARE(removePane(root, 1), RemoveResult::Removed);
    QVERIFY(root.isLeaf());
    QCOMPARE(root.pane, 2U);
}

void TestLayout::removeMergesSameOrientation()
{
    // H[1, V[2, H[3, 4]]] — removing 2 leaves H[1, H[3, 4]], merged to H[1, 3, 4].
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    splitPane(root, 2, 3, Orientation::Vertical, 101);
    splitPane(root, 3, 4, Orientation::Horizontal, 102);
    QCOMPARE(removePane(root, 2), RemoveResult::Removed);
    QCOMPARE(root.orientation, Orientation::Horizontal);
    QCOMPARE(root.children.size(), 3U);
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{1, 3, 4}));
    QVERIFY(near(root.ratios[0], 0.5) && near(root.ratios[1], 0.25) && near(root.ratios[2], 0.25));

    for (const LayoutNode& child : root.children) {
        QVERIFY(child.isLeaf());
    }
}

void TestLayout::removeRedistributesRatios()
{
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    splitPane(root, 2, 3, Orientation::Horizontal, 101);

    // Ratios are now 0.5, 0.25, 0.25.
    QCOMPARE(removePane(root, 1), RemoveResult::Removed);
    QVERIFY(near(root.ratios[0], 0.5) && near(root.ratios[1], 0.5));
}

void TestLayout::setRatiosValidates()
{
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    QVERIFY(setRatios(root, 100, {3.0, 1.0}));
    QVERIFY(near(root.ratios[0], 0.75));
    QVERIFY(!setRatios(root, 100, {1.0}));
    QVERIFY(!setRatios(root, 100, {1.0, -1.0}));
    QVERIFY(!setRatios(root, 100, {1.0, std::numeric_limits<double>::infinity()}));
    QVERIFY(!setRatios(root, 999, {1.0, 1.0}));
}

void TestLayout::resetRatiosUseDefaultsWhileTheyFit()
{
    // A plain split resets to equal shares.
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Horizontal, 100);
    QVERIFY(setRatios(root, 100, {3.0, 1.0}));
    QCOMPARE(resetRatios(root, 100), (std::vector<double>{0.5, 0.5}));
    QVERIFY(!resetRatios(root, 999));

    // A layout's split goes back to its shares, also through JSON...
    root.defaultRatios = {0.7, 0.3};
    auto parsed = layoutNodeFromJson(toJson(root));

    if (!parsed) {
        QFAIL(qPrintable(parsed.error()));
    }

    QCOMPARE(parsed->defaultRatios, (std::vector<double>{0.7, 0.3}));
    QCOMPARE(resetRatios(*parsed, 100), (std::vector<double>{0.7, 0.3}));

    // ...until its children change: then equal shares.
    QVERIFY(splitPane(root, 2, 3, Orientation::Horizontal, 101));
    QVERIFY(root.defaultRatios.empty());
    QCOMPARE(resetRatios(root, 100)->size(), std::size_t{3});
    QVERIFY(near(resetRatios(root, 100)->front(), 1.0 / 3.0));
    QVERIFY(!toJson(root).contains(QStringLiteral("default_ratios")));

    // Removing a pane clears them too.
    root.defaultRatios = {0.5, 0.25, 0.25};
    QCOMPARE(removePane(root, 3), RemoveResult::Removed);
    QVERIFY(root.defaultRatios.empty());
}

void TestLayout::jsonRoundTrip()
{
    Layout layout;
    TabLayout tab;
    tab.id = 5;
    tab.name = QStringLiteral("vim");
    tab.focusedPane = 2;
    tab.root = LayoutNode::leaf(1);
    splitPane(tab.root, 1, 2, Orientation::Vertical, 7);
    layout.tabs.push_back(tab);
    layout.activeTab = 5;

    auto parsed = layoutFromJson(toJson(layout));
    // Don't use QVERIFY2 here: its message is evaluated even on success, and
    // error() on an expected that holds a value is undefined behavior.
    if (!parsed) {
        QFAIL(qPrintable(parsed.error()));
    }

    QCOMPARE(*parsed, layout);
}

void TestLayout::jsonRejectsBadInput_data()
{
    QTest::addColumn<QJsonObject>("node");

    QTest::newRow("unknown type") << QJsonObject{{QStringLiteral("type"), QStringLiteral("blob")}};
    QTest::newRow("pane without id") << QJsonObject{{QStringLiteral("type"), QStringLiteral("pane")}};
    QTest::newRow("pane id zero") << QJsonObject{{QStringLiteral("type"), QStringLiteral("pane")}, {QStringLiteral("pane"), 0}};

    const QJsonObject leaf{{QStringLiteral("type"), QStringLiteral("pane")}, {QStringLiteral("pane"), 1}};

    QTest::newRow("one child") << QJsonObject{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("orientation"), QStringLiteral("horizontal")},
        {QStringLiteral("children"), QJsonArray{leaf}},
        {QStringLiteral("ratios"), QJsonArray{1.0}},
    };

    QTest::newRow("ratio count mismatch") << QJsonObject{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("orientation"), QStringLiteral("horizontal")},
        {QStringLiteral("children"), QJsonArray{leaf, leaf}},
        {QStringLiteral("ratios"), QJsonArray{1.0}},
    };

    QTest::newRow("negative ratio") << QJsonObject{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("orientation"), QStringLiteral("vertical")},
        {QStringLiteral("children"), QJsonArray{leaf, leaf}},
        {QStringLiteral("ratios"), QJsonArray{1.0, -1.0}},
    };

    QTest::newRow("bad orientation") << QJsonObject{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("id"), 1},
        {QStringLiteral("orientation"), QStringLiteral("diagonal")},
        {QStringLiteral("children"), QJsonArray{leaf, leaf}},
        {QStringLiteral("ratios"), QJsonArray{1.0, 1.0}},
    };
}

void TestLayout::jsonRejectsBadInput()
{
    QFETCH(QJsonObject, node);
    QVERIFY(!layoutNodeFromJson(node).has_value());
}

void TestLayout::jsonRejectsDeepNesting()
{
    QJsonObject node{{QStringLiteral("type"), QStringLiteral("pane")}, {QStringLiteral("pane"), 1}};

    for (int i = 0; i < 100; ++i) {
        node = QJsonObject{
            {QStringLiteral("type"), QStringLiteral("split")},
            {QStringLiteral("id"), i + 1},
            {QStringLiteral("orientation"), QStringLiteral("horizontal")},
            {QStringLiteral("children"), QJsonArray{node, QJsonObject{{QStringLiteral("type"), QStringLiteral("pane")}, {QStringLiteral("pane"), 2}}}},
            {QStringLiteral("ratios"), QJsonArray{1.0, 1.0}},
        };
    }

    QVERIFY(!layoutNodeFromJson(node).has_value());
}

QTEST_GUILESS_MAIN(TestLayout)
#include "test_layout.moc"
