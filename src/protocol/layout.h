// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/messages.h"

#include <QJsonObject>
#include <QString>

#include <algorithm>
#include <array>
#include <expected>
#include <iterator>
#include <optional>
#include <utility>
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

    // Leaves only: the pane this one was split from (0 if none), so closing
    // either gives its whole share to the other. Daemon-side bookkeeping, not
    // part of the JSON.
    PaneId splitFrom = 0;

    // Split fields (unused for leaves).
    NodeId id = 0;
    Orientation orientation = Orientation::Horizontal;
    std::vector<LayoutNode> children;
    std::vector<double> ratios;

    // The shares a layout template gave the split, what a double-click on
    // its divider goes back to; one entry per child. Empty (equal shares)
    // for splits made by splitting a pane. A pane added to the split later
    // gets a 0 entry and a closed child takes its entry with it, so closing
    // the added panes again restores the template's shares. Cleared once no
    // template share is left.
    std::vector<double> defaultRatios;

    [[nodiscard]] bool isLeaf() const { return pane != 0; }
    static LayoutNode leaf(PaneId paneId);
    friend bool operator==(const LayoutNode&, const LayoutNode&) = default;
};

// The colors a tab can be given (tab.set_color, tab.create, a layout's
// color), by name; the GUI picks the shade for its light or dark theme.
inline constexpr std::array<QLatin1StringView, 8> kTabColors = {
    QLatin1StringView("red"),
    QLatin1StringView("orange"),
    QLatin1StringView("yellow"),
    QLatin1StringView("green"),
    QLatin1StringView("teal"),
    QLatin1StringView("blue"),
    QLatin1StringView("purple"),
    QLatin1StringView("pink"),
};

// True for one of kTabColors (exact, lowercase).
[[nodiscard]] bool isTabColor(QStringView name);

// True for a tab icon (tab.set_icon, tab.create, a layout's icon): one
// printable character, the icon text a GUI shows (a glyph of its symbols
// font, or a letter or digit shown as the letter). The empty string is not
// an icon (it means automatic).
[[nodiscard]] bool isTabIcon(QStringView icon);

// True for a tab background (tab.set_background): a background.animation
// value's shape, 1 to 32 of a-z, 0-9 and '-'. The daemon only keeps the
// name; which names exist is the GUI's business, and one it doesn't know
// counts as none. The empty string is not a background (it means the
// GUI's own background.animation).
[[nodiscard]] bool isTabBackground(QStringView name);

struct TabLayout {
    TabId id = 0;

    // Effective name: the custom name if set, else the automatic one.
    QString name;
    bool customName = false;
    PaneId focusedPane = 0;
    LayoutNode root;

    // One of kTabColors, or empty for an automatic color. The explicit
    // default keeps GCC's -Wmissing-field-initializers quiet where
    // designated initializers leave it out.
    QString color = {}; // NOLINT(readability-redundant-member-init)

    // An icon chosen for the tab (isTabIcon), or empty for the automatic one.
    QString icon = {}; // NOLINT(readability-redundant-member-init)

    // The animated background the GUI shows behind this tab
    // (isTabBackground), or empty for the user's background.animation. A
    // subtab without one shows its parent's.
    QString background = {}; // NOLINT(readability-redundant-member-init)

    // The tab this one is a subtab of (0: a tab of its own). A parent is
    // never a subtab itself, and its subtabs directly follow it in the list.
    TabId parent = 0;

    // The tab's subtabs are folded away in the sidebar (with
    // tabs.auto-collapse off, where the user folds groups by hand). Only
    // set on a tab that isn't a subtab.
    bool collapsed = false;

    friend bool operator==(const TabLayout&, const TabLayout&) = default;
};

struct Layout {
    std::vector<TabLayout> tabs;
    TabId activeTab = 0;

    friend bool operator==(const Layout&, const Layout&) = default;
};

// Tab groups: a tab and the subtabs that follow it. These work on any tab
// type with `id` and `parent` members (TabLayout, the daemon's own tabs).

