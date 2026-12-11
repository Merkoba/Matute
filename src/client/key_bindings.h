// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/keybindings.h"

#include <QKeyCombination>
#include <QString>
#include <QStringList>

#include <optional>
#include <span>
#include <vector>

class QKeyEvent;

namespace matute::config {
struct Settings;
}

namespace matute::client {

// The actions and their names, labels and default keys live in
// config/keybindings.h; this is the GUI's live table of what is bound.
using Action = config::Action;
using config::tabNumber;

struct KeyBinding {
    Action action{};
    QKeyCombination keys;
};

// Every bound key, in action order (an action may have several or none).
// The defaults until setKeyBindings is called.
std::span<const KeyBinding> keyBindings();

// Rebuilds the table from the settings ([keybindings] over the defaults).
// Menus and the shortcuts card read it when they open; tooltips set earlier
// need refreshing by their owners.
void setKeyBindings(const config::Settings& settings);

// The action a key press triggers, if any. App bindings are checked before
// anything goes to the terminal. The pressed key matches as Qt reports it
// ("?" for Shift+/) and, when it is a non-ASCII character, a symbol typed
// with Shift or on the digit row, also as the US layout's key at that
// position, so bindings work on other layouts (Latin letters and unshifted
// ASCII punctuation are taken as typed).
std::optional<Action> actionForKey(const QKeyEvent& event);

// The action's name in menus ("New Tab").
QString actionLabel(Action action);

// The action's keys now (empty: unbound).
std::vector<QKeyCombination> keysFor(Action action);

// The first key as shown in menus and tooltips ("Ctrl+Shift+T"); empty when
// the action is unbound.
QString shortcutText(Action action);

// One line of the Keyboard Shortcuts card: a description and its keys, each
// as keycaps; several keys are alternatives. Related actions that still
// have their default keys share a line (the four focus arrows, Alt+1…8);
// mouse gestures have no actions.
struct HelpRow {
    QString label;
    std::vector<QStringList> keys;
    std::vector<Action> actions;
};

struct HelpSection {
    QString title;
    std::vector<HelpRow> rows;
};

// Every action grouped for the Keyboard Shortcuts card (each exactly once;
// checked by test_key_map), plus the mouse gestures.
std::vector<HelpSection> helpSections();

} // namespace matute::client
