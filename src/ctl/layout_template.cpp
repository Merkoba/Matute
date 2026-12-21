// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/layout_template.h"

#include "config/layout_edit.h"
#include "config/settings.h"
#include "config/tab_symbols.h"

#include <QDir>
#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

namespace matute::ctl {

namespace {

// Every shape the settings accept must convert to a template the daemon
// accepts: panes sit one level below the innermost parentheses.
static_assert(config::kMaxLayoutPanes <= protocol::kMaxTemplatePanes);
static_assert(config::kMaxShapeDepth + 1 <= protocol::kMaxTemplateDepth);
static_assert(config::kMaxLayoutText <= protocol::kMaxTemplateText);
static_assert(config::kMaxLayoutSubtabs <= protocol::kMaxTabSubtabs);

// The pane's directory: absolute paths win, relative ones go under the
// layout's directory (or stay relative to the tab's when it has none).
QString joinDirectory(const QString& layoutCwd, const QString& paneCwd)
{
    QString base = config::expandHome(layoutCwd);
    QString own = config::expandHome(paneCwd);

    if (own.isEmpty()) {
        return base;
    }

    if (QDir::isAbsolutePath(own) || base.isEmpty()) {
        return own;
    }

    return QDir(base).filePath(own);
}

protocol::LayoutTemplate convert(const config::ShapeNode& node, const config::LayoutDefinition& layout)
{
    protocol::LayoutTemplate out;

    if (node.isPane()) {
        const auto pane = layout.panes.find(node.name);
        const config::LayoutPane details = pane != layout.panes.end() ? pane->second : config::LayoutPane{};
        out.cwd = joinDirectory(layout.cwd, details.cwd);
        out.command = details.command;
        out.exec = details.exec;
        out.hold = details.hold;
        out.focus = !node.name.isEmpty() && node.name == layout.focus;
        return out;
    }

    out.orientation = node.kind == config::ShapeNode::Kind::SideBySide ? protocol::Orientation::Horizontal : protocol::Orientation::Vertical;
    out.ratios = config::shapeRatios(node);

    for (const config::ShapeNode& child : node.children) {
        out.children.push_back(convert(child, layout));
    }

    return out;
}

} // namespace

protocol::LayoutTemplate layoutTemplate(const config::LayoutDefinition& layout)
{
    return convert(layout.shape, layout);
}

QJsonObject tabCreateParams(const config::LayoutDefinition& layout, std::span<const config::LayoutDefinition> layouts)
{
    QJsonObject params{{QStringLiteral("layout"), protocol::toJson(layoutTemplate(layout))}};

    // The tab's directory: where a pane whose own directory is gone starts
    // (the panes already carry it joined to theirs). A relative one is left
    // out; the daemon takes only absolute ones.
    if (const QString cwd = config::expandHome(layout.cwd); QDir::isAbsolutePath(cwd)) {
        params.insert(QStringLiteral("cwd"), QDir::cleanPath(cwd));
    }

    if (!layout.name.isEmpty()) {
        params.insert(QStringLiteral("name"), layout.name);
    }

    if (!layout.color.isEmpty()) {
        params.insert(QStringLiteral("color"), layout.color);
    }

    // The daemon takes the icon text itself (one character), not the name.
    // One it would refuse is left out: the daemon refuses the whole
    // tab.create over a bad icon, and the layout should still open.
    if (!layout.icon.isEmpty()) {
        if (const auto icon = config::parseTabSymbol(layout.icon); icon && protocol::isTabIcon(*icon)) {
            params.insert(QStringLiteral("icon"), *icon);
        }
    }

    // Like the icon: one the daemon would refuse is left out.
    if (!layout.background.isEmpty() && protocol::isTabBackground(layout.background)) {
        params.insert(QStringLiteral("background"), layout.background);
    }

    QJsonArray subtabs;

    for (const QString& id : layout.subtabs) {
        // Each as a tab of its own would open, minus its own subtabs, in the
        // group's directory: the daemon would otherwise start one without a
        // cwd where the previously active tab is. Its own cwd still wins, and
        // a relative one goes under the group's, like a pane's.
        if (const config::LayoutDefinition* subtab = findLayout(layouts, id); subtab != nullptr && subtab->id != layout.id) {
            config::LayoutDefinition placed = *subtab;
            placed.cwd = joinDirectory(layout.cwd, subtab->cwd);
            subtabs.append(tabCreateParams(placed));
        }
    }

    if (!subtabs.isEmpty()) {
        params.insert(QStringLiteral("subtabs"), subtabs);
    }

    return params;
}

namespace {

// A pane name the shape syntax takes: letters, digits, "-" and "_" of
// `text`, lowercased ("shell" when nothing is left), with a number added
// until no pane of `used` has it.
QString paneName(const QString& text, std::set<QString>& used)
{
    QString base;

    for (const QChar c : text.toLower()) {
        if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_')) {
            base.append(c);
        }
    }

