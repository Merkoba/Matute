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
    void removeKeepsMergedSplitsWithinLimits();
    void removeRedistributesRatios();
    void removeGivesShareBackToOrigin();
    void swapTradesPlaces();
    void setRatiosValidates();
    void resetRatiosUseDefaultsWhileTheyFit();
    void defaultRatiosSurviveAddedPanes();
    void normalizeMergesDefaultRatios();
    void jsonRoundTrip();
    void jsonTabColor();
    void jsonTabIcon();
    void jsonTabParent();
    void moveTabAmongSiblingsKeepsGroups();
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
    logs.command = QStringLiteral("cd x\ntail -f y");
    logs.exec = true;
    logs.hold = true;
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
    QJsonObject badExec = pane;
    badExec.insert(QStringLiteral("exec"), QStringLiteral("yes"));
    QVERIFY(!layoutTemplateFromJson(badExec));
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

// Closing the pane that kept two wide splits of one orientation apart must
// not merge them into a split the parsers reject.
void TestLayout::removeKeepsMergedSplitsWithinLimits()
{
    // H[1, 2..40] with pane 1 turned into V[H[1, 101..139], 200].
    LayoutNode root = LayoutNode::leaf(1);

    for (PaneId pane = 2; pane <= 40; ++pane) {
        QVERIFY(splitPane(root, pane - 1, pane, Orientation::Horizontal, 1000));
    }

    QVERIFY(splitPane(root, 1, 200, Orientation::Vertical, 1001));
    QVERIFY(splitPane(root, 1, 101, Orientation::Horizontal, 1002));

    for (PaneId pane = 102; pane <= 139; ++pane) {
        QVERIFY(splitPane(root, pane - 1, pane, Orientation::Horizontal, 1002));
    }

    QVERIFY(withinLimits(root));
    QCOMPARE(removePane(root, 200), RemoveResult::Removed);
    QCOMPARE(panesInOrder(root).size(), std::size_t{79});
    QVERIFY(withinLimits(root));
    QVERIFY(layoutNodeFromJson(toJson(root)));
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
    // Panes not split from each other (a template's) share the space out.
    LayoutNode root;
    root.id = 100;
    root.orientation = Orientation::Horizontal;
    root.children = {LayoutNode::leaf(1), LayoutNode::leaf(2), LayoutNode::leaf(3)};
    root.ratios = {0.5, 0.25, 0.25};
    QCOMPARE(removePane(root, 1), RemoveResult::Removed);
    QVERIFY(near(root.ratios[0], 0.5) && near(root.ratios[1], 0.5));
}

void TestLayout::removeGivesShareBackToOrigin()
{
    // "editor:80 / rest": split up from the editor, close it: back to 80/20.
    LayoutNode root;
    root.id = 100;
    root.orientation = Orientation::Vertical;
    root.children = {LayoutNode::leaf(1), LayoutNode::leaf(2)};
    root.ratios = {0.8, 0.2};
    QVERIFY(splitPane(root, 1, 3, Orientation::Vertical, 101, true));
    QVERIFY(near(root.ratios[0], 0.4) && near(root.ratios[1], 0.4) && near(root.ratios[2], 0.2));
    QCOMPARE(removePane(root, 3), RemoveResult::Removed);
    QVERIFY(near(root.ratios[0], 0.8) && near(root.ratios[1], 0.2));

    // Closing the original instead: the pane split off it takes its space.
    QVERIFY(splitPane(root, 1, 4, Orientation::Vertical, 102));
    QCOMPARE(removePane(root, 1), RemoveResult::Removed);
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{4, 2}));
    QVERIFY(near(root.ratios[0], 0.8) && near(root.ratios[1], 0.2));
    QCOMPARE(root.children[0].splitFrom, PaneId{0});

    // A chain 4 -> 5 -> 6 closed in reverse order restores each step.
    QVERIFY(splitPane(root, 4, 5, Orientation::Vertical, 103));
    QVERIFY(splitPane(root, 5, 6, Orientation::Vertical, 104));
    QCOMPARE(removePane(root, 6), RemoveResult::Removed);
    QVERIFY(near(root.ratios[0], 0.4) && near(root.ratios[1], 0.4) && near(root.ratios[2], 0.2));
    QCOMPARE(removePane(root, 5), RemoveResult::Removed);
    QVERIFY(near(root.ratios[0], 0.8) && near(root.ratios[1], 0.2));

    // The origin since split the other way: its child split gets the share.
    QVERIFY(splitPane(root, 4, 7, Orientation::Vertical, 105));
    QVERIFY(splitPane(root, 4, 8, Orientation::Horizontal, 106));
    QCOMPARE(removePane(root, 7), RemoveResult::Removed);
    QCOMPARE(root.children.size(), std::size_t{2});
    QVERIFY(!root.children[0].isLeaf());
    QVERIFY(near(root.ratios[0], 0.8) && near(root.ratios[1], 0.2));
}

