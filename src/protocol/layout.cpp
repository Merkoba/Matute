// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/layout.h"

#include "protocol/params.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace matute::protocol {

namespace {

// Scales ratios so they sum to 1; falls back to equal shares if they are unusable.
void rescale(std::vector<double>& ratios)
{
    const double sum = std::accumulate(ratios.begin(), ratios.end(), 0.0);

    if (ratios.empty()) {
        return;
    }

    if (!(sum > 0.0) || !std::isfinite(sum)) {
        const double equal = 1.0 / static_cast<double>(ratios.size());
        std::ranges::fill(ratios, equal);
        return;
    }

    for (double& ratio : ratios) {
        ratio /= sum;
    }
}

// True if defaultRatios holds at least one template share (a positive entry);
// 0 entries are children added after the template.
bool hasTemplateShares(const std::vector<double>& defaults)
{
    return std::ranges::any_of(defaults, [](double share) { return share > 0.0; });
}

// Keeps a split's defaultRatios valid after its children changed: dropped
// once they no longer match or hold no template share.
void pruneDefaults(LayoutNode& node)
{
    if (node.defaultRatios.size() != node.children.size() || !hasTemplateShares(node.defaultRatios)) {
        node.defaultRatios.clear();
    }
}

// The sibling of parent.children[index] (a leaf) that inherits its share
// when it closes: the child holding the pane it was split from, else the
// nearest sibling leaf that was split off it. Nullopt: share it out.
std::optional<std::size_t> findHeir(const LayoutNode& parent, std::size_t index)
{
    const LayoutNode& closing = parent.children[index];

    if (closing.splitFrom != 0) {
        for (std::size_t i = 0; i < parent.children.size(); ++i) {
            if (i != index && containsPane(parent.children[i], closing.splitFrom)) {
                return i;
            }
        }
    }

    std::optional<std::size_t> nearest;

    for (std::size_t i = 0; i < parent.children.size(); ++i) {
        const LayoutNode& child = parent.children[i];

        if (i == index || !child.isLeaf() || child.splitFrom != closing.pane) {
            continue;
        }

        const auto distance = [index](std::size_t at) { return at > index ? at - index : index - at; };

        if (!nearest || distance(i) < distance(*nearest)) {
            nearest = i;
        }
    }

    return nearest;
}

// Clears splitFrom on every leaf that was split off `pane` (now closed).
void forgetSplitFrom(LayoutNode& node, PaneId pane)
{
    if (node.isLeaf()) {
        if (node.splitFrom == pane) {
            node.splitFrom = 0;
        }

        return;
    }

    for (LayoutNode& child : node.children) {
        forgetSplitFrom(child, pane);
    }
}

// The leaf holding `pane`, or nullptr.
LayoutNode* findLeaf(LayoutNode& node, PaneId pane)
{
    if (node.isLeaf()) {
        return node.pane == pane ? &node : nullptr;
    }

    for (LayoutNode& child : node.children) {
        if (LayoutNode* found = findLeaf(child, pane)) {
            return found;
        }
    }

    return nullptr;
}

// Finds the split that directly contains the leaf for `pane`. Returns the
// parent and the child index, or nullptr if the pane is the root or absent.
LayoutNode* findParent(LayoutNode& node, PaneId pane, std::size_t& index)
{
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        LayoutNode& child = node.children[i];

        if (child.isLeaf() && child.pane == pane) {
            index = i;
            return &node;
        }

        if (!child.isLeaf()) {
            if (LayoutNode* found = findParent(child, pane, index)) {
                return found;
            }
        }
    }

    return nullptr;
}

// The split with this id (const or not), or null.
template <typename Node>
Node* findSplit(Node& node, NodeId id)
{
    if (node.isLeaf()) {
        return nullptr;
    }

    if (node.id == id) {
        return &node;
    }

    for (Node& child : node.children) {
        if (Node* found = findSplit(child, id)) {
            return found;
        }
    }

    return nullptr;
}

