// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/layouts.h"
#include "protocol/layout.h"

#include <QJsonObject>
#include <QString>

#include <expected>
#include <map>
#include <span>

namespace matute::ctl {

// The tab.create template for a configured layout: the shape's groups as
// splits (sizes as ratios), each pane with its command, its directory
// (the layout's cwd joined with the pane's, "~" expanded; relative ones are
// left for the daemon to resolve against the tab's directory) and the
// layout's focus.
protocol::LayoutTemplate layoutTemplate(const config::LayoutDefinition& layout);

// The full tab.create params for a layout: "layout", plus "cwd" (absolute
// only), "name", "color", "icon" and "background" when the layout gives its
// tab one, and "subtabs" with the same for each layout it names as a subtab
// that is found in `layouts` (the subtabs of those are not opened: one
// level). A subtab starts in this layout's cwd unless it has an absolute
// one; a relative one goes under it.
QJsonObject tabCreateParams(const config::LayoutDefinition& layout, std::span<const config::LayoutDefinition> layouts = {});

// What layoutFromTab is told about a pane of the tab.
struct TabPane {
    // What its name in the shape is made from (the program it runs); empty: "shell".
    QString name;

    // Its directory (empty: unknown, the pane gets none).
    QString cwd;
};

// The layout that opens a tab like this one: the split tree as a shape
// (sizes in whole percents, none for equal shares), the panes named after
// what they run, the tab's custom name, color, icon and background, the
// focused pane's directory as the layout's and every other pane's own where
// it differs (home as "~"), and the focus. No commands and no id: both are for the
// user to give. An error when the tab is more than a layout holds (panes,
// nesting).
std::expected<config::LayoutDefinition, QString> layoutFromTab(const protocol::TabLayout& tab, const std::map<protocol::PaneId, TabPane>& panes);

// The layout with this id, or null.
const config::LayoutDefinition* findLayout(std::span<const config::LayoutDefinition> layouts, const QString& id);

} // namespace matute::ctl
