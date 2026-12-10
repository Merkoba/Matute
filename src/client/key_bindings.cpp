// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_bindings.h"

#include <QKeyEvent>

#include <QKeySequence>

#include <algorithm>
#include <array>

namespace matute::client {

namespace {

constexpr auto kCtrlShift = Qt::ControlModifier | Qt::ShiftModifier;

// Every app shortcut. Keys listed here never reach the terminal.
const std::array kBindings = {
    // Clipboard
    KeyBinding{
        .action = Action::Copy,
        .keys = QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_C),
        .label = QStringLiteral("Copy"),
    },
    KeyBinding{
        .action = Action::Paste,
        .keys = QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_V),
        .label = QStringLiteral("Paste"),
    },
    // Tabs
    KeyBinding{
        .action = Action::NewTab,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_T),
        .label = QStringLiteral("New Tab"),
    },
    KeyBinding{
        .action = Action::PreviousTab,
        .keys = QKeyCombination(Qt::ControlModifier, Qt::Key_PageUp),
        .label = QStringLiteral("Previous Tab"),
    },
    KeyBinding{
        .action = Action::NextTab,
        .keys = QKeyCombination(Qt::ControlModifier, Qt::Key_PageDown),
        .label = QStringLiteral("Next Tab"),
    },
    // Panes and splits
    KeyBinding{
        .action = Action::ClosePane,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_W),
        .label = QStringLiteral("Close Pane"),
    },
    KeyBinding{
        .action = Action::SplitRight,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_D),
        .label = QStringLiteral("Split Right"),
    },
    KeyBinding{
        .action = Action::SplitDown,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_E),
        .label = QStringLiteral("Split Down"),
    },
    KeyBinding{
        .action = Action::FocusLeft,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_Left),
        .label = QStringLiteral("Focus Pane Left"),
    },
    KeyBinding{
        .action = Action::FocusRight,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_Right),
        .label = QStringLiteral("Focus Pane Right"),
    },
    KeyBinding{
        .action = Action::FocusUp,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_Up),
        .label = QStringLiteral("Focus Pane Up"),
    },
    KeyBinding{
        .action = Action::FocusDown,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_Down),
        .label = QStringLiteral("Focus Pane Down"),
    },
    // Window
    KeyBinding{
        .action = Action::ToggleSidebar,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_B),
        .label = QStringLiteral("Toggle Sidebar"),
    },
    KeyBinding{
        .action = Action::ToggleFullScreen,
        .keys = QKeyCombination(Qt::NoModifier, Qt::Key_F11),
        .label = QStringLiteral("Toggle Fullscreen"),
    },
    KeyBinding{
        .action = Action::MainMenu,
        .keys = QKeyCombination(kCtrlShift, Qt::Key_M),
        .label = QStringLiteral("Main Menu"),
    },
    KeyBinding{
        .action = Action::Settings,
        .keys = QKeyCombination(Qt::ControlModifier, Qt::Key_Comma),
        .label = QStringLiteral("Settings"),
    },
};

} // namespace

std::span<const KeyBinding> keyBindings()
{
    return kBindings;
}

const KeyBinding& bindingFor(Action action)
{
    const auto* found = std::ranges::find(kBindings, action, &KeyBinding::action);

    // The table covers every action (checked by test_key_map).
    Q_ASSERT(found != kBindings.end());
    return found != kBindings.end() ? *found : kBindings.front();
}

QString shortcutText(Action action)
{
    return QKeySequence(bindingFor(action).keys).toString(QKeySequence::NativeText);
}

std::optional<Action> actionForKey(const QKeyEvent& event)
{
    // Keypad and group-switch state don't distinguish bindings.
    const Qt::KeyboardModifiers relevant = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    const QKeyCombination pressed(event.modifiers() & relevant, static_cast<Qt::Key>(event.key()));

    for (const KeyBinding& binding : kBindings) {
        if (binding.keys == pressed) {
            return binding.action;
        }
    }

    return std::nullopt;
}

} // namespace matute::client