std::expected<LayoutNode, QString> parseNode(const QJsonObject& object, int depth)
{
    if (depth > kMaxLayoutDepth) {
        return std::unexpected(QStringLiteral("layout nested too deeply"));
    }

    const QString type = object.value(QLatin1String("type")).toString();

    if (type == QLatin1String("pane")) {
        auto pane = requireId(object, QLatin1StringView("pane"));

        if (!pane) {
            return std::unexpected(pane.error());
        }

        return LayoutNode::leaf(*pane);
    }

    if (type != QLatin1String("split")) {
        return std::unexpected(QStringLiteral("unknown layout node type"));
    }

    LayoutNode node;
    auto id = requireId(object, QLatin1StringView("id"));

    if (!id) {
        return std::unexpected(id.error());
    }

    node.id = *id;
    const QString orientation = object.value(QLatin1String("orientation")).toString();

    if (orientation == QLatin1String("horizontal")) {
        node.orientation = Orientation::Horizontal;
    } else if (orientation == QLatin1String("vertical")) {
        node.orientation = Orientation::Vertical;
    } else {
        return std::unexpected(QStringLiteral("invalid split orientation"));
    }

    const QJsonArray children = object.value(QLatin1String("children")).toArray();
    const QJsonArray ratios = object.value(QLatin1String("ratios")).toArray();

    if (children.size() < 2 || children.size() > kMaxSplitChildren || ratios.size() != children.size()) {
        return std::unexpected(QStringLiteral("invalid split children"));
    }

    for (qsizetype i = 0; i < children.size(); ++i) {
        if (!children.at(i).isObject() || !ratios.at(i).isDouble()) {
            return std::unexpected(QStringLiteral("invalid split children"));
        }

        auto child = parseNode(children.at(i).toObject(), depth + 1);

        if (!child) {
            return std::unexpected(child.error());
        }

        const double ratio = ratios.at(i).toDouble();

        if (!std::isfinite(ratio) || ratio <= 0.0) {
            return std::unexpected(QStringLiteral("invalid split ratio"));
        }

        node.children.push_back(std::move(*child));
        node.ratios.push_back(ratio);
    }

    rescale(node.ratios);

    // Optional; anything unusable is dropped rather than rejected (it only
    // matters for a double-click on the divider). A 0 marks a child added
    // after the template; at least one entry must be a template share.
    const QJsonArray defaults = object.value(QLatin1String("default_ratios")).toArray();

    if (defaults.size() == children.size()) {
        for (const auto& value : defaults) {
            const double ratio = value.toDouble(-1);

            if (!value.isDouble() || !std::isfinite(ratio) || ratio < 0.0) {
                node.defaultRatios.clear();
                break;
            }

            node.defaultRatios.push_back(ratio);
        }

        if (hasTemplateShares(node.defaultRatios)) {
            rescale(node.defaultRatios);
        } else {
            node.defaultRatios.clear();
        }
    }

    return node;
}

void collectPanes(const LayoutNode& node, std::vector<PaneId>& out)
{
    if (node.isLeaf()) {
        out.push_back(node.pane);
        return;
    }

    for (const LayoutNode& child : node.children) {
        collectPanes(child, out);
    }
}

} // namespace

LayoutNode LayoutNode::leaf(PaneId paneId)
{
    LayoutNode node;
    node.pane = paneId;
    return node;
}

