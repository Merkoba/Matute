// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/buttons.h"

#include <QKeyCombination>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <optional>
#include <vector>

namespace matute::config {

// The user's own shortcuts ([keybindings] custom in config.toml): keys that
// type a shell command into the focused pane, open a new tab with one of
// the user's layouts, or run a combo of several commands. The actions
// themselves are bound by name in the same section; these are for what has
// no action.
//
//   [keybindings]
//   custom = [
//       { keys = "ctrl+alt+g", run = "git status" },
//       { keys = ["ctrl+alt+e", "f9"], run = "nano ", enter = false },
//       { keys = "ctrl+alt+d", layout = "dev" },
//       { keys = "ctrl+alt+c", combo = "new-subtab => run claude" },
//   ]

// Shortcuts the file can list.
inline constexpr int kMaxCustomShortcuts = 32;

struct CustomShortcut {
    // Its keys (as many as an action may have, kMaxKeysPerAction).
    std::vector<QKeyCombination> keys;

    // What it runs: ButtonKind::Run, Layout or Combo (never a single
    // action: those are bound by name).
    ButtonCommand command{.kind = ButtonKind::Run, .command = {}, .enter = true};

    friend bool operator==(const CustomShortcut&, const CustomShortcut&) = default;
};

// The shortcuts as the TOML value of custom: "[]", or one inline table per
// line.
QString formatCustomShortcuts(const std::vector<CustomShortcut>& shortcuts);

// What a shortcut runs, for menus, lists and messages ("git status", "New
// Tab: dev"): one line, cut at 80 characters.
QString describeCustomShortcut(const CustomShortcut& shortcut);

// Where a layout's id is being typed in a settings file: the cursor
// (`position`) is inside the opening quote of a layout string of an inline
// table of the [keybindings] custom list, with no closing quote before it.
// `start` is where the value's text begins and `typed` the text up to the
// cursor.
struct ShortcutCompletion {
    qsizetype start = 0;
    QString typed;
};

std::optional<ShortcutCompletion> customShortcutCompletionAt(QStringView text, qsizetype position);

// The ids of the [layouts.<id>] sections of a settings file's text, in file
// order. Read from the lines, so a file that doesn't parse while a value is
// being typed still has them.
QStringList layoutIdsIn(QStringView text);

} // namespace matute::config