// The tab heading `tab`'s group: its parent, or the tab itself.
template <typename Tab>
[[nodiscard]] TabId groupOf(const Tab& tab)
{
    return tab.parent != 0 ? tab.parent : tab.id;
}

// The positions [first, last) of the group headed by the tab at `head`: that
// tab and the subtabs after it.
template <typename Tab>
[[nodiscard]] std::pair<std::size_t, std::size_t> groupRange(const std::vector<Tab>& tabs, std::size_t head)
{
    std::size_t last = head + 1;

    while (last < tabs.size() && tabs[last].parent == tabs[head].id) {
        ++last;
    }

    return {head, last};
}

// Moves a tab to `index` among its siblings (tab.move): a subtab among its
// parent's subtabs, any other tab, taking its subtabs along, among the
// tabs that aren't subtabs. An index past the end is the end. False if
// there is no such tab.
template <typename Tab>
bool moveTabAmongSiblings(std::vector<Tab>& tabs, TabId id, std::size_t index)
{
    const auto found = std::ranges::find(tabs, id, &Tab::id);

    if (found == tabs.end()) {
        return false;
    }

    const auto position = static_cast<std::size_t>(found - tabs.begin());
    using Difference = typename std::vector<Tab>::difference_type;

    if (found->parent != 0) {
        const auto head = static_cast<std::size_t>(std::ranges::find(tabs, found->parent, &Tab::id) - tabs.begin());

        // A subtab without its parent (never built by the daemon) stays put.
        if (head >= position) {
            return true;
        }

        const auto [first, last] = groupRange(tabs, head);
        const std::size_t target = std::min(first + 1 + index, last - 1);
        Tab moved = std::move(*found);
        tabs.erase(found);
        tabs.insert(tabs.begin() + static_cast<Difference>(target), std::move(moved));
        return true;
    }

    const auto [first, last] = groupRange(tabs, position);
    std::vector<Tab> block(std::make_move_iterator(tabs.begin() + static_cast<Difference>(first)), std::make_move_iterator(tabs.begin() + static_cast<Difference>(last)));
    tabs.erase(tabs.begin() + static_cast<Difference>(first), tabs.begin() + static_cast<Difference>(last));

    // In front of the tab that is now the index-th one of its kind.
    auto target = tabs.begin();

    for (std::size_t seen = 0; target != tabs.end(); ++target) {
        if (target->parent != 0) {
            continue;
        }

        if (seen == index) {
            break;
        }

        ++seen;
    }

    tabs.insert(target, std::make_move_iterator(block.begin()), std::make_move_iterator(block.end()));
    return true;
}

// What tab.create builds from its "layout" param (docs/protocol.md §5.1):
// a split tree without ids, each pane with an optional start directory,
// a command (typed into its shell, or run in its place), and a focus flag.
// Splits have 2 or more
// children; ratios match them (rescaled to sum 1 when parsed).
struct LayoutTemplate {
    Orientation orientation = Orientation::Horizontal;
    std::vector<LayoutTemplate> children;
    std::vector<double> ratios;

    // Panes only. cwd: absolute, or relative to the tab's directory (empty:
    // the tab's directory). command: typed into the shell line by line
    // ("\n" separates lines), each followed by Enter. exec: the command runs
    // in place of the pane's shell instead, so the pane closes when it ends.
    // hold (exec panes): the pane stays after the command ended, showing its
    // last output and exit status, until Enter is pressed.
    QString cwd;
    QString command;
    bool exec = false;
    bool hold = false;
    bool focus = false;

    [[nodiscard]] bool isPane() const { return children.empty(); }
    friend bool operator==(const LayoutTemplate&, const LayoutTemplate&) = default;
};

// Bounds of a template: panes, nesting, and the length of cwd/command.
inline constexpr int kMaxTemplatePanes = 16;
inline constexpr int kMaxTemplateDepth = 8;
inline constexpr qsizetype kMaxTemplateText = 4096;

// Subtabs one tab.create opens with its tab.
inline constexpr int kMaxTabSubtabs = 16;