QJsonObject toJson(const LayoutNode& node)
{
    if (node.isLeaf()) {
        return QJsonObject{
            {QStringLiteral("type"), QStringLiteral("pane")},
            {QStringLiteral("pane"), static_cast<qint64>(node.pane)},
        };
    }

    QJsonArray children;
    QJsonArray ratios;

    for (std::size_t i = 0; i < node.children.size(); ++i) {
        children.append(toJson(node.children[i]));
        ratios.append(i < node.ratios.size() ? node.ratios[i] : 0.0);
    }

    QJsonObject out{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("id"), static_cast<qint64>(node.id)},
        {
            QStringLiteral("orientation"),
            node.orientation == Orientation::Horizontal ? QStringLiteral("horizontal") : QStringLiteral("vertical"),
        },
        {QStringLiteral("children"), children},
        {QStringLiteral("ratios"), ratios},
    };

    // Only while they still fit the children.
    if (!node.defaultRatios.empty() && node.defaultRatios.size() == node.children.size()) {
        QJsonArray defaults;

        for (const double ratio : node.defaultRatios) {
            defaults.append(ratio);
        }

        out.insert(QStringLiteral("default_ratios"), defaults);
    }

    return out;
}

QJsonObject toJson(const Layout& layout)
{
    QJsonArray tabs;

    for (const TabLayout& tab : layout.tabs) {
        QJsonObject object{
            {QStringLiteral("id"), static_cast<qint64>(tab.id)},
            {QStringLiteral("name"), tab.name},
            {QStringLiteral("custom_name"), tab.customName},
            {QStringLiteral("focused_pane"), static_cast<qint64>(tab.focusedPane)},
            {QStringLiteral("root"), toJson(tab.root)},
        };

        if (!tab.color.isEmpty()) {
            object.insert(QStringLiteral("color"), tab.color);
        }

        if (!tab.icon.isEmpty()) {
            object.insert(QStringLiteral("icon"), tab.icon);
        }

        if (!tab.background.isEmpty()) {
            object.insert(QStringLiteral("background"), tab.background);
        }

        if (tab.parent != 0) {
            object.insert(QStringLiteral("parent"), static_cast<qint64>(tab.parent));
        }

        if (tab.collapsed) {
            object.insert(QStringLiteral("collapsed"), true);
        }

        tabs.append(object);
    }

    return QJsonObject{
        {QStringLiteral("tabs"), tabs},
        {QStringLiteral("active_tab"), static_cast<qint64>(layout.activeTab)},
    };
}

std::expected<LayoutNode, QString> layoutNodeFromJson(const QJsonObject& object)
{
    return parseNode(object, 0);
}

std::expected<Layout, QString> layoutFromJson(const QJsonObject& object)
{
    Layout layout;
    const QJsonArray tabs = object.value(QLatin1String("tabs")).toArray();

    if (tabs.size() > kMaxLayoutTabs) {
        return std::unexpected(QStringLiteral("too many tabs"));
    }

    for (const auto& value : tabs) {
        if (!value.isObject()) {
            return std::unexpected(QStringLiteral("tab must be an object"));
        }

        const QJsonObject tabObject = value.toObject();
        TabLayout tab;
        auto id = requireId(tabObject, QLatin1StringView("id"));
        auto name = requireString(tabObject, QLatin1StringView("name"), 4096);
        auto custom = optionalBool(tabObject, QLatin1StringView("custom_name"), false);
        auto focused = requireId(tabObject, QLatin1StringView("focused_pane"));
        auto color = optionalString(tabObject, QLatin1StringView("color"), 64);
        auto icon = optionalString(tabObject, QLatin1StringView("icon"), 64);
        auto background = optionalString(tabObject, QLatin1StringView("background"), 64);
        auto parent = optionalInt(tabObject, QLatin1StringView("parent"), 0, kMaxSafeInteger);
        auto collapsed = optionalBool(tabObject, QLatin1StringView("collapsed"), false);

        if (!id || !name || !custom || !focused || !color || !icon || !background || !parent || !collapsed) {
            return std::unexpected(QStringLiteral("invalid tab"));
        }

        auto root = layoutNodeFromJson(tabObject.value(QLatin1String("root")).toObject());

        if (!root) {
            return std::unexpected(root.error());
        }

        tab.id = *id;
        tab.name = *name;
        tab.customName = *custom;
        tab.focusedPane = *focused;
        tab.root = std::move(*root);

        // A color this client doesn't know (a newer daemon's) is automatic.
        if (color->has_value() && isTabColor(**color)) {
            tab.color = **color;
        }

        // Likewise an icon that isn't one: the automatic icon shows.
        if (icon->has_value() && isTabIcon(**icon)) {
            tab.icon = **icon;
        }

        if (background->has_value() && isTabBackground(**background)) {
            tab.background = **background;
        }

        // A subtab comes right after its parent or another subtab of it, and
        // the parent is no subtab itself; anything else is a tab of its own.
        const auto wanted = static_cast<TabId>(parent->value_or(0));

        if (wanted != 0 && !layout.tabs.empty() && groupOf(layout.tabs.back()) == wanted) {
            tab.parent = wanted;
        }

        // Folding is a group's, kept by the tab heading it.
        tab.collapsed = *collapsed && tab.parent == 0;

        layout.tabs.push_back(std::move(tab));
    }

    auto active = optionalInt(object, QLatin1StringView("active_tab"), 0, kMaxSafeInteger);

    if (!active) {
        return std::unexpected(active.error());
    }

    layout.activeTab = static_cast<TabId>(active->value_or(0));
    return layout;
}

