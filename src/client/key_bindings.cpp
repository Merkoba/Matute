// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_bindings.h"

#include "client/key_map.h"
#include "config/settings.h"

#include <QKeyEvent>

#include <algorithm>

namespace matute::client {

namespace {

// Evdev codes come in QKeyEvent::nativeScanCode() offset by 8 (XKB).
constexpr std::uint32_t kXkbOffset = 8;

std::vector<KeyBinding> buildTable(const config::Settings& settings)
{
    std::vector<KeyBinding> table;

    for (int index = 0; index < config::kActionCount; ++index) {
        const auto action = static_cast<Action>(index);

        for (const QKeyCombination key : settings.keysFor(action)) {
            table.push_back(KeyBinding{.action = action, .keys = key});
        }
    }

    return table;
}

std::vector<KeyBinding>& table()
{
    static std::vector<KeyBinding> bindings = buildTable(config::Settings{});
    return bindings;
}

// Keypad Enter and Shift+Tab (Backtab) match the plain keys' bindings.
Qt::Key normalizedKey(int key)
{
    switch (key) {
    case Qt::Key_Enter:
        return Qt::Key_Return;
    case Qt::Key_Backtab:
        return Qt::Key_Tab;
    default:
        return static_cast<Qt::Key>(key);
    }
}

// The US layout's key at the pressed key's position, if it types a
// printable character there ('T' for the key that types 'е' in Russian).
std::optional<Qt::Key> usLayoutKey(const QKeyEvent& event)
{
    const std::uint32_t scanCode = event.nativeScanCode();
    QString code = scanCode > kXkbOffset ? codeForEvdev(scanCode - kXkbOffset) : QString();

    if (code.isEmpty()) {
        code = codeForQtKey(event.key(), event.modifiers().testFlag(Qt::KeypadModifier));
    }

    const std::uint32_t character = usLayoutCodepoint(code);

    if (character <= 0x20 || character >= 0x7F) {
        return std::nullopt;
    }

    return static_cast<Qt::Key>(QChar(static_cast<char16_t>(character)).toUpper().unicode());
}

// A help row for one action.
HelpRow row(Action action)
{
    HelpRow out{.label = actionLabel(action), .keys = {}, .actions = {action}};

    for (const QKeyCombination key : keysFor(action)) {
        out.keys.push_back(config::displayKeyCaps(key));
    }

    return out;
}

struct GroupMember {
    Action action{};
    Qt::Key key{};
};

// One help row for related actions when they are all unbound, or when every
// member has a single key matching its expected key with the same modifiers
// (e.g. Alt+1..8 -> Alt+1…8, Alt+Arrows). Otherwise a row each.
void addGroup(std::vector<HelpRow>& rows, const QString& label, const std::vector<GroupMember>& members, const QString& key)
{
    std::vector<Action> actions;
    actions.reserve(members.size());

    for (const GroupMember& member : members) {
        actions.push_back(member.action);
    }

    const bool allEmpty = std::ranges::all_of(actions, [](Action action) {
        return keysFor(action).empty();
    });

    if (allEmpty) {
        rows.push_back(HelpRow{.label = label, .keys = {}, .actions = std::move(actions)});
        return;
    }

    const std::vector<QKeyCombination> firstKeys = keysFor(members.front().action);
    bool uniform = firstKeys.size() == 1 && firstKeys.front().key() == members.front().key;

    if (uniform) {
        const Qt::KeyboardModifiers modifiers = firstKeys.front().keyboardModifiers();

        uniform = std::ranges::all_of(members, [modifiers](const GroupMember& member) {
            const std::vector<QKeyCombination> keys = keysFor(member.action);
            return keys.size() == 1 && keys.front().key() == member.key && keys.front().keyboardModifiers() == modifiers;
        });
    }

    if (!uniform) {
        for (const Action action : actions) {
            rows.push_back(row(action));
        }

        return;
    }

    QStringList caps = config::displayKeyCaps(firstKeys.front());
    caps.back() = key;
    rows.push_back(HelpRow{.label = label, .keys = {caps}, .actions = std::move(actions)});
}

// A mouse gesture (no action); each entry of `ways` is one way to do it.
HelpRow gesture(const QString& label, std::vector<QStringList> ways)
{
    return HelpRow{.label = label, .keys = std::move(ways), .actions = {}};
}

} // namespace

std::span<const KeyBinding> keyBindings()
{
    return table();
}

void setKeyBindings(const config::Settings& settings)
{
    table() = buildTable(settings);
}

std::optional<Action> actionForKey(const QKeyEvent& event)
{
    // Keypad and group-switch state don't distinguish bindings.
    const Qt::KeyboardModifiers relevant = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    const Qt::KeyboardModifiers modifiers = event.modifiers() & relevant;
    const Qt::Key key = normalizedKey(event.key());

    // A Latin letter is already the key the user means. Otherwise the US
    // position is a second chance, but only where the typed key can't be
    // what was meant: a non-ASCII character (Cyrillic, "ß"), a symbol typed
    // with Shift (Ctrl+Shift+1 arrives as "!"), or the digit row (AZERTY's
    // Alt+1 types "&"). Unshifted ASCII punctuation is taken as typed, or
    // Dvorak's Ctrl+[ (Esc in a terminal, on the US "-" key) would shrink
    // the font.
    std::optional<Qt::Key> fallback;

    if (key < Qt::Key_A || key > Qt::Key_Z) {
        const auto position = usLayoutKey(event);
        const bool asciiKey = key > Qt::Key_Space && key < 0x7F;
        const bool digitRow = position && *position >= Qt::Key_0 && *position <= Qt::Key_9;

        if (!asciiKey || modifiers.testFlag(Qt::ShiftModifier) || digitRow) {
            fallback = position;
        }
    }

    // Keypad "+" has no US-row position of its own; match it against the
    // "=" key that types "+" on the main row, so Ctrl+KP_Add is Ctrl+=
    // (Bigger Font). A binding on "plus" itself still wins below.
    if (key == Qt::Key_Plus && event.modifiers().testFlag(Qt::KeypadModifier)) {
        fallback = Qt::Key_Equal;
    }

    for (const KeyBinding& binding : table()) {
        if (binding.keys == QKeyCombination(modifiers, key)) {
            return binding.action;
        }
    }

    if (fallback && *fallback != key) {
        for (const KeyBinding& binding : table()) {
            if (binding.keys == QKeyCombination(modifiers, *fallback)) {
                return binding.action;
            }
        }
    }

    return std::nullopt;
}

QString actionLabel(Action action)
{
    return config::actionSpec(action).label;
}

std::vector<QKeyCombination> keysFor(Action action)
{
    std::vector<QKeyCombination> keys;

    for (const KeyBinding& binding : table()) {
        if (binding.action == action) {
            keys.push_back(binding.keys);
        }
    }

    return keys;
}

QString shortcutText(Action action)
{
    const std::vector<QKeyCombination> keys = keysFor(action);
    return keys.empty() ? QString() : config::displayKey(keys.front());
}

std::vector<HelpSection> helpSections()
{
    std::vector<HelpRow> tabs = {
        row(Action::NewTab),
        row(Action::CloseTab),
        row(Action::RenameTab),
        row(Action::PreviousTab),
        row(Action::NextTab),
        row(Action::GoBack),
        row(Action::MoveTabUp),
        row(Action::MoveTabDown),
        row(Action::NewSubtab),
        row(Action::PreviousSubtab),
        row(Action::NextSubtab),
        row(Action::ToggleGroup),
        row(Action::CloseAllSubtabs),
    };

    addGroup(
        tabs,
        QStringLiteral("Go to Tab 1–8"),
        {
            GroupMember{Action::GoToTab1, Qt::Key_1},
            GroupMember{Action::GoToTab2, Qt::Key_2},
            GroupMember{Action::GoToTab3, Qt::Key_3},
            GroupMember{Action::GoToTab4, Qt::Key_4},
            GroupMember{Action::GoToTab5, Qt::Key_5},
            GroupMember{Action::GoToTab6, Qt::Key_6},
            GroupMember{Action::GoToTab7, Qt::Key_7},
            GroupMember{Action::GoToTab8, Qt::Key_8},
        },
        QStringLiteral("1…8")
    );

    tabs.push_back(row(Action::GoToLastTab));

    std::vector<HelpRow> panes = {
        row(Action::SplitRight),
        row(Action::SplitDown),
        row(Action::SplitLeft),
        row(Action::SplitUp),
        row(Action::ClosePane),
    };

    addGroup(
        panes,
        QStringLiteral("Focus Pane"),
        {
            GroupMember{Action::FocusLeft, Qt::Key_Left},
            GroupMember{Action::FocusRight, Qt::Key_Right},
            GroupMember{Action::FocusUp, Qt::Key_Up},
            GroupMember{Action::FocusDown, Qt::Key_Down},
        },
        QStringLiteral("Arrows")
    );

    addGroup(
        panes,
        QStringLiteral("Move Divider"),
        {
            GroupMember{Action::ResizeLeft, Qt::Key_Left},
            GroupMember{Action::ResizeRight, Qt::Key_Right},
            GroupMember{Action::ResizeUp, Qt::Key_Up},
            GroupMember{Action::ResizeDown, Qt::Key_Down},
        },
        QStringLiteral("Arrows")
    );
    panes.push_back(row(Action::ToggleZoom));

    return {
        HelpSection{.title = QStringLiteral("Tabs"), .rows = std::move(tabs)},
        HelpSection{.title = QStringLiteral("Panes"), .rows = std::move(panes)},
        HelpSection{
            .title = QStringLiteral("Window"),
            .rows = {
                row(Action::ToggleSidebar),
                row(Action::ToggleFullScreen),
                row(Action::MainMenu),
                row(Action::CommandPalette),
                row(Action::ColorTheme),
                row(Action::NextBackground),
                row(Action::Layouts),
                row(Action::Settings),
                row(Action::Shortcuts),
            },
        },
        HelpSection{
            .title = QStringLiteral("Terminal"),
            .rows = {
                row(Action::Copy),
                row(Action::Paste),
                row(Action::ScrollPageUp),
                row(Action::ScrollPageDown),
                row(Action::ScrollToTop),
                row(Action::ScrollToBottom),
                row(Action::PreviousCommand),
                row(Action::NextCommand),
                row(Action::CopyCommand),
                row(Action::CopyCommandOutput),
                row(Action::Find),
                row(Action::FontBigger),
                row(Action::FontSmaller),
                row(Action::FontReset),
            },
        },
        HelpSection{
            .title = QStringLiteral("Mouse"),
            .rows = {
                gesture(QStringLiteral("Select word / line"), {{QStringLiteral("Double-click")}, {QStringLiteral("Triple-click")}}),
                gesture(QStringLiteral("Select a rectangle"), {{QStringLiteral("Alt"), QStringLiteral("Drag")}}),
                gesture(QStringLiteral("Select over a mouse app"), {{QStringLiteral("Shift"), QStringLiteral("Drag")}}),
                gesture(QStringLiteral("Paste the selection"), {{QStringLiteral("Middle-click")}}),
                gesture(QStringLiteral("Open a link"), {{QStringLiteral("Ctrl"), QStringLiteral("Click")}}),
                gesture(QStringLiteral("Pane menu"), {{QStringLiteral("Right-click")}}),
                gesture(QStringLiteral("Reset a split"), {{QStringLiteral("Double-click divider")}}),
                gesture(QStringLiteral("Split left / up"), {{QStringLiteral("Middle-click split button")}}),
                gesture(QStringLiteral("Rename a tab"), {{QStringLiteral("Double-click tab")}}),
                gesture(QStringLiteral("Close a tab"), {{QStringLiteral("Middle-click tab")}}),
                gesture(QStringLiteral("Select tabs"), {{QStringLiteral("Ctrl/Shift"), QStringLiteral("Click")}}),
            },
        },
    };
}

} // namespace matute::client
