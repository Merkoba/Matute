// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/layouts.h"
#include "protocol/layout.h"

#include <QJsonObject>
#include <QString>

#include <span>

namespace matute::ctl {

// The tab.create template for a configured layout: the shape's groups as
// splits (sizes as ratios), each pane with its command, its directory
// (the layout's cwd joined with the pane's, "~" expanded; relative ones are
// left for the daemon to resolve against the tab's directory) and the
// layout's focus.
protocol::LayoutTemplate layoutTemplate(const config::LayoutDefinition& layout);

// The full tab.create params for a layout: "layout", plus "name" when the
// layout names its tab.
QJsonObject tabCreateParams(const config::LayoutDefinition& layout);

// The layout with this id, or null.
const config::LayoutDefinition* findLayout(std::span<const config::LayoutDefinition> layouts, const QString& id);

} // namespace matute::ctl