bool containsPane(const LayoutNode& root, PaneId pane)
{
    if (root.isLeaf()) {
        return root.pane == pane;
    }

    return std::ranges::any_of(root.children, [pane](const LayoutNode& child) {
        return containsPane(child, pane);
    });
}

bool withinLimits(const LayoutNode& node, int depth)
{
    if (depth > kMaxLayoutDepth) {
        return false;
    }

    if (node.isLeaf()) {
        return true;
    }

    if (std::cmp_greater(node.children.size(), kMaxSplitChildren)) {
        return false;
    }

    return std::ranges::all_of(node.children, [depth](const LayoutNode& child) {
        return withinLimits(child, depth + 1);
    });
}

std::vector<PaneId> panesInOrder(const LayoutNode& root)
{
    std::vector<PaneId> panes;
    collectPanes(root, panes);
    return panes;
}

bool splitPane(LayoutNode& root, PaneId target, PaneId newPane, Orientation orientation, NodeId newSplitId, bool before)
{
    // Wraps a leaf into a new two-child split, the new pane on the requested side.
    const auto makeSplit = [&](LayoutNode leafNode) {
        LayoutNode split;
        split.id = newSplitId;
        split.orientation = orientation;
        LayoutNode added = LayoutNode::leaf(newPane);
        added.splitFrom = target;
        split.children.push_back(std::move(leafNode));
        split.children.insert(before ? split.children.begin() : split.children.end(), std::move(added));
        split.ratios = {0.5, 0.5};
        return split;
    };

    if (root.isLeaf()) {
        if (root.pane != target) {
            return false;
        }

        root = makeSplit(std::move(root));
        return true;
    }

    std::size_t index = 0;
    LayoutNode* parent = findParent(root, target, index);

    if (parent == nullptr) {
        return false;
    }

    if (parent->orientation == orientation) {
        // Same direction: share the target's space with a new sibling.
        const double half = parent->ratios[index] / 2.0;
        parent->ratios[index] = half;
        const auto offset = static_cast<std::ptrdiff_t>(before ? index : index + 1);
        LayoutNode added = LayoutNode::leaf(newPane);
        added.splitFrom = target;
        parent->children.insert(parent->children.begin() + offset, std::move(added));
        parent->ratios.insert(parent->ratios.begin() + offset, half);

        // A template's shares stay with its panes; the new one is marked as
        // added (0), so closing it again restores them.
        if (parent->defaultRatios.size() + 1 == parent->children.size()) {
            parent->defaultRatios.insert(parent->defaultRatios.begin() + offset, 0.0);
        }

        pruneDefaults(*parent);
        return true;
    }

    parent->children[index] = makeSplit(std::move(parent->children[index]));
    return true;
}

