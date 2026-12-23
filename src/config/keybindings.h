// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QKeyCombination>
#include <QLatin1StringView>
#include <QString>
#include <QStringList>

#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace matute::config {

// App actions that keys can be bound to ([keybindings] in config.toml). The
// catalogue (keybindings.cpp kActions) names each one for the file, labels
// it for menus and gives its default keys; the GUI runs them.
enum class Action {
    // Handled by the focused TerminalView.
    Copy,
    Paste,
    ScrollPageUp,
    ScrollPageDown,
    ScrollToTop,
    ScrollToBottom,
    PreviousCommand,
    NextCommand,
    CopyCommand,
    CopyCommandOutput,
    Find,

    // Handled by MainWindow (TerminalView forwards them).
    NewTab,
    CloseTab,
    RenameTab,
    ClosePane,
    SplitRight,
    SplitDown,
    SplitLeft,
    SplitUp,
    FocusLeft,
    FocusRight,
    FocusUp,
    FocusDown,
    ResizeLeft,
    ResizeRight,
    ResizeUp,
    ResizeDown,
    ToggleZoom,
    PreviousTab,
    NextTab,
    GoBack,
    MoveTabUp,
    MoveTabDown,
    NewSubtab,
    PreviousSubtab,
    NextSubtab,
    ToggleGroup,
    CloseAllSubtabs,

    // GoToTab1..8 go to that tab, GoToLastTab to the last one; kept consecutive
    // (tabNumber relies on it).
    GoToTab1,
    GoToTab2,
    GoToTab3,
    GoToTab4,
    GoToTab5,
    GoToTab6,
    GoToTab7,
    GoToTab8,
    GoToLastTab,

    FontBigger,
    FontSmaller,
    FontReset,
    ToggleSidebar,
    ToggleFullScreen,
    MainMenu,
    CommandPalette,
    ColorTheme,
    NextBackground,
    Layouts,
    Settings,

    // Keep last (kActionCount).
    Shortcuts,
};

inline constexpr int kActionCount = static_cast<int>(Action::Shortcuts) + 1;

// Keys one action can have in the file.
inline constexpr int kMaxKeysPerAction = 8;

// The 1-based tab of a GoToTab1..8 action, 0 for GoToLastTab, nullopt for
// any other action.
std::optional<int> tabNumber(Action action);

struct ActionSpec {
    Action action{};

    // The key in [keybindings] ("new-tab").
    QLatin1StringView name;

    // Shown in menus, tooltips and the Keyboard Shortcuts card ("New Tab").
    QLatin1StringView label;

    // The default key in file syntax ("ctrl+shift+t"); empty: unbound.
    QLatin1StringView defaultKey;

    // Reference comment after the label (may be empty).
    QLatin1StringView doc;
};

// Every action, in reference order (each exactly once; test_config checks).
std::span<const ActionSpec> actionSpecs();

const ActionSpec& actionSpec(Action action);

// The spec named `name` in [keybindings], or null.
const ActionSpec* findAction(QStringView name);

// Parses a key in file syntax: modifiers (ctrl, alt, shift, super; case
// doesn't matter) and one key joined by "+": "ctrl+shift+t", "alt+1",
// "shift+pageup", "f11", "ctrl+=", "ctrl+shift+?". Fails with a message for
// the user (with a suggestion for a misspelled name). A modifier written twice
// with a space ("ctrl ctrl", "shift shift") is a double tap: the modifier's
// own key with no modifiers (QKeyCombination(Qt::Key_Control)). "middle"
// and a direction ("middle up", "middle left-right") is a mouse gesture
// (gestureKey).
std::expected<QKeyCombination, QString> parseKey(QStringView text);

// The modifier key of a double tap ("ctrl ctrl" is Qt::Key_Control), or
// nullopt for an ordinary key.
std::optional<Qt::Key> doubleTapKey(QKeyCombination key);

// Middle-button mouse gestures ("middle up", "middle up-down"): the button
// held while the pointer moves one way, or one way and back.
enum class Gesture {
    Up,
    Down,
    Left,
    Right,
    UpDown,
    DownUp,
    LeftRight,
    RightLeft,
};

// A gesture bound like a key: parseKey gives this for "middle up". It is a
// key code no keyboard sends, so bindings, conflicts and the Key Bindings
// window treat gestures like any other key.
QKeyCombination gestureKey(Gesture gesture);

// The gesture a bound key stands for, or nullopt for a real key.
std::optional<Gesture> gestureOf(QKeyCombination key);

// A key in file syntax ("ctrl+shift+pageup"), parseKey's inverse.
QString formatKey(QKeyCombination key);

// A key as shown in menus ("Ctrl+Shift+PgUp", "Ctrl Ctrl", "Middle Up-Down").
QString displayKey(QKeyCombination key);

// A key as separate keycaps ({"Ctrl", "Shift", "PgUp"}).
QStringList displayKeyCaps(QKeyCombination key);

// An action's keys as a TOML value: `"ctrl+shift+t"`, a list for several,
// `""` for none.
QString formatKeysValue(const std::vector<QKeyCombination>& keys);

// `name = value` for [keybindings].
QString formatKeyBinding(Action action, const std::vector<QKeyCombination>& keys);

// The default keys of an action (none or one).
std::vector<QKeyCombination> defaultKeys(Action action);

// Why a key can't be an app shortcut (it would stop the terminal getting
// what it types: a letter without Ctrl/Alt/Super, a bare Enter or arrow),
// or empty if it can. Function keys may stand alone, and Shift is enough for
// navigation keys (Shift+PageUp).
QString unsuitableKey(QKeyCombination key);

// For a key typed with Shift on a US keyboard ("?", "!"), the binding with
// Shift added when it is missing (Ctrl+? only arrives as Ctrl+Shift+?);
// nullopt otherwise.
std::optional<QKeyCombination> withNeededShift(QKeyCombination key);

} // namespace matute::config
