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
    // matters for a double-click on the divider).
    const QJsonArray defaults = object.value(QLatin1String("default_ratios")).toArray();

    if (defaults.size() == children.size()) {
        for (const auto& value : defaults) {
            const double ratio = value.toDouble(-1);

            if (!value.isDouble() || !std::isfinite(ratio) || ratio <= 0.0) {
                node.defaultRatios.clear();
                break;
            }

            node.defaultRatios.push_back(ratio);
        }

        if (!node.defaultRatios.empty()) {
            rescale(node.defaultRatios);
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
        tabs.append(QJsonObject{
            {QStringLiteral("id"), static_cast<qint64>(tab.id)},
            {QStringLiteral("name"), tab.name},
            {QStringLiteral("custom_name"), tab.customName},
            {QStringLiteral("focused_pane"), static_cast<qint64>(tab.focusedPane)},
            {QStringLiteral("root"), toJson(tab.root)},
        });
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

        if (!id || !name || !custom || !focused) {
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
        split.children.push_back(std::move(leafNode));
        split.children.insert(before ? split.children.begin() : split.children.end(), LayoutNode::leaf(newPane));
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
        parent->children.insert(parent->children.begin() + offset, LayoutNode::leaf(newPane));
        parent->ratios.insert(parent->ratios.begin() + offset, half);
        parent->defaultRatios.clear();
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

    const auto offset = static_cast<std::ptrdiff_t>(index);
    parent->children.erase(parent->children.begin() + offset);
    parent->ratios.erase(parent->ratios.begin() + offset);
    parent->defaultRatios.clear();
    rescale(parent->ratios);
    normalize(root);
    return RemoveResult::Removed;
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

    for (std::size_t i = 0; i < node.children.size(); ++i) {
        LayoutNode child = std::move(node.children[i]);
        const double ratio = node.ratios[i];
        normalize(child);

        // A split inside a split of the same orientation is merged into it,
        // its children inheriting a share of its ratio.
        if (!child.isLeaf() && child.orientation == node.orientation) {
            for (std::size_t j = 0; j < child.children.size(); ++j) {
                children.push_back(std::move(child.children[j]));
                ratios.push_back(ratio * child.ratios[j]);
            }
        } else {
            children.push_back(std::move(child));
            ratios.push_back(ratio);
        }
    }

    // Merged children: the template's shares no longer fit.
    if (children.size() != node.children.size()) {
        node.defaultRatios.clear();
    }

    node.children = std::move(children);
    node.ratios = std::move(ratios);
    rescale(node.ratios);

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

    if (!split->defaultRatios.empty() && split->defaultRatios.size() == split->children.size()) {
        return split->defaultRatios;
    }

    return std::vector<double>(split->children.size(), 1.0 / static_cast<double>(split->children.size()));
}

namespace {

QString orientationName(Orientation orientation)
{
    return orientation == Orientation::Horizontal ? QStringLiteral("horizontal") : QStringLiteral("vertical");
}

std::expected<LayoutTemplate, QString> parseTemplate(const QJsonObject& object, int depth, int& panes, int& focused)
{
    if (depth > kMaxTemplateDepth) {
        return std::unexpected(QStringLiteral("layout nested too deeply"));
    }

    const QString type = object.value(QLatin1String("type")).toString();
    LayoutTemplate node;

    if (type == QLatin1String("pane")) {
        auto cwd = optionalString(object, QLatin1StringView("cwd"), kMaxTemplateText);
        auto command = optionalString(object, QLatin1StringView("command"), kMaxTemplateText);
        auto focus = optionalBool(object, QLatin1StringView("focus"), false);

        if (!cwd) {
            return std::unexpected(cwd.error());
        }

        if (!command) {
            return std::unexpected(command.error());
        }

        if (!focus) {
            return std::unexpected(focus.error());
        }

        if (++panes > kMaxTemplatePanes) {
            return std::unexpected(QStringLiteral("too many panes in layout"));
        }

        if (*focus && ++focused > 1) {
            return std::unexpected(QStringLiteral("more than one focused pane in layout"));
        }

        node.cwd = cwd->value_or(QString());
        node.command = command->value_or(QString());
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

    if (children.size() < 2 || children.size() > kMaxTemplatePanes || ratios.size() != children.size()) {
        return std::unexpected(QStringLiteral("invalid split children"));
    }

    for (qsizetype i = 0; i < children.size(); ++i) {
        const double ratio = ratios.at(i).toDouble(-1);

        if (!children.at(i).isObject() || !ratios.at(i).isDouble() || !(ratio > 0) || !std::isfinite(ratio)) {
            return std::unexpected(QStringLiteral("invalid split children"));
        }

        auto child = parseTemplate(children.at(i).toObject(), depth + 1, panes, focused);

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

std::expected<LayoutTemplate, QString> layoutTemplateFromJson(const QJsonObject& object)
{
    int panes = 0;
    int focused = 0;
    return parseTemplate(object, 0, panes, focused);
}

} // namespace matute::protocol