    // "_" alone is the shape's unnamed pane.
    if (base.isEmpty() || base == QLatin1String("_")) {
        base = QStringLiteral("shell");
    }

    QString name = base;

    for (int number = 2; used.contains(name); ++number) {
        name = base + QString::number(number);
    }

    used.insert(name);
    return name;
}

// A directory as a layout writes it: home as "~".
QString homeRelative(const QString& path)
{
    const QString home = QDir::homePath();

    if (path == home) {
        return QStringLiteral("~");
    }

    if (!home.isEmpty() && home != QLatin1String("/") && path.startsWith(home + QLatin1Char('/'))) {
        return QLatin1Char('~') + path.sliced(home.size());
    }

    return path;
}

// The shape of a split tree; names maps each pane to the name it got.
config::ShapeNode shapeOf(const protocol::LayoutNode& node, const std::map<protocol::PaneId, TabPane>& panes, std::set<QString>& used, std::map<protocol::PaneId, QString>& names)
{
    config::ShapeNode shape;

    if (node.isLeaf()) {
        const auto known = panes.find(node.pane);
        shape.name = paneName(known == panes.end() ? QString() : known->second.name, used);
        names.emplace(node.pane, shape.name);
        return shape;
    }

    shape.kind = node.orientation == protocol::Orientation::Horizontal ? config::ShapeNode::Kind::SideBySide : config::ShapeNode::Kind::Stacked;

    for (const protocol::LayoutNode& child : node.children) {
        shape.children.push_back(shapeOf(child, panes, used, names));
    }

    // Equal shares are what a shape without sizes means.
    const bool equal = std::ranges::all_of(node.ratios, [&node](double ratio) {
        return std::abs(ratio - node.ratios.front()) < 0.005;
    });

    if (!equal && node.ratios.size() == shape.children.size()) {
        config::setShapeSizes(shape, node.ratios);
    }

    return shape;
}

} // namespace

std::expected<config::LayoutDefinition, QString> layoutFromTab(const protocol::TabLayout& tab, const std::map<protocol::PaneId, TabPane>& panes)
{
    config::LayoutDefinition layout;
    std::set<QString> used;
    std::map<protocol::PaneId, QString> names;
    layout.shape = shapeOf(tab.root, panes, used, names);
    layout.shapeText = config::formatShape(layout.shape);

    // What the settings file would refuse can't be saved as a layout.
    if (const auto parsed = config::parseShape(layout.shapeText); !parsed) {
        return std::unexpected(parsed.error().message);
    }

    layout.name = tab.customName ? tab.name : QString();
    layout.color = tab.color;
    layout.icon = tab.icon;
    layout.background = config::isBackgroundAnimation(tab.background) ? tab.background : QString();

    const auto directoryOf = [&panes](protocol::PaneId pane) {
        const auto known = panes.find(pane);
        return known == panes.end() ? QString() : homeRelative(known->second.cwd);
    };

    const std::vector<protocol::PaneId> order = protocol::panesInOrder(tab.root);
    const protocol::PaneId focused = std::ranges::contains(order, tab.focusedPane) ? tab.focusedPane : order.front();
    layout.cwd = directoryOf(focused);

    for (const protocol::PaneId pane : order) {
        if (const QString directory = directoryOf(pane); !directory.isEmpty() && directory != layout.cwd) {
            layout.panes[names.at(pane)].cwd = directory;
        }
    }

    // The first pane has the focus unless the layout names another.
    if (focused != order.front()) {
        layout.focus = names.at(focused);
    }

    return layout;
}

const config::LayoutDefinition* findLayout(std::span<const config::LayoutDefinition> layouts, const QString& id)
{
    const auto found = std::ranges::find(layouts, id, &config::LayoutDefinition::id);
    return found == layouts.end() ? nullptr : &*found;
}

} // namespace matute::ctl