void TestLayout::swapTradesPlaces()
{
    // 1 | (2 / 3) at 70/30: swapping 1 and 3 keeps every size.
    LayoutNode root = LayoutNode::leaf(1);
    QVERIFY(splitPane(root, 1, 2, Orientation::Horizontal, 100));
    QVERIFY(splitPane(root, 2, 3, Orientation::Vertical, 101));
    QVERIFY(setRatios(root, 100, {0.7, 0.3}));
    QVERIFY(swapPanes(root, 1, root, 3));
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{3, 2, 1}));
    QVERIFY(near(root.ratios.at(0), 0.7));
    QCOMPARE(root.children.at(1).id, NodeId{101});

    // Pane 3 was split from 2; having moved, closing it no longer hands its
    // space to 2 alone, and nothing still points at the swapped panes.
    QCOMPARE(root.children.at(0).splitFrom, PaneId{0});
    QCOMPARE(root.children.at(1).children.at(0).splitFrom, PaneId{0});
    QCOMPARE(root.children.at(1).children.at(1).splitFrom, PaneId{0});

    // Between two tabs' trees.
    LayoutNode other = LayoutNode::leaf(9);
    QVERIFY(swapPanes(root, 2, other, 9));
    QCOMPARE(panesInOrder(root), (std::vector<PaneId>{3, 9, 1}));
    QCOMPARE(other.pane, PaneId{2});

    // A pane that isn't where it is said to be, or itself: nothing changes.
    const LayoutNode before = root;
    QVERIFY(!swapPanes(root, 2, other, 9));
    QVERIFY(!swapPanes(root, 3, root, 3));
    QVERIFY(!swapPanes(root, 3, root, 77));
    QCOMPARE(root, before);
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

    // Unusable defaults are dropped, never rejected: negative or all zero.
    QJsonObject json = toJson(root);
    json.insert(QStringLiteral("default_ratios"), QJsonArray{0.5, -1.0});
    QVERIFY(layoutNodeFromJson(json)->defaultRatios.empty());
    json.insert(QStringLiteral("default_ratios"), QJsonArray{0.0, 0.0});
    QVERIFY(layoutNodeFromJson(json)->defaultRatios.empty());
}

void TestLayout::defaultRatiosSurviveAddedPanes()
{
    // "editor:80 / rest": a stacked template split.
    LayoutNode root = LayoutNode::leaf(1);
    splitPane(root, 1, 2, Orientation::Vertical, 100);
    root.defaultRatios = {0.8, 0.2};

    // Splitting up from the editor adds a sibling marked as added (0).
    QVERIFY(splitPane(root, 1, 3, Orientation::Vertical, 101, true));
    QCOMPARE(root.defaultRatios, (std::vector<double>{0.0, 0.8, 0.2}));

    // The added pane gets 1/n, the template's panes share the rest.
    const auto mixed = *resetRatios(root, 100);
    QVERIFY(near(mixed[0], 1.0 / 3.0));
    QVERIFY(near(mixed[1], 0.8 * 2.0 / 3.0));
    QVERIFY(near(mixed[2], 0.2 * 2.0 / 3.0));

    // The 0 survives JSON.
    auto parsed = layoutNodeFromJson(toJson(root));

    if (!parsed) {
        QFAIL(qPrintable(parsed.error()));
    }

    QCOMPARE(parsed->defaultRatios, (std::vector<double>{0.0, 0.8, 0.2}));

    // Closing it again restores the template's shares.
    QCOMPARE(removePane(root, 3), RemoveResult::Removed);
    QCOMPARE(root.defaultRatios, (std::vector<double>{0.8, 0.2}));
    QCOMPARE(resetRatios(root, 100), (std::vector<double>{0.8, 0.2}));

    // Closing a template pane instead keeps the other's share (rescaled).
    QVERIFY(splitPane(root, 2, 4, Orientation::Vertical, 102));
    QCOMPARE(removePane(root, 1), RemoveResult::Removed);
    QCOMPARE(root.defaultRatios, (std::vector<double>{1.0, 0.0}));
    QCOMPARE(resetRatios(root, 100), (std::vector<double>{0.5, 0.5}));

    // Once only added panes are left, the defaults are gone.
    QVERIFY(splitPane(root, 4, 5, Orientation::Vertical, 103));
    QCOMPARE(removePane(root, 2), RemoveResult::Removed);
    QVERIFY(root.defaultRatios.empty());
}

