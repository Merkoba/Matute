// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/messages.h"

#include <QJsonObject>
#include <QString>

#include <expected>
#include <vector>

namespace matute::protocol {

// Horizontal = children side by side (split right), Vertical = stacked (split down).
enum class Orientation {
    Horizontal,
    Vertical,
};

// One node of a tab's split tree: either a pane leaf or an n-ary split.
// Invariants after normalize(): splits have >= 2 children, no split has a
// child split with the same orientation, ratios are positive and sum to 1.
struct LayoutNode {
    // Non-zero for leaves.
    PaneId pane = 0;

    // Split fields (unused for leaves).
    NodeId id = 0;
    Orientation orientation = Orientation::Horizontal;
    std::vector<LayoutNode> children;
    std::vector<double> ratios;

    [[nodiscard]] bool isLeaf() const { return pane != 0; }
    static LayoutNode leaf(PaneId paneId);
    friend bool operator==(const LayoutNode&, const LayoutNode&) = default;
};

struct TabLayout {
    TabId id = 0;

    // Effective name: the custom name if set, else the automatic one.
    QString name;
    bool customName = false;
    PaneId focusedPane = 0;
    LayoutNode root;

    friend bool operator==(const TabLayout&, const TabLayout&) = default;
};

struct Layout {
    std::vector<TabLayout> tabs;
    TabId activeTab = 0;

    friend bool operator==(const Layout&, const Layout&) = default;
};

// JSON (docs/protocol.md §4.1). The parsers validate structure, ids, ratios
// and nesting depth, and never trust the input.
QJsonObject toJson(const LayoutNode& node);
QJsonObject toJson(const Layout& layout);
std::expected<LayoutNode, QString> layoutNodeFromJson(const QJsonObject& object);
std::expected<Layout, QString> layoutFromJson(const QJsonObject& object);

// Pure tree operations, used by the daemon and unit-tested.

[[nodiscard]] bool containsPane(const LayoutNode& root, PaneId pane);

// Panes in depth-first, left-to-right / top-to-bottom order.
[[nodiscard]] std::vector<PaneId> panesInOrder(const LayoutNode& root);

// Inserts newPane next to target (after it). If target's parent already splits
// in the requested orientation the new pane becomes a sibling sharing target's
// space; otherwise target is replaced by a new split (id newSplitId) holding
// both. Returns false if target is not in the tree.
bool splitPane(LayoutNode& root, PaneId target, PaneId newPane, Orientation orientation, NodeId newSplitId);

enum class RemoveResult {
    NotFound,
    Removed,

    // The pane was the only one: the caller should drop the whole tab.
    Empty,
};

// Removes a pane, gives its space to its siblings proportionally and
// normalizes the tree.
RemoveResult removePane(LayoutNode& root, PaneId pane);

// Restores the invariants listed on LayoutNode.
void normalize(LayoutNode& node);

// Replaces the ratios of split `node`. Ratios must match the child count and be
// positive and finite; they are rescaled to sum to 1.
bool setRatios(LayoutNode& root, NodeId node, std::vector<double> ratios);

} // namespace matute::protocol