RemoveResult removePane(LayoutNode& root, PaneId pane)
{
    if (root.isLeaf()) {
        return root.pane == pane ? RemoveResult::Empty : RemoveResult::NotFound;
    }

    std::size_t index = 0;
    LayoutNode* parent = findParent(root, pane, index);

    if (parent == nullptr) {
        return RemoveResult::NotFound;
    }

    // The pane it was split from (or the pane split off it) takes its whole
    // share back, so closing a split restores the sizes from before it.
    const std::optional<std::size_t> heir = findHeir(*parent, index);
    const double share = parent->ratios[index];

    if (heir) {
        parent->ratios[*heir] += share;
    }

    const auto offset = static_cast<std::ptrdiff_t>(index);
    parent->children.erase(parent->children.begin() + offset);
    parent->ratios.erase(parent->ratios.begin() + offset);
    forgetSplitFrom(root, pane);

    // The removed child's default share goes with it; the others keep theirs.
    if (parent->defaultRatios.size() == parent->children.size() + 1) {
        parent->defaultRatios.erase(parent->defaultRatios.begin() + offset);
    }

    pruneDefaults(*parent);
    rescale(parent->ratios);
    normalize(root);
    return RemoveResult::Removed;
}

bool swapPanes(LayoutNode& rootA, PaneId a, LayoutNode& rootB, PaneId b)
{
    LayoutNode* first = findLeaf(rootA, a);
    LayoutNode* second = findLeaf(rootB, b);

    if (first == nullptr || second == nullptr || a == b) {
        return false;
    }

    // Only the ids trade places: the tree, and so every size, stays. What
    // was split from what no longer says who gets the space back.
    first->pane = b;
    second->pane = a;
    first->splitFrom = 0;
    second->splitFrom = 0;

    for (LayoutNode* root : {&rootA, &rootB}) {
        forgetSplitFrom(*root, a);
        forgetSplitFrom(*root, b);
    }

    return true;
}

void normalize(LayoutNode& node)
{
    if (node.isLeaf()) {
        return;
    }

    if (node.ratios.size() != node.children.size()) {
        node.ratios.assign(node.children.size(), 1.0);
    }

    std::vector<LayoutNode> children;
    std::vector<double> ratios;
    std::vector<double> defaults;
    const bool hasDefaults = node.defaultRatios.size() == node.children.size();

    for (std::size_t i = 0; i < node.children.size(); ++i) {
        LayoutNode child = std::move(node.children[i]);
        const double ratio = node.ratios[i];
        const double share = hasDefaults ? node.defaultRatios[i] : 0.0;
        normalize(child);

        // A split inside a split of the same orientation is merged into it,
        // its children inheriting a share of its ratio, and of its default
        // share (split by the child's own defaults, else equally). Unless
        // that makes this split wider than the parsers accept (closing a
        // pane between two very wide splits): it then stays nested, which
        // is as valid a tree.
        const std::size_t remaining = node.children.size() - i - 1;
        const bool fits = std::cmp_less_equal(children.size() + child.children.size() + remaining, kMaxSplitChildren);

        if (!child.isLeaf() && child.orientation == node.orientation && fits) {
            const std::size_t count = child.children.size();
            const bool childDefaults = child.defaultRatios.size() == count && hasTemplateShares(child.defaultRatios);

            for (std::size_t j = 0; j < count; ++j) {
                const double part = childDefaults ? child.defaultRatios[j] : 1.0 / static_cast<double>(count);
                children.push_back(std::move(child.children[j]));
                ratios.push_back(ratio * child.ratios[j]);
                defaults.push_back(share * part);
            }
        } else {
            children.push_back(std::move(child));
            ratios.push_back(ratio);
            defaults.push_back(share);
        }
    }

    node.children = std::move(children);
    node.ratios = std::move(ratios);
    rescale(node.ratios);

    if (hasDefaults) {
        node.defaultRatios = std::move(defaults);
        pruneDefaults(node);

        if (!node.defaultRatios.empty()) {
            rescale(node.defaultRatios);
        }
    } else {
        node.defaultRatios.clear();
    }

    // A split with a single child is replaced by that child.
    if (node.children.size() == 1) {
        LayoutNode only = std::move(node.children.front());
        node = std::move(only);
    }
}

