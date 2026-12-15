// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/layouts.h"

#include <QString>

#include <span>
#include <vector>

namespace matute::config {

// Editing tab layouts without writing their text by hand (the Layouts
// window): changes to a shape's tree, and a layout back to shape text and
// TOML. Writing the result into the settings file is config::setLayouts
// (config_file.h).

// A node's position in a shape: the child index at each level, from the root
// (empty: the root itself).
using ShapePath = std::vector<int>;

// The node at path, or null when the path leads nowhere.
const ShapeNode* shapeNodeAt(const ShapeNode& root, const ShapePath& path);
ShapeNode* shapeNodeAt(ShapeNode& root, const ShapePath& path);

// Every pane's path, in shapePanes order.
std::vector<ShapePath> shapePanePaths(const ShapeNode& root);

// The shape as text, "editor:60 / (shell | logs)": what parseShape reads
// back into the same tree.
QString formatShape(const ShapeNode& root);

// Splits the pane at path: a new unnamed pane right after it, side by side
// or stacked (kind). In a group of that kind the new pane joins as a sibling
// (sharing the pane's size, if it has one); otherwise the pane becomes a
// group of two in its place. Returns the new pane's path; the result may
// break the shape limits, so check it with parseShape(formatShape()).
ShapePath splitShapePane(ShapeNode& root, const ShapePath& path, ShapeNode::Kind kind);

// Removes the pane at path (never the last one). A group left with one member
// is replaced by it; sizes that no longer add up are rescaled. Returns the
// pane that took its place, to select next.
ShapePath removeShapePane(ShapeNode& root, const ShapePath& path);

// Gives every member of a group a size: whole percents in proportion to
// shares, adding up to 100.
void setShapeSizes(ShapeNode& group, std::span<const double> shares);

// base, or base2, base3, ... : a name no pane of the shape has yet.
QString uniquePaneName(const ShapeNode& root, const QString& base);

// The layout as the settings file means it: pane details only for panes of
// the shape that set something, exec only with a command, hold only with
// exec, focus only on a pane of the shape. Two layouts that open the same
// tab are equal once normalized.
LayoutDefinition normalizedLayout(LayoutDefinition layout);

// The layout as TOML: its [layouts.<id>] table and, with pane details, its
// [layouts.<id>.panes] table. No trailing newline.
QString formatLayout(const LayoutDefinition& layout);

} // namespace matute::config