void TestLayout::normalizeMergesDefaultRatios()
{
    // A same-orientation child split folded into its parent splits the
    // parent's default share by its own defaults.
    LayoutNode inner;
    inner.id = 101;
    inner.orientation = Orientation::Horizontal;
    inner.children = {LayoutNode::leaf(2), LayoutNode::leaf(3)};
    inner.ratios = {0.5, 0.5};
    inner.defaultRatios = {0.25, 0.75};
    LayoutNode root;
    root.id = 100;
    root.orientation = Orientation::Horizontal;
    root.children = {LayoutNode::leaf(1), inner};
    root.ratios = {0.5, 0.5};
    root.defaultRatios = {0.6, 0.4};
    normalize(root);
    QCOMPARE(root.children.size(), std::size_t{3});
    QCOMPARE(root.defaultRatios.size(), std::size_t{3});
    QVERIFY(near(root.defaultRatios[0], 0.6));
    QVERIFY(near(root.defaultRatios[1], 0.1));
    QVERIFY(near(root.defaultRatios[2], 0.3));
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

    // splitFrom is daemon-side bookkeeping, left out of the JSON on purpose.
    layout.tabs[0].root.children[1].splitFrom = 0;

    QCOMPARE(*parsed, layout);
}

void TestLayout::jsonTabColor()
{
    Layout layout;
    TabLayout tab;
    tab.id = 3;
    tab.name = QStringLiteral("notes");
    tab.focusedPane = 1;
    tab.root = LayoutNode::leaf(1);
    tab.color = QStringLiteral("teal");
    layout.tabs.push_back(tab);
    layout.activeTab = 3;

    const auto parsed = layoutFromJson(toJson(layout));
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->tabs.at(0).color, QStringLiteral("teal"));

    // An automatic color is left out of the JSON.
    layout.tabs[0].color.clear();
    QVERIFY(!toJson(layout).value(QLatin1String("tabs")).toArray().at(0).toObject().contains(QLatin1String("color")));

    // A color this client doesn't know (a newer daemon's) is automatic, not an error.
    QJsonObject json = toJson(layout);
    QJsonArray tabs = json.value(QLatin1String("tabs")).toArray();
    QJsonObject first = tabs.at(0).toObject();
    first.insert(QStringLiteral("color"), QStringLiteral("chartreuse"));
    tabs.replace(0, first);
    json.insert(QStringLiteral("tabs"), tabs);
    const auto unknown = layoutFromJson(json);
    QVERIFY(unknown.has_value());
    QVERIFY(unknown->tabs.at(0).color.isEmpty());

    // Not a string at all is a broken layout.
    first.insert(QStringLiteral("color"), 5);
    tabs.replace(0, first);
    json.insert(QStringLiteral("tabs"), tabs);
    QVERIFY(!layoutFromJson(json).has_value());

    QVERIFY(isTabColor(u"blue"));
    QVERIFY(!isTabColor(u"Blue"));
}

