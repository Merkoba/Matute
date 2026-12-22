// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

#include <expected>
#include <map>
#include <optional>
#include <vector>

namespace matute::config {

// Tab layouts from config.toml ([layouts.<id>]): a shape written in a small
// expression language plus optional details per pane.
//
//   shape = "editor:60 / (shell | logs | tests)"
//
// "|" puts panes side by side, "/" stacks them, parentheses group, and
// ":N" gives a pane or group N percent of its group (the others share the
// rest evenly). Pane names are letters, digits, "_" and "-"; "_" alone is an
// unnamed shell. Mixing "|" and "/" in one group needs parentheses, so there
// is no precedence to remember.

// Within the daemon's tab.create template bounds (protocol::kMaxTemplatePanes,
// kMaxTemplateDepth; checked in ctl/layout_template.cpp): N nested parentheses
// put panes N + 1 levels deep.
inline constexpr int kMaxLayoutPanes = 16;
inline constexpr int kMaxShapeDepth = 7;

// Subtabs one layout can name (protocol::kMaxTabSubtabs; checked in
// ctl/layout_template.cpp).
inline constexpr int kMaxLayoutSubtabs = 16;

// Longest name, cwd or command string in a layout (also kMaxTemplateText).
inline constexpr qsizetype kMaxLayoutText = 4096;
inline constexpr qsizetype kMaxShapeLength = 1024;

struct ShapeNode {
    enum class Kind {
        Pane,

        // Children left to right ("|").
        SideBySide,

        // Children top to bottom ("/").
        Stacked,
    };

    Kind kind = Kind::Pane;

    // A pane's name; empty for "_".
    QString name;

    // Percent of the parent group (":60"); unset shares the rest.
    std::optional<double> size;

    // A group's children (two or more).
    std::vector<ShapeNode> children;

    [[nodiscard]] bool isPane() const { return kind == Kind::Pane; }
    friend bool operator==(const ShapeNode&, const ShapeNode&) = default;
};

// Where a shape is wrong: a range in the shape text and what to fix.
struct ShapeError {
    qsizetype offset = 0;
    qsizetype length = 0;
    QString message;
};

// Parses a shape (limits: kMaxShapeLength characters, kMaxLayoutPanes panes,
// kMaxShapeDepth nested parentheses). Sizes in a group must leave room for
// its unsized members, and add up to 100 when every member is sized.
std::expected<ShapeNode, ShapeError> parseShape(QStringView text);

// A group's children's shares, summing to 1: sizes as fractions, the rest
// split evenly between the unsized children.
std::vector<double> shapeRatios(const ShapeNode& group);

// The panes in order (left to right, top to bottom).
std::vector<const ShapeNode*> shapePanes(const ShapeNode& root);

// [layouts.<id>.panes.<name>]
struct LayoutPane {
    // Typed into the pane's shell once it starts. A list of commands (or a
    // multi-line string) is kept as lines separated by "\n", typed one by one.
    QString command;

    // Run the command in place of the pane's shell: the pane closes when it
    // ends. Needs a command.
    bool exec = false;

    // With exec: keep the pane after the command ended (its last output and
    // exit status stay visible) until Enter is pressed.
    bool hold = false;

    // Where the pane starts; relative paths are under the layout's cwd.
    QString cwd;

    friend bool operator==(const LayoutPane&, const LayoutPane&) = default;
};

// [layouts.<id>]
struct LayoutDefinition {
    // The table key ("dev"), shown in the New Tab picker.
    QString id;

    // The shape as written, and parsed.
    QString shapeText;
    ShapeNode shape;

    // The tab's name (empty: automatic, like any tab).
    QString name;

    // The tab's color, one of protocol::kTabColors (empty: automatic, like
    // any tab).
    QString color;

    // The tab's icon as written: a [tabs.symbols] value (glyph name, code
    // point, glyph or letter; tab_symbols.h parseTabSymbol). Empty:
    // automatic, like any tab.
    QString icon;

    // The tab's own animated background, one of kBackgroundAnimations
    // (empty: [tabs.backgrounds] or background.animation, like any tab).
    QString background;

    // Where every pane starts unless it says otherwise (empty: the current
    // tab's directory, like New Tab).
    QString cwd;

    // The pane that gets the focus (empty: the first).
    QString focus;

    // Other layouts (by id) opened as this tab's subtabs, in this order.
    // One level: the subtabs those layouts name themselves are not opened.
    QStringList subtabs;

    std::map<QString, LayoutPane> panes;

    friend bool operator==(const LayoutDefinition&, const LayoutDefinition&) = default;
};

// "~" and "~/..." to the home directory; anything else unchanged.
QString expandHome(const QString& path);

// The reverse of expandHome: the home directory as "~", a path under it as
// "~/...", anything else unchanged.
QString shortenHome(const QString& path);

} // namespace matute::config
