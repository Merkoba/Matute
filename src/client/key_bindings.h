// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QKeyCombination>
#include <QString>

#include <optional>
#include <span>

class QKeyEvent;

namespace matute::client {

// App actions bound to keys. The table in key_bindings.cpp is the single
// place keys are assigned (so they can become configurable later).
enum class Action {
    // Handled by the focused TerminalView.
    Copy,
    Paste,

    // Handled by MainWindow (TerminalView forwards them).
    NewTab,
    ClosePane,
    SplitRight,
    SplitDown,
    FocusLeft,
    FocusRight,
    FocusUp,
    FocusDown,
    PreviousTab,
    NextTab,
    ToggleSidebar,
    ToggleFullScreen,
    MainMenu,
    Settings,
};

struct KeyBinding {
    Action action;
    QKeyCombination keys;

    // Shown in menus and tooltips.
    QString label;
};

std::span<const KeyBinding> keyBindings();

// The action a key press triggers, if any. App bindings are checked before
// anything goes to the terminal.
std::optional<Action> actionForKey(const QKeyEvent& event);

// The binding of an action (every action has exactly one).
const KeyBinding& bindingFor(Action action);

// The shortcut as shown in menus and tooltips ("Ctrl+Shift+T").
QString shortcutText(Action action);

} // namespace matute::client
