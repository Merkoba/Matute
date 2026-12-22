// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/screen.h"

#include <QString>
#include <Qt>

#include <cstdint>

class QKeyEvent;

namespace matute::client {

// Translates a Qt key event into the protocol's key event: physical key as a
// W3C KeyboardEvent.code name, libghostty modifier bits, the layout text
// without Ctrl transformations (C0 controls stripped), the unshifted
// codepoint and the modifiers consumed producing the text.
protocol::KeyInput translateKey(const QKeyEvent& event, protocol::KeyAction action);

// libghostty modifier bits (protocol::mods) for Qt's keyboard modifiers.
std::uint16_t modifierBits(Qt::KeyboardModifiers modifiers);

// W3C code for a Linux evdev key code (on Wayland and X11,
// QKeyEvent::nativeScanCode() - 8). Empty if unknown.
QString codeForEvdev(std::uint32_t evdev);

// W3C code for a Qt key, for events without a usable scan code. Shifted US
// symbols map to their key ('!' -> Digit1). Empty if unknown.
QString codeForQtKey(int key, bool keypad);

// True for keys that only modify others (Shift, Ctrl, Alt, Super, AltGr,
// lock keys). Pressing one alone doesn't snap the view back to the bottom.
bool isModifierKey(int key);

// The key's codepoint without Shift. Heuristic (no xkbcommon): a single
// letter of text gives its lowercase form, so non-US letter layouts work;
// everything else uses the US layout's character for the code. 0 if unknown.
std::uint32_t unshiftedCodepoint(const QString& code, const QString& text);

// The character a physical key types without Shift on a US keyboard
// ('t' for KeyT, '1' for Digit1), 0 if none. App shortcuts fall back to it
// so they work on other layouts (Cyrillic) and with shifted symbols.
std::uint32_t usLayoutCodepoint(const QString& code);

} // namespace matute::client
