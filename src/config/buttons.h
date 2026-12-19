// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QLatin1StringView>
#include <QString>
#include <QStringView>

#include <optional>
#include <vector>

namespace matute::config {

// The user's own buttons after the window's action buttons
// (interface.buttons in config.toml): an icon and what a click does.
//
//   interface.buttons = [
//       { icon = "md-rocket", action = "split-right" },
//       { icon = "md-hammer", layout = "dev" },
//       { icon = "md-git", run = "git status" },
//       { icon = "md-pencil", run = "nano ", enter = false },
//   ]

// Buttons the file can list, and the longest shell command of one.
inline constexpr int kMaxButtons = 12;
inline constexpr qsizetype kMaxButtonCommand = 4096;

struct ButtonDefinition {
    enum class Kind {
        // Runs an action, named as in [keybindings] ("split-right").
        Action,
        // Opens a new tab with one of the user's layouts (its id).
        Layout,
        // Types a shell command into the focused pane and presses Enter.
        Run,
    };

    // The icon as written: a [tabs.symbols] value (glyph name, code point,
    // glyph or letter; tab_symbols.h parseTabSymbol).
    QString icon;

    Kind kind = Kind::Action;

    // The action's name, the layout's id or the command line.
    QString command;

    // Run: press Enter after typing the command (false leaves it at the
    // prompt, to finish by hand). Unused by the other kinds.
    bool enter = true;

    friend bool operator==(const ButtonDefinition&, const ButtonDefinition&) = default;
};

// The key a button's command is written under: "action", "layout" or "run".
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

} // namespace matute::config