bool setRatios(LayoutNode& root, NodeId node, std::vector<double> ratios)
{
    LayoutNode* split = findSplit(root, node);

    if (split == nullptr || ratios.size() != split->children.size()) {
        return false;
    }

    for (const double ratio : ratios) {
        if (!std::isfinite(ratio) || ratio <= 0.0) {
            return false;
        }
    }

    rescale(ratios);
    split->ratios = std::move(ratios);
    return true;
}

std::optional<std::vector<double>> resetRatios(const LayoutNode& root, NodeId node)
{
    const LayoutNode* split = findSplit(root, node);

    if (split == nullptr) {
        return std::nullopt;
    }

    const auto count = static_cast<double>(split->children.size());

    if (split->defaultRatios.size() != split->children.size() || !hasTemplateShares(split->defaultRatios)) {
        return std::vector<double>(split->children.size(), 1.0 / count);
    }

    // Panes added after the template (0 entries) get an equal 1/n each; the
    // template's panes share the rest in their template proportions.
    const auto added = static_cast<double>(std::ranges::count(split->defaultRatios, 0.0));
    const double templateSum = std::accumulate(split->defaultRatios.begin(), split->defaultRatios.end(), 0.0);
    const double templateRoom = (count - added) / count;
    std::vector<double> ratios;
    ratios.reserve(split->defaultRatios.size());

    for (const double share : split->defaultRatios) {
        ratios.push_back(share > 0.0 ? share / templateSum * templateRoom : 1.0 / count);
    }

    return ratios;
}

namespace {

QString orientationName(Orientation orientation)
{
    return orientation == Orientation::Horizontal ? QStringLiteral("horizontal") : QStringLiteral("vertical");
}

std::expected<LayoutTemplate, QString> parseTemplate(const QJsonObject& object, const TemplateLimits& limits, int depth, int& panes, int& focused)
{
    if (depth > limits.depth) {
        return std::unexpected(QStringLiteral("layout nested too deeply"));
    }

    const QString type = object.value(QLatin1String("type")).toString();
    LayoutTemplate node;

    if (type == QLatin1String("pane")) {
        auto cwd = optionalString(object, QLatin1StringView("cwd"), kMaxTemplateText);
        auto command = optionalString(object, QLatin1StringView("command"), kMaxTemplateText);
        auto exec = optionalBool(object, QLatin1StringView("exec"), false);
        auto hold = optionalBool(object, QLatin1StringView("hold"), false);
        auto focus = optionalBool(object, QLatin1StringView("focus"), false);

        if (!cwd) {
            return std::unexpected(cwd.error());
        }

        if (!command) {
            return std::unexpected(command.error());
        }

        if (!exec) {
            return std::unexpected(exec.error());
        }

        if (!hold) {
            return std::unexpected(hold.error());
        }

        if (!focus) {
            return std::unexpected(focus.error());
        }

        if (++panes > limits.panes) {
            return std::unexpected(QStringLiteral("too many panes in layout"));
        }

        if (*focus && ++focused > 1) {
            return std::unexpected(QStringLiteral("more than one focused pane in layout"));
        }

        node.cwd = cwd->value_or(QString());
        node.command = command->value_or(QString());
        node.exec = *exec;
        node.hold = *hold;
        node.focus = *focus;
        return node;
    }

    if (type != QLatin1String("split")) {
        return std::unexpected(QStringLiteral("unknown layout node type"));
    }

    const QString orientation = object.value(QLatin1String("orientation")).toString();

    if (orientation == QLatin1String("horizontal")) {
        node.orientation = Orientation::Horizontal;
    } else if (orientation == QLatin1String("vertical")) {
        node.orientation = Orientation::Vertical;
    } else {
        return std::unexpected(QStringLiteral("invalid split orientation"));
    }

    const QJsonArray children = object.value(QLatin1String("children")).toArray();
    const QJsonArray ratios = object.value(QLatin1String("ratios")).toArray();

    if (children.size() < 2 || children.size() > limits.children || ratios.size() != children.size()) {
        return std::unexpected(QStringLiteral("invalid split children"));
    }

    for (qsizetype i = 0; i < children.size(); ++i) {
        const double ratio = ratios.at(i).toDouble(-1);

        if (!children.at(i).isObject() || !ratios.at(i).isDouble() || !(ratio > 0) || !std::isfinite(ratio)) {
            return std::unexpected(QStringLiteral("invalid split children"));
        }

        auto child = parseTemplate(children.at(i).toObject(), limits, depth + 1, panes, focused);

        if (!child) {
            return std::unexpected(child.error());
        }

        node.children.push_back(std::move(*child));
        node.ratios.push_back(ratio);
    }

    rescale(node.ratios);
    return node;
}

} // namespace