void TestLayout::jsonTabIcon()
{
    Layout layout;
    TabLayout tab;
    tab.id = 3;
    tab.name = QStringLiteral("notes");
    tab.focusedPane = 1;
    tab.root = LayoutNode::leaf(1);
    tab.icon = QStringLiteral("\U000F0463");
    layout.tabs.push_back(tab);
    layout.activeTab = 3;

    const auto parsed = layoutFromJson(toJson(layout));
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->tabs.at(0).icon, QStringLiteral("\U000F0463"));

    // An automatic icon is left out of the JSON.
    layout.tabs[0].icon.clear();
    QVERIFY(!toJson(layout).value(QLatin1String("tabs")).toArray().at(0).toObject().contains(QLatin1String("icon")));

    // Something that isn't one character is automatic, not an error.
    QJsonObject json = toJson(layout);
    QJsonArray tabs = json.value(QLatin1String("tabs")).toArray();
    QJsonObject first = tabs.at(0).toObject();
    first.insert(QStringLiteral("icon"), QStringLiteral("md-rocket"));
    tabs.replace(0, first);
    json.insert(QStringLiteral("tabs"), tabs);
    const auto unknown = layoutFromJson(json);
    QVERIFY(unknown.has_value());
    QVERIFY(unknown->tabs.at(0).icon.isEmpty());

    // Not a string at all is a broken layout.
    first.insert(QStringLiteral("icon"), 5);
    tabs.replace(0, first);
    json.insert(QStringLiteral("tabs"), tabs);
    QVERIFY(!layoutFromJson(json).has_value());

    // A background is kept by name; "" (the GUI's own) is left out, and
    // something that isn't a name counts as none.
    first.remove(QStringLiteral("icon"));
    first.insert(QStringLiteral("background"), QStringLiteral("mist"));
    tabs.replace(0, first);
    json.insert(QStringLiteral("tabs"), tabs);
    const auto themed = layoutFromJson(json);
    QVERIFY(themed.has_value());
    QCOMPARE(themed->tabs.at(0).background, QStringLiteral("mist"));
    QCOMPARE(toJson(*themed).value(QLatin1String("tabs")).toArray().at(0).toObject().value(QLatin1String("background")).toString(), QStringLiteral("mist"));
    QVERIFY(!toJson(layout).value(QLatin1String("tabs")).toArray().at(0).toObject().contains(QLatin1String("background")));
    first.insert(QStringLiteral("background"), QStringLiteral("Not A Name"));
    tabs.replace(0, first);
    json.insert(QStringLiteral("tabs"), tabs);
    QVERIFY(layoutFromJson(json)->tabs.at(0).background.isEmpty());
    QVERIFY(isTabBackground(u"random"));
    QVERIFY(isTabBackground(u"some-preset-2"));
    QVERIFY(!isTabBackground(u""));
    QVERIFY(!isTabBackground(u"Mist"));
    QVERIFY(!isTabBackground(u"a b"));
    QVERIFY(!isTabBackground(QString(33, QLatin1Char('a'))));

    // One visible character: a letter, a symbol-font glyph (private use),
    // an emoji; not blank, invisible or several.
    QVERIFY(isTabIcon(u"J"));
    QVERIFY(isTabIcon(u"\uF135"));
    QVERIFY(isTabIcon(QStringLiteral("\U000F0463")));
    QVERIFY(isTabIcon(QStringLiteral("\U0001F680")));
    QVERIFY(!isTabIcon(u""));
    QVERIFY(!isTabIcon(u" "));
    QVERIFY(!isTabIcon(u"\t"));
    QVERIFY(!isTabIcon(u"\u200B"));
    QVERIFY(!isTabIcon(u"ab"));
    QVERIFY(!isTabIcon(QStringView(u"\xD800")));
    QVERIFY(!isTabColor(u""));
}

// A tab for the group tests: one pane, numbered like the tab.
static TabLayout groupTab(TabId id, TabId parent = 0)
{
    TabLayout tab;
    tab.id = id;
    tab.name = QStringLiteral("tab");
    tab.focusedPane = id;
    tab.root = LayoutNode::leaf(id);
    tab.parent = parent;
    return tab;
}