// Bounds the layout parsers accept. The daemon must never build a layout
// beyond them, or the GUI would reject it.
inline constexpr int kMaxLayoutDepth = 32;
inline constexpr qsizetype kMaxSplitChildren = 64;
inline constexpr qsizetype kMaxLayoutTabs = 1024;

// How big a template tree its parser accepts: panes in total, nesting, and
// children of one split.
struct TemplateLimits {
    int panes = kMaxTemplatePanes;
    int depth = kMaxTemplateDepth;
    qsizetype children = kMaxTemplatePanes;
};

// For a tab the daemon saved itself (daemon/session_store.h): whatever a tab
// can grow to by splitting, which is more than tab.create accepts.
inline constexpr TemplateLimits kSavedTabLimits{
    .panes = 1024,
    .depth = kMaxLayoutDepth,
    .children = kMaxSplitChildren,
};

QJsonObject toJson(const LayoutTemplate& layout);

// Validates the whole tree (bounds, ratios, at most one focused pane).
// The default limits are those of tab.create.
std::expected<LayoutTemplate, QString> layoutTemplateFromJson(const QJsonObject& object, const TemplateLimits& limits = {});

// JSON (docs/protocol.md §4.1). The parsers validate structure, ids, ratios
// and nesting depth, and never trust the input.
QJsonObject toJson(const LayoutNode& node);
QJsonObject toJson(const Layout& layout);
std::expected<LayoutNode, QString> layoutNodeFromJson(const QJsonObject& object);
std::expected<Layout, QString> layoutFromJson(const QJsonObject& object);

// Pure tree operations, used by the daemon and unit-tested.

[[nodiscard]] bool containsPane(const LayoutNode& root, PaneId pane);

// True if the tree stays within kMaxLayoutDepth (depth is that of `node`,
// 0 for a tab's root) and kMaxSplitChildren, so the parsers accept it.
[[nodiscard]] bool withinLimits(const LayoutNode& node, int depth = 0);

// Panes in depth-first, left-to-right / top-to-bottom order.
[[nodiscard]] std::vector<PaneId> panesInOrder(const LayoutNode& root);

// Inserts newPane next to target: after it, or before it (left / above) when
// `before` is set. If target's parent already splits in the requested
// orientation the new pane becomes a sibling sharing target's space;
// otherwise target is replaced by a new split (id newSplitId) holding both.
// A sibling added to a split with defaultRatios gets a 0 (added) entry.
// The new leaf's splitFrom is set to target.
// Returns false if target is not in the tree.
bool splitPane(LayoutNode& root, PaneId target, PaneId newPane, Orientation orientation, NodeId newSplitId, bool before = false);

enum class RemoveResult {
    NotFound,
    Removed,

    // The pane was the only one: the caller should drop the whole tab.
    Empty,
};

// Removes a pane and normalizes the tree. Its space goes back to the sibling
// it was split from (or one split off it), restoring the sizes from before
// the split; otherwise to all siblings proportionally. Its defaultRatios
// entry is dropped, the siblings keep theirs.
RemoveResult removePane(LayoutNode& root, PaneId pane);

// Exchanges the places of two panes, each keeping the size of the place it
// takes. The trees may be the same one or two tabs'. Neither pane stays tied
// to the pane it was split from. False (nothing changed) unless a is in
// rootA and b in rootB.
bool swapPanes(LayoutNode& rootA, PaneId a, LayoutNode& rootB, PaneId b);

// Restores the invariants listed on LayoutNode.
void normalize(LayoutNode& node);

// Replaces the ratios of split `node`. Ratios must match the child count and be
// positive and finite; they are rescaled to sum to 1.
bool setRatios(LayoutNode& root, NodeId node, std::vector<double> ratios);

// The ratios the split `node` resets to (double-click on its divider): its
// defaultRatios while they match its children, else equal shares. Panes added
// after the template (0 entries) get 1/n each and the template's panes share
// the rest in their template proportions. Nullopt if there is no such split.
[[nodiscard]] std::optional<std::vector<double>> resetRatios(const LayoutNode& root, NodeId node);

} // namespace matute::protocol