bool isTabColor(QStringView name)
{
    return std::ranges::any_of(kTabColors, [name](QLatin1StringView color) {
        return name == color;
    });
}

bool isTabBackground(QStringView name)
{
    const bool wellFormed = std::ranges::all_of(name, [](QChar c) {
        return (c >= u'a' && c <= u'z') || (c >= u'0' && c <= u'9') || c == u'-';
    });

    return !name.isEmpty() && name.size() <= 32 && wellFormed;
}

bool isTabIcon(QStringView icon)
{
    const QList<uint> codePoints = icon.toUcs4();

    if (codePoints.size() != 1) {
        return false;
    }

    // Not QChar::isPrint: the symbol fonts' glyphs are private-use code
    // points, which it rejects. Spaces, controls and format characters
    // would show as nothing; toUcs4 turns a lone surrogate into U+FFFD.
    const auto codePoint = static_cast<char32_t>(codePoints.front());
    const QChar::Category category = QChar::category(codePoint);
    const bool invisible = category == QChar::Other_Control || category == QChar::Other_Format || category == QChar::Other_Surrogate;
    return !invisible && !QChar::isSpace(codePoint) && codePoint != 0xFFFD;
}

QJsonObject toJson(const LayoutTemplate& layout)
{
    if (layout.isPane()) {
        QJsonObject pane{{QStringLiteral("type"), QStringLiteral("pane")}};

        if (!layout.cwd.isEmpty()) {
            pane.insert(QStringLiteral("cwd"), layout.cwd);
        }

        if (!layout.command.isEmpty()) {
            pane.insert(QStringLiteral("command"), layout.command);
        }

        if (layout.exec) {
            pane.insert(QStringLiteral("exec"), true);
        }

        if (layout.hold) {
            pane.insert(QStringLiteral("hold"), true);
        }

        if (layout.focus) {
            pane.insert(QStringLiteral("focus"), true);
        }

        return pane;
    }

    QJsonArray children;
    QJsonArray ratios;

    for (std::size_t i = 0; i < layout.children.size(); ++i) {
        children.append(toJson(layout.children[i]));
        ratios.append(i < layout.ratios.size() ? layout.ratios[i] : 1.0);
    }

    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("split")},
        {QStringLiteral("orientation"), orientationName(layout.orientation)},
        {QStringLiteral("children"), children},
        {QStringLiteral("ratios"), ratios},
    };
}

std::expected<LayoutTemplate, QString> layoutTemplateFromJson(const QJsonObject& object, const TemplateLimits& limits)
{
    int panes = 0;
    int focused = 0;
    return parseTemplate(object, limits, 0, panes, focused);
}

} // namespace matute::protocol
