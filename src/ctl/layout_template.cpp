// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/layout_template.h"

#include "config/tab_symbols.h"

#include <QDir>

#include <algorithm>

namespace matute::ctl {

namespace {

// Every shape the settings accept must convert to a template the daemon
// accepts: panes sit one level below the innermost parentheses.
static_assert(config::kMaxLayoutPanes <= protocol::kMaxTemplatePanes);
static_assert(config::kMaxShapeDepth + 1 <= protocol::kMaxTemplateDepth);
static_assert(config::kMaxLayoutText <= protocol::kMaxTemplateText);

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

QJsonObject tabCreateParams(const config::LayoutDefinition& layout)
{
    QJsonObject params{{QStringLiteral("layout"), protocol::toJson(layoutTemplate(layout))}};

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

    return params;
}

const config::LayoutDefinition* findLayout(std::span<const config::LayoutDefinition> layouts, const QString& id)
{
    const auto found = std::ranges::find(layouts, id, &config::LayoutDefinition::id);
    return found == layouts.end() ? nullptr : &*found;
}

} // namespace matute::ctl
