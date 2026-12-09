// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_bindings.h"

#include <QKeyEvent>

#include <array>

namespace matute::client {

namespace {

// Milestone 2 binds copy and paste; tab, split and sidebar actions arrive
// with their UI in milestone 3.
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
};

} // namespace

std::span<const KeyBinding> keyBindings()
{
    return kBindings;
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
