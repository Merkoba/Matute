// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/keybindings.h"

#include "config/schema.h"

#include <algorithm>
#include <array>
#include <utility>

namespace matute::config {

namespace {

using namespace Qt::StringLiterals;

// Every action, in reference order.
constexpr std::array kActions = {
    // Tabs
    ActionSpec{
        .action = Action::NewTab,
        .name = "new-tab"_L1,
        .label = "New Tab"_L1,
        .defaultKey = "ctrl+shift+t"_L1,
        .doc = "A single-pane tab in the focused pane's directory."_L1,
    },
    ActionSpec{
        .action = Action::CloseTab,
        .name = "close-tab"_L1,
        .label = "Close Tab"_L1,
        .defaultKey = {},
        .doc = "Asks first when something runs in it (always with tabs.confirm-close)."_L1,
    },
    ActionSpec{
        .action = Action::RenameTab,
        .name = "rename-tab"_L1,
        .label = "Rename Tab"_L1,
        .defaultKey = {},
        .doc = "Edits the active tab's name in the sidebar (shown for the edit if hidden). An empty name goes back to the automatic one."_L1,
    },
    ActionSpec{
        .action = Action::PreviousTab,
        .name = "previous-tab"_L1,
        .label = "Previous Tab"_L1,
        .defaultKey = {},
        .doc = "Previous Tab and Next Tab step through the sidebar's rows: subtabs that show are stops like any tab, a collapsed group is one stop and opens on the tab used last."_L1,
    },
    ActionSpec{
        .action = Action::NextTab,
        .name = "next-tab"_L1,
        .label = "Next Tab"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::GoBack,
        .name = "go-back"_L1,
        .label = "Go Back"_L1,
        .defaultKey = {},
        .doc = "Goes to the tab used before this one; again within a second goes further back through the recently used tabs (also: the Go Back button)."_L1,
    },
    ActionSpec{
        .action = Action::MoveTabUp,
        .name = "move-tab-up"_L1,
        .label = "Move Tab Up"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::MoveTabDown,
        .name = "move-tab-down"_L1,
        .label = "Move Tab Down"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::NewSubtab,
        .name = "new-subtab"_L1,
        .label = "New Subtab"_L1,
        .defaultKey = {},
        .doc = "A tab under the active one (under its parent, from a subtab), in the focused pane's directory."_L1,
    },
    ActionSpec{
        .action = Action::PreviousSubtab,
        .name = "previous-subtab"_L1,
        .label = "Previous Subtab"_L1,
        .defaultKey = {},
        .doc = "Steps through the active tab's group: the tab and its subtabs, also while the group is collapsed."_L1,
    },
    ActionSpec{.action = Action::NextSubtab, .name = "next-subtab"_L1, .label = "Next Subtab"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{
        .action = Action::ToggleGroup,
        .name = "toggle-group"_L1,
        .label = "Collapse or Expand Group"_L1,
        .defaultKey = {},
        .doc = "Folds the subtabs of the active tab's group into one row in the sidebar, or shows them again. Does nothing with tabs.auto-collapse on."_L1,
    },
    ActionSpec{
        .action = Action::CloseAllSubtabs,
        .name = "close-all-subtabs"_L1,
        .label = "Close All Subtabs"_L1,
        .defaultKey = {},
        .doc = "Closes the subtabs of every group after one confirmation; their tabs stay."_L1,
    },
    ActionSpec{.action = Action::GoToTab1, .name = "go-to-tab-1"_L1, .label = "Go to Tab 1"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab2, .name = "go-to-tab-2"_L1, .label = "Go to Tab 2"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab3, .name = "go-to-tab-3"_L1, .label = "Go to Tab 3"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab4, .name = "go-to-tab-4"_L1, .label = "Go to Tab 4"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab5, .name = "go-to-tab-5"_L1, .label = "Go to Tab 5"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab6, .name = "go-to-tab-6"_L1, .label = "Go to Tab 6"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab7, .name = "go-to-tab-7"_L1, .label = "Go to Tab 7"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::GoToTab8, .name = "go-to-tab-8"_L1, .label = "Go to Tab 8"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{
        .action = Action::GoToLastTab,
        .name = "go-to-last-tab"_L1,
        .label = "Go to Last Tab"_L1,
        .defaultKey = {},
        .doc = {},
    },
    // Panes
    ActionSpec{
        .action = Action::SplitRight,
        .name = "split-right"_L1,
        .label = "Split Right"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::SplitDown,
        .name = "split-down"_L1,
        .label = "Split Down"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::SplitLeft,
        .name = "split-left"_L1,
        .label = "Split Left"_L1,
        .defaultKey = {},
        .doc = "The new pane goes left of the focused one (also: middle-click the Split Right button)."_L1,
    },
    ActionSpec{
        .action = Action::SplitUp,
        .name = "split-up"_L1,
        .label = "Split Up"_L1,
        .defaultKey = {},
        .doc = "The new pane goes above the focused one (also: middle-click the Split Down button)."_L1,
    },
    ActionSpec{
        .action = Action::ClosePane,
        .name = "close-pane"_L1,
        .label = "Close Pane"_L1,
        .defaultKey = "ctrl+shift+w"_L1,
        .doc = "The last pane of a tab closes the tab. Asks first when a program other than the shell runs in it."_L1,
    },
    ActionSpec{.action = Action::FocusLeft, .name = "focus-left"_L1, .label = "Focus Pane Left"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::FocusRight, .name = "focus-right"_L1, .label = "Focus Pane Right"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::FocusUp, .name = "focus-up"_L1, .label = "Focus Pane Up"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::FocusDown, .name = "focus-down"_L1, .label = "Focus Pane Down"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{
        .action = Action::ResizeLeft,
        .name = "move-divider-left"_L1,
        .label = "Move Divider Left"_L1,
        .defaultKey = {},
        .doc = "Moves the divider next to the focused pane a few cells."_L1,
    },
    ActionSpec{.action = Action::ResizeRight, .name = "move-divider-right"_L1, .label = "Move Divider Right"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::ResizeUp, .name = "move-divider-up"_L1, .label = "Move Divider Up"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::ResizeDown, .name = "move-divider-down"_L1, .label = "Move Divider Down"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{
        .action = Action::ToggleZoom,
        .name = "zoom-pane"_L1,
        .label = "Zoom Pane"_L1,
        .defaultKey = {},
        .doc = "The focused pane fills its tab; again to show the split. Moving the focus ends the zoom."_L1,
    },
    // Terminal
    ActionSpec{.action = Action::Copy, .name = "copy"_L1, .label = "Copy"_L1, .defaultKey = "ctrl+shift+c"_L1, .doc = {}},
    ActionSpec{.action = Action::Paste, .name = "paste"_L1, .label = "Paste"_L1, .defaultKey = "ctrl+shift+v"_L1, .doc = {}},
    ActionSpec{
        .action = Action::ScrollPageUp,
        .name = "scroll-page-up"_L1,
        .label = "Scroll Page Up"_L1,
        .defaultKey = "shift+pageup"_L1,
        .doc = {},
    },
    ActionSpec{
        .action = Action::ScrollPageDown,
        .name = "scroll-page-down"_L1,
        .label = "Scroll Page Down"_L1,
        .defaultKey = "shift+pagedown"_L1,
        .doc = {},
    },
    ActionSpec{
        .action = Action::ScrollToTop,
        .name = "scroll-to-top"_L1,
        .label = "Scroll to Top"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::ScrollToBottom,
        .name = "scroll-to-bottom"_L1,
        .label = "Scroll to Bottom"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::PreviousCommand,
        .name = "previous-command"_L1,
        .label = "Previous Command"_L1,
        .defaultKey = {},
        .doc = "Mark the last command run in the pane (its prompt lights up); again goes to the one before, "
               "scrolling when it is out of view. Copy Command and Copy Command Output then copy the marked one. "
               "Needs a shell that marks its prompts (OSC 133): fish does by itself."_L1,
    },
    ActionSpec{
        .action = Action::NextCommand,
        .name = "next-command"_L1,
        .label = "Next Command"_L1,
        .defaultKey = {},
        .doc = "Mark the command after the marked one; after the last one the mark goes away."_L1,
    },
    ActionSpec{
        .action = Action::CopyCommand,
        .name = "copy-command"_L1,
        .label = "Copy Command"_L1,
        .defaultKey = {},
        .doc = "Copy what was typed for the last command, or for the one Previous Command marked."_L1,
    },
    ActionSpec{
        .action = Action::CopyCommandOutput,
        .name = "copy-command-output"_L1,
        .label = "Copy Command Output"_L1,
        .defaultKey = {},
        .doc = "Copy everything the last command printed, or the one Previous Command marked."_L1,
    },
    ActionSpec{
        .action = Action::Find,
        .name = "find"_L1,
        .label = "Find"_L1,
        .defaultKey = {},
        .doc = "Find text in the focused pane, history included: Enter goes to the previous match (up), "
               "Shift+Enter to the next, Escape closes."_L1,
    },
    ActionSpec{
        .action = Action::FontBigger,
        .name = "font-bigger"_L1,
        .label = "Bigger Font"_L1,
        .defaultKey = {},
        .doc = "Font size changes last until Matute closes; font.size sets it for good."_L1,
    },
    ActionSpec{.action = Action::FontSmaller, .name = "font-smaller"_L1, .label = "Smaller Font"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{.action = Action::FontReset, .name = "font-reset"_L1, .label = "Reset Font Size"_L1, .defaultKey = {}, .doc = {}},
    // Window
    ActionSpec{
        .action = Action::ToggleSidebar,
        .name = "toggle-sidebar"_L1,
        .label = "Toggle Sidebar"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{
        .action = Action::ToggleFullScreen,
        .name = "toggle-fullscreen"_L1,
        .label = "Toggle Fullscreen"_L1,
        .defaultKey = {},
        .doc = {},
    },
    ActionSpec{.action = Action::MainMenu, .name = "main-menu"_L1, .label = "Main Menu"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{
        .action = Action::CommandPalette,
        .name = "command-palette"_L1,
        .label = "Command Palette"_L1,
        .defaultKey = {},
        .doc = "A list of every action, your tabs and your layouts to type into and run, with or without a "
               "shortcut (also in the main menu)."_L1,
    },
    ActionSpec{
        .action = Action::ColorTheme,
        .name = "color-theme"_L1,
        .label = "Color Theme"_L1,
        .defaultKey = {},
        .doc = "The menu of built-in terminal color schemes (colors.theme; also in the main menu)."_L1,
    },
    ActionSpec{
        .action = Action::NextBackground,
        .name = "next-background"_L1,
        .label = "Next Background"_L1,
        .defaultKey = {},
        .doc = "The next background animation (background.animation). With \"random\" it picks another one now "
               "and stays random."_L1,
    },
    ActionSpec{
        .action = Action::Layouts,
        .name = "layouts"_L1,
        .label = "Layouts"_L1,
        .defaultKey = {},
        .doc = "The window that adds, edits and removes tab layouts (also in the main menu and the New Tab picker)."_L1,
    },
    ActionSpec{.action = Action::Settings, .name = "settings"_L1, .label = "Settings"_L1, .defaultKey = {}, .doc = {}},
    ActionSpec{
        .action = Action::Shortcuts,
        .name = "shortcuts"_L1,
        .label = "Keyboard Shortcuts"_L1,
        .defaultKey = {},
        .doc = "The card listing every shortcut (also the Shortcuts button of the Key Bindings window)."_L1,
    },
};

// Named keys: the file name, the name shown in menus, the Qt key.
struct NamedKey {
    QLatin1StringView name;
    QLatin1StringView display;
    Qt::Key key{};
};

constexpr std::array kNamedKeys = {
    NamedKey{"left"_L1, "Left"_L1, Qt::Key_Left},
    NamedKey{"right"_L1, "Right"_L1, Qt::Key_Right},
    NamedKey{"up"_L1, "Up"_L1, Qt::Key_Up},
    NamedKey{"down"_L1, "Down"_L1, Qt::Key_Down},
    NamedKey{"home"_L1, "Home"_L1, Qt::Key_Home},
    NamedKey{"end"_L1, "End"_L1, Qt::Key_End},
    NamedKey{"pageup"_L1, "PgUp"_L1, Qt::Key_PageUp},
    NamedKey{"pagedown"_L1, "PgDn"_L1, Qt::Key_PageDown},
    NamedKey{"insert"_L1, "Ins"_L1, Qt::Key_Insert},
    NamedKey{"delete"_L1, "Del"_L1, Qt::Key_Delete},
    NamedKey{"backspace"_L1, "Backspace"_L1, Qt::Key_Backspace},
    NamedKey{"tab"_L1, "Tab"_L1, Qt::Key_Tab},
    NamedKey{"enter"_L1, "Enter"_L1, Qt::Key_Return},
    NamedKey{"escape"_L1, "Esc"_L1, Qt::Key_Escape},
    NamedKey{"space"_L1, "Space"_L1, Qt::Key_Space},
    NamedKey{"plus"_L1, "+"_L1, Qt::Key_Plus},
};

// Other spellings accepted in the file (never written back).
constexpr std::array kKeyAliases = {
    NamedKey{"pgup"_L1, {}, Qt::Key_PageUp},
    NamedKey{"pgdn"_L1, {}, Qt::Key_PageDown},
    NamedKey{"pgdown"_L1, {}, Qt::Key_PageDown},
    NamedKey{"ins"_L1, {}, Qt::Key_Insert},
    NamedKey{"del"_L1, {}, Qt::Key_Delete},
    NamedKey{"return"_L1, {}, Qt::Key_Return},
    NamedKey{"esc"_L1, {}, Qt::Key_Escape},
};

constexpr int kMaxFunctionKey = 24;

// Punctuation keys are written as themselves ("ctrl+=", "ctrl+shift+?").
// Their Qt keys have the character's code.
constexpr QLatin1StringView kPunctuation = "`-=[]\\;',./~!@#$%^&*()_+{}|:\"<>?"_L1;

// What Shift types on a US keyboard for each unshifted key, as pairs
// "unshifted shifted".
constexpr QLatin1StringView kUsShift = "`~1!2@3#4$5%6^7&8*9(0)-_=+[{]}\\|;:'\",<.>/?"_L1;

struct Modifier {
    QLatin1StringView name;
    Qt::KeyboardModifier modifier{};
};

// In the order keys are written and shown.
constexpr std::array kModifiers = {
    Modifier{"ctrl"_L1, Qt::ControlModifier},
    Modifier{"alt"_L1, Qt::AltModifier},
    Modifier{"shift"_L1, Qt::ShiftModifier},
    Modifier{"super"_L1, Qt::MetaModifier},
};

constexpr std::array kModifierAliases = {
    Modifier{"control"_L1, Qt::ControlModifier},
    Modifier{"meta"_L1, Qt::MetaModifier},
};

// The key a modifier itself sends, for double taps ("ctrl ctrl").
struct TapKey {
    Qt::KeyboardModifier modifier{};
    Qt::Key key{};
};

constexpr std::array kTapKeys = {
    TapKey{Qt::ControlModifier, Qt::Key_Control},
    TapKey{Qt::AltModifier, Qt::Key_Alt},
    TapKey{Qt::ShiftModifier, Qt::Key_Shift},
    TapKey{Qt::MetaModifier, Qt::Key_Meta},
};

// The button word of a gesture ("middle up").
constexpr QLatin1StringView kGestureButton = "middle"_L1;

// Gesture key codes: inside Qt's key range (below Qt::Key_unknown) but in a
// block no keyboard or Qt key uses, one per Gesture.
constexpr int kGestureKeyBase = 0x01fffe00;

struct GestureName {
    Gesture gesture{};

    // In the file ("up-down") and as shown ("Up-Down").
    QLatin1StringView name;
    QLatin1StringView display;
};

constexpr std::array kGestureNames = {
    GestureName{Gesture::Up, "up"_L1, "Up"_L1},
    GestureName{Gesture::Down, "down"_L1, "Down"_L1},
    GestureName{Gesture::Left, "left"_L1, "Left"_L1},
    GestureName{Gesture::Right, "right"_L1, "Right"_L1},
    GestureName{Gesture::UpDown, "up-down"_L1, "Up-Down"_L1},
    GestureName{Gesture::DownUp, "down-up"_L1, "Down-Up"_L1},
    GestureName{Gesture::LeftRight, "left-right"_L1, "Left-Right"_L1},
    GestureName{Gesture::RightLeft, "right-left"_L1, "Right-Left"_L1},
};

const GestureName& gestureName(Gesture gesture)
{
    return *std::ranges::find(kGestureNames, gesture, &GestureName::gesture);
}

// "middle <direction>": the gesture, or why the text isn't one.
std::expected<QKeyCombination, QString> parseGesture(QStringView text, const QList<QStringView>& words)
{
    QStringList names;

    for (const GestureName& entry : kGestureNames) {
        names.append(entry.name);
    }

    const QString usage = QStringLiteral("a gesture is “middle” and a direction: %1").arg(names.join(QStringLiteral(", ")));

    if (words.size() != 2) {
        return std::unexpected(QStringLiteral("“%1”: %2").arg(text, usage));
    }

    for (const GestureName& entry : kGestureNames) {
        if (words.back().compare(entry.name, Qt::CaseInsensitive) == 0) {
            return gestureKey(entry.gesture);
        }
    }

    const QString guess = closestMatch(words.back(), names);
    const QString message = QStringLiteral("“%1” isn't a gesture direction (%2)").arg(words.back(), names.join(QStringLiteral(", ")));
    return std::unexpected(guess.isEmpty() ? message : message + QStringLiteral("; did you mean “%1”?").arg(guess));
}

std::optional<Qt::KeyboardModifier> modifierNamed(QStringView name)
{
    for (const auto& table : {std::span<const Modifier>(kModifiers), std::span<const Modifier>(kModifierAliases)}) {
        for (const Modifier& entry : table) {
            if (name.compare(entry.name, Qt::CaseInsensitive) == 0) {
                return entry.modifier;
            }
        }
    }

    return std::nullopt;
}

std::optional<Qt::Key> keyNamed(QStringView name)
{
    // A single character: a letter, a digit or punctuation.
    if (name.size() == 1) {
        const QChar c = name.front();

        if (c.unicode() < 0x80 && c.isLetter()) {
            return static_cast<Qt::Key>(c.toUpper().unicode());
        }

        if (c.unicode() < 0x80 && (c.isDigit() || kPunctuation.contains(c))) {
            return static_cast<Qt::Key>(c.unicode());
        }

        return std::nullopt;
    }

    for (const auto& table : {std::span<const NamedKey>(kNamedKeys), std::span<const NamedKey>(kKeyAliases)}) {
        for (const NamedKey& entry : table) {
            if (name.compare(entry.name, Qt::CaseInsensitive) == 0) {
                return entry.key;
            }
        }
    }

    // f1 .. f24
    if (name.size() <= 3 && name.front().toLower() == QLatin1Char('f')) {
        bool ok = false;
        const int number = name.mid(1).toInt(&ok);

        if (ok && number >= 1 && number <= kMaxFunctionKey && !name.mid(1).startsWith(QLatin1Char('0'))) {
            return static_cast<Qt::Key>(Qt::Key_F1 + number - 1);
        }
    }

    return std::nullopt;
}

// Every key name, for suggestions.
QStringList keyNames()
{
    QStringList names;

    for (const NamedKey& entry : kNamedKeys) {
        names.append(entry.name);
    }

    for (const NamedKey& entry : kKeyAliases) {
        names.append(entry.name);
    }

    for (int number = 1; number <= kMaxFunctionKey; ++number) {
        names.append(QStringLiteral("f%1").arg(number));
    }

    return names;
}

// The key's name in the file (lowercase) or for display.
QString keyName(Qt::Key key, bool display)
{
    for (const NamedKey& entry : kNamedKeys) {
        if (entry.key == key) {
            return display ? QString(entry.display) : QString(entry.name);
        }
    }

    if (key >= Qt::Key_F1 && key < Qt::Key_F1 + kMaxFunctionKey) {
        return QStringLiteral("%1%2").arg(display ? QLatin1Char('F') : QLatin1Char('f')).arg(key - Qt::Key_F1 + 1);
    }

    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        const QChar letter(static_cast<char16_t>(key));
        return display ? QString(letter) : QString(letter.toLower());
    }

    if (key > 0x20 && key < 0x7F) {
        return {QChar(static_cast<char16_t>(key))};
    }

    return QStringLiteral("0x%1").arg(static_cast<int>(key), 0, 16);
}

bool isNavigationKey(Qt::Key key)
{
    switch (key) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Insert:
    case Qt::Key_Delete:
        return true;
    default:
        return false;
    }
}

// The modifier's name in the file ("ctrl") for a double tap's key.
QLatin1StringView tapName(Qt::Key key)
{
    const auto* tap = std::ranges::find(kTapKeys, key, &TapKey::key);
    const auto* modifier = std::ranges::find(kModifiers, tap->modifier, &Modifier::modifier);
    return modifier->name;
}

} // namespace

std::optional<int> tabNumber(Action action)
{
    if (action == Action::GoToLastTab) {
        return 0;
    }

    const int index = static_cast<int>(action) - static_cast<int>(Action::GoToTab1);

    if (index >= 0 && index < 8) {
        return index + 1;
    }

    return std::nullopt;
}

std::span<const ActionSpec> actionSpecs()
{
    return kActions;
}

const ActionSpec& actionSpec(Action action)
{
    const auto* found = std::ranges::find(kActions, action, &ActionSpec::action);

    // The table covers every action (checked by test_config).
    Q_ASSERT(found != kActions.end());
    return found != kActions.end() ? *found : kActions.front();
}

const ActionSpec* findAction(QStringView name)
{
    const auto* found = std::ranges::find_if(kActions, [name](const ActionSpec& spec) {
        return spec.name == name;
    });

    return found != kActions.end() ? found : nullptr;
}

std::optional<Qt::Key> doubleTapKey(QKeyCombination key)
{
    if (key.keyboardModifiers() != Qt::NoModifier) {
        return std::nullopt;
    }

    const auto* found = std::ranges::find(kTapKeys, key.key(), &TapKey::key);
    return found != kTapKeys.end() ? std::optional(found->key) : std::nullopt;
}

QKeyCombination gestureKey(Gesture gesture)
{
    return QKeyCombination(static_cast<Qt::Key>(kGestureKeyBase + static_cast<int>(gesture)));
}

std::optional<Gesture> gestureOf(QKeyCombination key)
{
    const int index = static_cast<int>(key.key()) - kGestureKeyBase;

    if (key.keyboardModifiers() != Qt::NoModifier || index < 0 || std::cmp_greater_equal(index, kGestureNames.size())) {
        return std::nullopt;
    }

    return static_cast<Gesture>(index);
}

std::expected<QKeyCombination, QString> parseKey(QStringView text)
{
    const QStringView trimmed = text.trimmed();

    if (trimmed.isEmpty()) {
        return std::unexpected(QStringLiteral("an empty key"));
    }

    // A double tap: the same modifier twice, apart ("ctrl ctrl").
    const QList<QStringView> words = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);

    // A mouse gesture: "middle up". A lone "middle" asks for its direction.
    if (!words.isEmpty() && words.front().compare(kGestureButton, Qt::CaseInsensitive) == 0 && !trimmed.contains(QLatin1Char('+'))) {
        return parseGesture(trimmed, words);
    }

    // "middle+up" or "middle-up": a gesture written like a key.
    if (trimmed.startsWith(kGestureButton, Qt::CaseInsensitive) && trimmed.size() > kGestureButton.size()) {
        const QChar joiner = trimmed.at(kGestureButton.size());

        if (joiner == QLatin1Char('+') || joiner == QLatin1Char('-')) {
            return std::unexpected(
                QStringLiteral("“%1”: write a gesture with a space, like “middle %2”").arg(trimmed, trimmed.mid(kGestureButton.size() + 1).trimmed())
            );
        }
    }

    if (words.size() > 1 && !trimmed.contains(QLatin1Char('+'))) {
        const auto first = modifierNamed(words.front());
        const auto second = modifierNamed(words.back());

        if (words.size() != 2 || !first || !second || *first != *second) {
            return std::unexpected(
                QStringLiteral("“%1”: join a key to its modifiers with “+” (“ctrl+t”); a double tap is one modifier twice, "
                               "like “ctrl ctrl”")
                    .arg(trimmed)
            );
        }

        const auto* tap = std::ranges::find(kTapKeys, *first, &TapKey::modifier);
        return QKeyCombination(tap->key);
    }

    // The last part is the key; "+" itself ends the text as "++" ("ctrl++").
    QStringView keyPart;
    QStringView modifierPart;

    if (trimmed == QLatin1String("+")) {
        keyPart = trimmed;
    } else if (trimmed.endsWith(QLatin1String("++"))) {
        keyPart = trimmed.last(1);
        modifierPart = trimmed.first(trimmed.size() - 2);
    } else {
        const qsizetype plus = trimmed.lastIndexOf(QLatin1Char('+'));
        keyPart = plus < 0 ? trimmed : trimmed.mid(plus + 1);
        modifierPart = plus < 0 ? QStringView() : trimmed.first(plus);
    }

    Qt::KeyboardModifiers modifiers;

    if (!modifierPart.isEmpty()) {
        QStringList names;

        for (const Modifier& entry : kModifiers) {
            names.append(entry.name);
        }

        for (const QStringView part : modifierPart.split(QLatin1Char('+'))) {
            const QStringView name = part.trimmed();

            if (name.isEmpty()) {
                return std::unexpected(QStringLiteral("“%1” has an empty part between two “+”").arg(trimmed));
            }

            const auto modifier = modifierNamed(name);

            if (!modifier) {
                // A key where a modifier belongs ("t+ctrl") or a typo.
                if (keyNamed(name)) {
                    return std::unexpected(QStringLiteral("“%1”: the key goes last, after ctrl, alt, shift or super").arg(trimmed));
                }

                const QString guess = closestMatch(name, names);
                const QString message = QStringLiteral("“%1” isn't a modifier (ctrl, alt, shift, super)").arg(name);
                return std::unexpected(guess.isEmpty() ? message : message + QStringLiteral("; did you mean “%1”?").arg(guess));
            }

            if (modifiers.testFlag(*modifier)) {
                return std::unexpected(QStringLiteral("“%1” has %2 twice").arg(trimmed, name.toString().toLower()));
            }

            modifiers |= *modifier;
        }
    }

    const QStringView keyText = keyPart.trimmed();

    if (keyText.isEmpty()) {
        return std::unexpected(QStringLiteral("“%1” has no key after the last “+”").arg(trimmed));
    }

    const auto key = keyNamed(keyText);

    if (!key) {
        if (modifierNamed(keyText)) {
            return std::unexpected(
                QStringLiteral("“%1” has only modifiers; add a key, like %1+t, or write a double tap like “ctrl ctrl”").arg(trimmed)
            );
        }

        const QString guess = closestMatch(keyText, keyNames());
        const QString message = QStringLiteral("“%1” isn't a key Matute knows").arg(keyText);
        return std::unexpected(guess.isEmpty() ? message : message + QStringLiteral("; did you mean “%1”?").arg(guess));
    }

    return QKeyCombination(modifiers, *key);
}

QString formatKey(QKeyCombination key)
{
    if (const auto tap = doubleTapKey(key)) {
        const QString name = tapName(*tap);
        return name + QLatin1Char(' ') + name;
    }

    if (const auto gesture = gestureOf(key)) {
        return kGestureButton + QLatin1Char(' ') + gestureName(*gesture).name;
    }

    QStringList parts;

    for (const Modifier& entry : kModifiers) {
        if (key.keyboardModifiers().testFlag(entry.modifier)) {
            parts.append(entry.name);
        }
    }

    parts.append(keyName(key.key(), false));
    return parts.join(QLatin1Char('+'));
}

QStringList displayKeyCaps(QKeyCombination key)
{
    if (const auto tap = doubleTapKey(key)) {
        QString name = tapName(*tap);
        name[0] = name[0].toUpper();
        return {name, name};
    }

    if (const auto gesture = gestureOf(key)) {
        return {QStringLiteral("Middle"), gestureName(*gesture).display};
    }

    QStringList caps;

    for (const Modifier& entry : kModifiers) {
        if (key.keyboardModifiers().testFlag(entry.modifier)) {
            QString name = entry.name;
            name[0] = name[0].toUpper();
            caps.append(name);
        }
    }

    caps.append(keyName(key.key(), true));
    return caps;
}

QString displayKey(QKeyCombination key)
{
    return displayKeyCaps(key).join(doubleTapKey(key) || gestureOf(key) ? QLatin1Char(' ') : QLatin1Char('+'));
}

QString formatKeysValue(const std::vector<QKeyCombination>& keys)
{
    // Keys are ASCII; only '"' and '\\' need escaping in a TOML string.
    const auto quoted = [](QKeyCombination key) {
        QString text = formatKey(key);
        text.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        text.replace(QLatin1Char('"'), QStringLiteral("\\\""));
        return QLatin1Char('"') + text + QLatin1Char('"');
    };

    if (keys.empty()) {
        return QStringLiteral("\"\"");
    }

    if (keys.size() == 1) {
        return quoted(keys.front());
    }

    QStringList items;

    for (const QKeyCombination key : keys) {
        items.append(quoted(key));
    }

    return QLatin1Char('[') + items.join(QStringLiteral(", ")) + QLatin1Char(']');
}

QString formatKeyBinding(Action action, const std::vector<QKeyCombination>& keys)
{
    return actionSpec(action).name + QStringLiteral(" = ") + formatKeysValue(keys);
}

std::vector<QKeyCombination> defaultKeys(Action action)
{
    const QLatin1StringView text = actionSpec(action).defaultKey;

    if (text.isEmpty()) {
        return {};
    }

    // The defaults parse (checked by test_config).
    const auto key = parseKey(QString(text));
    Q_ASSERT(key.has_value());
    return key ? std::vector{*key} : std::vector<QKeyCombination>{};
}

QString unsuitableKey(QKeyCombination key)
{
    const Qt::KeyboardModifiers modifiers = key.keyboardModifiers();
    const bool strong = (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != Qt::NoModifier;
    const Qt::Key code = key.key();

    // A lone modifier types nothing, so tapping one twice is free to take;
    // a gesture isn't a key at all.
    if (doubleTapKey(key) || gestureOf(key)) {
        return {};
    }

    if (strong || (code >= Qt::Key_F1 && code < Qt::Key_F1 + kMaxFunctionKey)) {
        return {};
    }

    // Printable keys (Space included) type text, with or without Shift.
    if (code >= Qt::Key_Space && code < 0x7F) {
        return QStringLiteral("%1 types text; add ctrl, alt or super").arg(displayKey(key));
    }

    if (modifiers.testFlag(Qt::ShiftModifier) && isNavigationKey(code)) {
        return {};
    }

    return QStringLiteral("%1 is needed in the terminal; add ctrl, alt or super").arg(displayKey(key));
}

std::optional<QKeyCombination> withNeededShift(QKeyCombination key)
{
    if (key.keyboardModifiers().testFlag(Qt::ShiftModifier) || key.key() > 0x7F) {
        return std::nullopt;
    }

    for (qsizetype i = 1; i < kUsShift.size(); i += 2) {
        if (kUsShift.at(i) == QLatin1Char(static_cast<char>(key.key()))) {
            return QKeyCombination(key.keyboardModifiers() | Qt::ShiftModifier, key.key());
        }
    }

    return std::nullopt;
}

} // namespace matute::config
