// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QLatin1StringView>
#include <QString>
#include <QStringView>

#include <optional>
#include <vector>

class QRegularExpression;

namespace matute::config {

// The user's own buttons after the window's action buttons
// (interface.buttons in config.toml): an icon and what a click does.
//
//   interface.buttons = [
//       { icon = "md-rocket", action = "split-right" },
//       { icon = "md-hammer", layout = "dev" },
//       { icon = "md-git", run = "git status" },
//       { icon = "md-pencil", run = "nano ", enter = false },
//       { icon = "md-arrow-right", action = "split-right", middle = { action = "split-left" } },
//       { icon = "md-robot", combo = "new-subtab => run claude" },
//   ]

// Buttons the file can list, and the longest shell command of one.
inline constexpr int kMaxButtons = 12;
inline constexpr qsizetype kMaxButtonCommand = 4096;

// What a click on a button runs.
enum class ButtonKind {
    // Runs an action, named as in [keybindings] ("split-right").
    Action,
    // Opens a new tab with one of the user's layouts (its id).
    Layout,
    // Types a shell command into the focused pane and presses Enter.
    Run,
    // Runs several of the above in order (combo.h has the syntax).
    Combo,
};

// What a middle click on a button runs (`middle = { ... }`): the same
// choices as the click itself.
struct ButtonCommand {
    ButtonKind kind = ButtonKind::Action;

    // The action's name, the layout's id, the command line or the combo.
    QString command;

    // Run: press Enter after typing the command.
    bool enter = true;

    friend bool operator==(const ButtonCommand&, const ButtonCommand&) = default;
};

struct ButtonDefinition {
    using Kind = ButtonKind;

    // The icon as written: a [tabs.symbols] value (glyph name, code point,
    // glyph or letter; tab_symbols.h parseTabSymbol).
    QString icon;

    Kind kind = Kind::Action;

    // The action's name, the layout's id, the command line or the combo.
    QString command;

    // Run: press Enter after typing the command (false leaves it at the
    // prompt, to finish by hand). Unused by the other kinds.
    bool enter = true;

    // What a middle click runs; nothing when unset.
    std::optional<ButtonCommand> middle = {}; // NOLINT(readability-redundant-member-init)

    // The click's own command (kind, command, enter).
    [[nodiscard]] ButtonCommand click() const { return ButtonCommand{.kind = kind, .command = command, .enter = enter}; }

    friend bool operator==(const ButtonDefinition&, const ButtonDefinition&) = default;
};

// The key a button's command is written under: "action", "layout", "run" or
// "combo".
QLatin1StringView buttonKindKey(ButtonDefinition::Kind kind);

// The buttons as the TOML value of interface.buttons: "[]", or one inline
// table per line.
QString formatButtons(const std::vector<ButtonDefinition>& buttons);

// Where a value of a button is being typed in a settings file: the cursor
// (`position`) is inside the opening quote of an icon or action string of an
// inline table of the interface.buttons list, with no closing quote before
// it. `start` is where the value's text begins and `typed` the text up to
// the cursor.
struct ButtonCompletion {
    enum class Field {
        Icon,
        Action,
    };

    Field field = Field::Icon;
    qsizetype start = 0;
    QString typed;
};

std::optional<ButtonCompletion> buttonCompletionAt(QStringView text, qsizetype position);

// True if the line starting at lineStart is inside a list of inline tables
// whose first line matches `opening` ("buttons = ["): it is that line, or
// only lines of the list's tables, blank lines and comments lie between it
// and that line. For completing values typed in such a list.
bool insideInlineTableList(QStringView text, qsizetype lineStart, const QRegularExpression& opening);

} // namespace matute::config
