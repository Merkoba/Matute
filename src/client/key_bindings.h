// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/custom_shortcuts.h"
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

// A key press as a binding is written (Ctrl+Shift+T; keypad Enter as Enter,
// a letter of another layout as the US key at its place), or nullopt for a
// lone modifier. What the Key Bindings window records.
std::optional<QKeyCombination> boundKeyOf(const QKeyEvent& event);

// The custom shortcut ([keybindings] custom) a key press runs, as its
// index in the settings' customShortcuts; matched like actionForKey.
std::optional<int> customShortcutForKey(const QKeyEvent& event);

// Whether a key press runs anything (an action or a custom shortcut), so it
// must not reach the terminal or a Qt shortcut.
bool isBoundKey(const QKeyEvent& event);

// The action bound to tapping a modifier twice ("ctrl ctrl"), given the
// modifier's key (Qt::Key_Control), if any.
std::optional<Action> actionForDoubleTap(Qt::Key key);

// The custom shortcut bound to tapping a modifier twice, if any.
std::optional<int> customShortcutForDoubleTap(Qt::Key key);

// The action or custom shortcut bound to a middle-button gesture ("middle
// up"), if any.
std::optional<Action> actionForGesture(config::Gesture gesture);
std::optional<int> customShortcutForGesture(config::Gesture gesture);

// Whether any gesture is bound. Without one the middle button is left alone
// (a middle click pastes at once on press).
bool hasGestureBindings();

// The custom shortcuts as of the last setKeyBindings (none before it).
std::span<const config::CustomShortcut> customShortcuts();

// The action's name in menus ("New Tab").
QString actionLabel(Action action);

// The action's keys now (empty: unbound).
std::vector<QKeyCombination> keysFor(Action action);

// The first key as shown in menus and tooltips ("Ctrl+Shift+T"); empty when
// the action is unbound.
QString shortcutText(Action action);

// One line of the Keyboard Shortcuts card: a description and its keys, each
// as keycaps; several keys are alternatives. Related actions bound with
// matching modifiers share a line (e.g. the four focus arrows, Alt+1…8);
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
// checked by test_key_map), the custom shortcuts, and the mouse gestures.
std::vector<HelpSection> helpSections();

} // namespace matute::client