void TestLayout::jsonTabParent()
{
    Layout layout;
    layout.tabs = {groupTab(1), groupTab(2, 1), groupTab(3, 1), groupTab(4)};
    layout.activeTab = 2;
    const auto parsed = layoutFromJson(toJson(layout));
    QVERIFY(parsed.has_value());
    QCOMPARE(*parsed, layout);
    QCOMPARE(groupOf(parsed->tabs.at(2)), TabId{1});
    QCOMPARE(groupOf(parsed->tabs.at(3)), TabId{4});
    QCOMPARE(groupRange(parsed->tabs, 0), (std::pair<std::size_t, std::size_t>{0, 3}));
    QCOMPARE(groupRange(parsed->tabs, 3), (std::pair<std::size_t, std::size_t>{3, 4}));

    // A tab of its own carries no parent.
    QVERIFY(!toJson(layout).value(QLatin1String("tabs")).toArray().at(0).toObject().contains(QLatin1String("parent")));

    // A collapsed group is its first tab's; a subtab saying so is ignored.
    QVERIFY(!toJson(layout).value(QLatin1String("tabs")).toArray().at(0).toObject().contains(QLatin1String("collapsed")));
    Layout folded = layout;
    folded.tabs.at(0).collapsed = true;
    QCOMPARE(layoutFromJson(toJson(folded)), folded);
    folded.tabs.at(1).collapsed = true;
    const auto unfolded = layoutFromJson(toJson(folded));
    QVERIFY(unfolded.has_value());
    QVERIFY(unfolded->tabs.at(0).collapsed);
    QVERIFY(!unfolded->tabs.at(1).collapsed);

    // A parent that isn't the group right before the tab (a tab that doesn't
    // exist, one further up, a subtab, the tab itself) is no parent.
    const auto parentsOf = [](std::vector<TabLayout> tabs) {
        Layout wrong;
        wrong.tabs = std::move(tabs);
        const auto read = layoutFromJson(toJson(wrong));
        std::vector<TabId> parents;

        for (const TabLayout& tab : read ? read->tabs : std::vector<TabLayout>{}) {
            parents.push_back(tab.parent);
        }

        return parents;
    };

    QCOMPARE(parentsOf({groupTab(1), groupTab(2, 9)}), (std::vector<TabId>{0, 0}));
    QCOMPARE(parentsOf({groupTab(1), groupTab(2), groupTab(3, 1)}), (std::vector<TabId>{0, 0, 0}));
    QCOMPARE(parentsOf({groupTab(1), groupTab(2, 1), groupTab(3, 2)}), (std::vector<TabId>{0, 1, 0}));
    QCOMPARE(parentsOf({groupTab(1, 1), groupTab(2, 1)}), (std::vector<TabId>{0, 1}));

    // Not a number at all is a broken layout.
    QJsonObject json = toJson(layout);
    QJsonArray tabs = json.value(QLatin1String("tabs")).toArray();
    QJsonObject second = tabs.at(1).toObject();
    second.insert(QStringLiteral("parent"), QStringLiteral("1"));
    tabs.replace(1, second);
    json.insert(QStringLiteral("tabs"), tabs);
    QVERIFY(!layoutFromJson(json).has_value());
}

void TestLayout::moveTabAmongSiblingsKeepsGroups()
{
    const auto order = [](const std::vector<TabLayout>& tabs) {
        std::vector<TabId> ids;
        ids.reserve(tabs.size());

        for (const TabLayout& tab : tabs) {
            ids.push_back(tab.id);
        }

        return ids;
    };

    // 1 with subtabs 2 and 3, 4 alone, 5 with subtab 6.
    const std::vector<TabLayout> start = {groupTab(1), groupTab(2, 1), groupTab(3, 1), groupTab(4), groupTab(5), groupTab(6, 5)};

    // A subtab moves among its group's subtabs only.
    std::vector<TabLayout> tabs = start;
    QVERIFY(moveTabAmongSiblings(tabs, 3, 0));
    QCOMPARE(order(tabs), (std::vector<TabId>{1, 3, 2, 4, 5, 6}));
    QVERIFY(moveTabAmongSiblings(tabs, 3, 99));
    QCOMPARE(order(tabs), (std::vector<TabId>{1, 2, 3, 4, 5, 6}));
    QVERIFY(moveTabAmongSiblings(tabs, 6, 0));
    QCOMPARE(order(tabs), (std::vector<TabId>{1, 2, 3, 4, 5, 6}));

    // Any other tab takes its subtabs along, counted among its own kind.
    QVERIFY(moveTabAmongSiblings(tabs, 1, 1));
    QCOMPARE(order(tabs), (std::vector<TabId>{4, 1, 2, 3, 5, 6}));
    QVERIFY(moveTabAmongSiblings(tabs, 5, 0));
    QCOMPARE(order(tabs), (std::vector<TabId>{5, 6, 4, 1, 2, 3}));
    QVERIFY(moveTabAmongSiblings(tabs, 4, 99));
    QCOMPARE(order(tabs), (std::vector<TabId>{5, 6, 1, 2, 3, 4}));
    QCOMPARE(tabs.at(1).parent, TabId{5});
    QCOMPARE(tabs.at(3).parent, TabId{1});

    // Without subtabs the index is the plain position, as it always was.
    std::vector<TabLayout> flat = {groupTab(1), groupTab(2), groupTab(3)};
    QVERIFY(moveTabAmongSiblings(flat, 1, 2));
    QCOMPARE(order(flat), (std::vector<TabId>{2, 3, 1}));
    QVERIFY(!moveTabAmongSiblings(flat, 9, 0));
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
