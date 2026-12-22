// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_map.h"

#include <QKeyEvent>

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace matute::client {

namespace {

struct EvdevName {
    std::uint32_t evdev;
    std::string_view code;
};

// Linux input-event-codes.h KEY_* values to W3C codes (sorted by evdev code).
constexpr std::array kEvdevCodes = {
    EvdevName{1, "Escape"},
    EvdevName{2, "Digit1"},
    EvdevName{3, "Digit2"},
    EvdevName{4, "Digit3"},
    EvdevName{5, "Digit4"},
    EvdevName{6, "Digit5"},
    EvdevName{7, "Digit6"},
    EvdevName{8, "Digit7"},
    EvdevName{9, "Digit8"},
    EvdevName{10, "Digit9"},
    EvdevName{11, "Digit0"},
    EvdevName{12, "Minus"},
    EvdevName{13, "Equal"},
    EvdevName{14, "Backspace"},
    EvdevName{15, "Tab"},
    EvdevName{16, "KeyQ"},
    EvdevName{17, "KeyW"},
    EvdevName{18, "KeyE"},
    EvdevName{19, "KeyR"},
    EvdevName{20, "KeyT"},
    EvdevName{21, "KeyY"},
    EvdevName{22, "KeyU"},
    EvdevName{23, "KeyI"},
    EvdevName{24, "KeyO"},
    EvdevName{25, "KeyP"},
    EvdevName{26, "BracketLeft"},
    EvdevName{27, "BracketRight"},
    EvdevName{28, "Enter"},
    EvdevName{29, "ControlLeft"},
    EvdevName{30, "KeyA"},
    EvdevName{31, "KeyS"},
    EvdevName{32, "KeyD"},
    EvdevName{33, "KeyF"},
    EvdevName{34, "KeyG"},
    EvdevName{35, "KeyH"},
    EvdevName{36, "KeyJ"},
    EvdevName{37, "KeyK"},
    EvdevName{38, "KeyL"},
    EvdevName{39, "Semicolon"},
    EvdevName{40, "Quote"},
    EvdevName{41, "Backquote"},
    EvdevName{42, "ShiftLeft"},
    EvdevName{43, "Backslash"},
    EvdevName{44, "KeyZ"},
    EvdevName{45, "KeyX"},
    EvdevName{46, "KeyC"},
    EvdevName{47, "KeyV"},
    EvdevName{48, "KeyB"},
    EvdevName{49, "KeyN"},
    EvdevName{50, "KeyM"},
    EvdevName{51, "Comma"},
    EvdevName{52, "Period"},
    EvdevName{53, "Slash"},
    EvdevName{54, "ShiftRight"},
    EvdevName{55, "NumpadMultiply"},
    EvdevName{56, "AltLeft"},
    EvdevName{57, "Space"},
    EvdevName{58, "CapsLock"},
    EvdevName{59, "F1"},
    EvdevName{60, "F2"},
    EvdevName{61, "F3"},
    EvdevName{62, "F4"},
    EvdevName{63, "F5"},
    EvdevName{64, "F6"},
    EvdevName{65, "F7"},
    EvdevName{66, "F8"},
    EvdevName{67, "F9"},
    EvdevName{68, "F10"},
    EvdevName{69, "NumLock"},
    EvdevName{70, "ScrollLock"},
    EvdevName{71, "Numpad7"},
    EvdevName{72, "Numpad8"},
    EvdevName{73, "Numpad9"},
    EvdevName{74, "NumpadSubtract"},
    EvdevName{75, "Numpad4"},
    EvdevName{76, "Numpad5"},
    EvdevName{77, "Numpad6"},
    EvdevName{78, "NumpadAdd"},
    EvdevName{79, "Numpad1"},
    EvdevName{80, "Numpad2"},
    EvdevName{81, "Numpad3"},
    EvdevName{82, "Numpad0"},
    EvdevName{83, "NumpadDecimal"},
    EvdevName{86, "IntlBackslash"},
    EvdevName{87, "F11"},
    EvdevName{88, "F12"},
    EvdevName{89, "IntlRo"},
    EvdevName{92, "Convert"},
    EvdevName{93, "KanaMode"},
    EvdevName{94, "NonConvert"},
    EvdevName{96, "NumpadEnter"},
    EvdevName{97, "ControlRight"},
    EvdevName{98, "NumpadDivide"},
    EvdevName{99, "PrintScreen"},
    EvdevName{100, "AltRight"},
    EvdevName{102, "Home"},
    EvdevName{103, "ArrowUp"},
    EvdevName{104, "PageUp"},
    EvdevName{105, "ArrowLeft"},
    EvdevName{106, "ArrowRight"},
    EvdevName{107, "End"},
    EvdevName{108, "ArrowDown"},
    EvdevName{109, "PageDown"},
    EvdevName{110, "Insert"},
    EvdevName{111, "Delete"},
    EvdevName{113, "AudioVolumeMute"},
    EvdevName{114, "AudioVolumeDown"},
    EvdevName{115, "AudioVolumeUp"},
    EvdevName{116, "Power"},
    EvdevName{117, "NumpadEqual"},
    EvdevName{119, "Pause"},
    EvdevName{121, "NumpadComma"},
    EvdevName{124, "IntlYen"},
    EvdevName{125, "MetaLeft"},
    EvdevName{126, "MetaRight"},
    EvdevName{127, "ContextMenu"},
    EvdevName{138, "Help"},
    EvdevName{142, "Sleep"},
    EvdevName{143, "WakeUp"},
    EvdevName{158, "BrowserBack"},
    EvdevName{159, "BrowserForward"},
    EvdevName{163, "MediaTrackNext"},
    EvdevName{164, "MediaPlayPause"},
    EvdevName{165, "MediaTrackPrevious"},
    EvdevName{166, "MediaStop"},
    EvdevName{172, "BrowserHome"},
    EvdevName{173, "BrowserRefresh"},
    EvdevName{179, "NumpadParenLeft"},
    EvdevName{180, "NumpadParenRight"},
    EvdevName{183, "F13"},
    EvdevName{184, "F14"},
    EvdevName{185, "F15"},
    EvdevName{186, "F16"},
    EvdevName{187, "F17"},
    EvdevName{188, "F18"},
    EvdevName{189, "F19"},
    EvdevName{190, "F20"},
    EvdevName{191, "F21"},
    EvdevName{192, "F22"},
    EvdevName{193, "F23"},
    EvdevName{194, "F24"},
    EvdevName{217, "BrowserSearch"},
};

// X11 and Wayland report evdev codes offset by 8 as the native scan code.
constexpr std::uint32_t kXkbOffset = 8;

struct QtKeyName {
    int key;
    std::string_view code;
};

// Non-character Qt keys.
constexpr std::array kQtKeyCodes = {
    QtKeyName{Qt::Key_Escape, "Escape"},
    QtKeyName{Qt::Key_Tab, "Tab"},
    QtKeyName{Qt::Key_Backtab, "Tab"},
    QtKeyName{Qt::Key_Backspace, "Backspace"},
    QtKeyName{Qt::Key_Return, "Enter"},
    QtKeyName{Qt::Key_Enter, "NumpadEnter"},
    QtKeyName{Qt::Key_Insert, "Insert"},
    QtKeyName{Qt::Key_Delete, "Delete"},
    QtKeyName{Qt::Key_Pause, "Pause"},
    QtKeyName{Qt::Key_Print, "PrintScreen"},
    QtKeyName{Qt::Key_Home, "Home"},
    QtKeyName{Qt::Key_End, "End"},
    QtKeyName{Qt::Key_Left, "ArrowLeft"},
    QtKeyName{Qt::Key_Up, "ArrowUp"},
    QtKeyName{Qt::Key_Right, "ArrowRight"},
    QtKeyName{Qt::Key_Down, "ArrowDown"},
    QtKeyName{Qt::Key_PageUp, "PageUp"},
    QtKeyName{Qt::Key_PageDown, "PageDown"},
    QtKeyName{Qt::Key_Shift, "ShiftLeft"},
    QtKeyName{Qt::Key_Control, "ControlLeft"},
    QtKeyName{Qt::Key_Meta, "MetaLeft"},
    QtKeyName{Qt::Key_Alt, "AltLeft"},
    QtKeyName{Qt::Key_AltGr, "AltRight"},
    QtKeyName{Qt::Key_CapsLock, "CapsLock"},
    QtKeyName{Qt::Key_NumLock, "NumLock"},
    QtKeyName{Qt::Key_ScrollLock, "ScrollLock"},
    QtKeyName{Qt::Key_Menu, "ContextMenu"},
    QtKeyName{Qt::Key_Help, "Help"},
    QtKeyName{Qt::Key_Space, "Space"},
};

// US layout: key code -> (unshifted, shifted) characters.
struct UsKey {
    std::string_view code;
    char unshifted;
    char shifted;
};

constexpr std::array kUsLayout = {
    UsKey{"Backquote", '`', '~'},
    UsKey{"Digit1", '1', '!'},
    UsKey{"Digit2", '2', '@'},
    UsKey{"Digit3", '3', '#'},
    UsKey{"Digit4", '4', '$'},
    UsKey{"Digit5", '5', '%'},
    UsKey{"Digit6", '6', '^'},
    UsKey{"Digit7", '7', '&'},
    UsKey{"Digit8", '8', '*'},
    UsKey{"Digit9", '9', '('},
    UsKey{"Digit0", '0', ')'},
    UsKey{"Minus", '-', '_'},
    UsKey{"Equal", '=', '+'},
    UsKey{"BracketLeft", '[', '{'},
    UsKey{"BracketRight", ']', '}'},
    UsKey{"Backslash", '\\', '|'},
    UsKey{"Semicolon", ';', ':'},
    UsKey{"Quote", '\'', '"'},
    UsKey{"Comma", ',', '<'},
    UsKey{"Period", '.', '>'},
    UsKey{"Slash", '/', '?'},
    UsKey{"Space", ' ', ' '},
};

// Keypad characters (Qt::KeypadModifier set).
constexpr std::array kKeypad = {
    QtKeyName{Qt::Key_Plus, "NumpadAdd"},
    QtKeyName{Qt::Key_Minus, "NumpadSubtract"},
    QtKeyName{Qt::Key_Asterisk, "NumpadMultiply"},
    QtKeyName{Qt::Key_Slash, "NumpadDivide"},
    QtKeyName{Qt::Key_Period, "NumpadDecimal"},
    QtKeyName{Qt::Key_Comma, "NumpadComma"},
    QtKeyName{Qt::Key_Equal, "NumpadEqual"},
    QtKeyName{Qt::Key_Enter, "NumpadEnter"},
    QtKeyName{Qt::Key_Return, "NumpadEnter"},
};

QString fromView(std::string_view view)
{
    return QString::fromLatin1(view.data(), static_cast<qsizetype>(view.size()));
}

// Right-hand modifier keys report their side.
std::uint16_t sideBits(const QString& code)
{
    if (code == QLatin1String("ShiftRight")) {
        return protocol::mods::kShiftRight;
    }

    if (code == QLatin1String("ControlRight")) {
        return protocol::mods::kCtrlRight;
    }

    if (code == QLatin1String("AltRight")) {
        return protocol::mods::kAltRight;
    }

    if (code == QLatin1String("MetaRight")) {
        return protocol::mods::kSuperRight;
    }

    return 0;
}

} // namespace

QString codeForEvdev(std::uint32_t evdev)
{
    const auto* const found = std::ranges::lower_bound(kEvdevCodes, evdev, {}, &EvdevName::evdev);

    if (found == kEvdevCodes.end() || found->evdev != evdev) {
        return {};
    }

    return fromView(found->code);
}

bool isModifierKey(int key)
{
    switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Hyper_L:
    case Qt::Key_Hyper_R:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_ScrollLock:
        return true;
    default:
        return false;
    }
}

QString codeForQtKey(int key, bool keypad)
{
    if (keypad) {
        if (key >= Qt::Key_0 && key <= Qt::Key_9) {
            return QStringLiteral("Numpad%1").arg(key - Qt::Key_0);
        }

        for (const QtKeyName& entry : kKeypad) {
            if (entry.key == key) {
                return fromView(entry.code);
            }
        }
    }

    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return QStringLiteral("Key") + QChar(u'A' + (key - Qt::Key_A));
    }

    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        return QStringLiteral("F%1").arg(key - Qt::Key_F1 + 1);
    }

    for (const QtKeyName& entry : kQtKeyCodes) {
        if (entry.key == key) {
            return fromView(entry.code);
        }
    }

    // Printable keys: Qt::Key values equal their Latin-1 characters.
    if (key >= 0x20 && key < 0x7F) {
        const char character = static_cast<char>(key);

        for (const UsKey& entry : kUsLayout) {
            if (entry.unshifted == character || entry.shifted == character) {
                return fromView(entry.code);
            }
        }
    }

    return {};
}

std::uint32_t unshiftedCodepoint(const QString& code, const QString& text)
{
    // A letter from the layout itself: its lowercase form is the unshifted key.
    if (text.size() == 1 && text[0].isLetter()) {
        return text[0].toLower().unicode();
    }

    return usLayoutCodepoint(code);
}

std::uint32_t usLayoutCodepoint(const QString& code)
{
    if (code.size() == 4 && code.startsWith(QLatin1String("Key"))) {
        return code[3].toLower().unicode();
    }

    for (const UsKey& entry : kUsLayout) {
        if (code == QLatin1StringView(entry.code.data(), static_cast<qsizetype>(entry.code.size()))) {
            return static_cast<std::uint32_t>(static_cast<unsigned char>(entry.unshifted));
        }
    }

    return 0;
}

protocol::KeyInput translateKey(const QKeyEvent& event, protocol::KeyAction action)
{
    protocol::KeyInput key;
    key.action = action;
    const std::uint32_t scanCode = event.nativeScanCode();
    key.code = scanCode > kXkbOffset ? codeForEvdev(scanCode - kXkbOffset) : QString();

    if (key.code.isEmpty()) {
        key.code = codeForQtKey(event.key(), event.modifiers().testFlag(Qt::KeypadModifier));
    }

    // Qt applies Ctrl to the text ("\x03" for Ctrl+C); the encoder derives
    // control bytes from the key and modifiers, so controls are dropped.
    key.text = event.text();

    key.text.removeIf([](QChar c) {
        return c.unicode() < 0x20 || c.unicode() == 0x7F;
    });

    if (key.text.size() > protocol::kMaxKeyText) {
        key.text.truncate(protocol::kMaxKeyText);
    }

    // With Ctrl held there is no text left to say which character the layout
    // puts on the key, and the encoder would take the physical key's US one:
    // Ctrl+C on Dvorak (the US "I" key) would send Ctrl+I. The key Qt names is
    // the layout's, so it stands in for the physical one. Only when it is
    // ASCII: a Cyrillic "С" keeps its position, which is the US "C".
    const bool ctrlOnly = event.modifiers().testFlag(Qt::ControlModifier) && key.text.isEmpty() && !event.modifiers().testFlag(Qt::KeypadModifier);

    if (ctrlOnly && event.key() > 0x20 && event.key() < 0x7F) {
        const QString typed = codeForQtKey(event.key(), false);

        if (!typed.isEmpty()) {
            key.code = typed;
        }
    }

    key.mods = static_cast<std::uint16_t>(modifierBits(event.modifiers()) | sideBits(key.code));
    key.unshifted = unshiftedCodepoint(key.code, key.text);

    // Shift is consumed when it changed the character the key types.
    const bool shiftChangedText = key.mods & protocol::mods::kShift && key.text.size() == 1 && key.text[0].unicode() != key.unshifted;

    if (shiftChangedText) {
        key.consumedMods = protocol::mods::kShift;
    }

    // A dead key (when no input method takes it) types nothing yet: the
    // character comes with the next key. Sent as a plain key, the Kitty
    // keyboard protocol would report it (CSI 39 u for a dead acute on the
    // quote key), and fish or Neovim would insert a stray character.
    key.composing = event.key() >= Qt::Key_Dead_Grave && event.key() <= Qt::Key_Dead_Longsolidusoverlay;

    return key;
}

std::uint16_t modifierBits(Qt::KeyboardModifiers modifiers)
{
    std::uint16_t bits = 0;

    if (modifiers.testFlag(Qt::ShiftModifier)) {
        bits |= protocol::mods::kShift;
    }

    if (modifiers.testFlag(Qt::ControlModifier)) {
        bits |= protocol::mods::kCtrl;
    }

    if (modifiers.testFlag(Qt::AltModifier)) {
        bits |= protocol::mods::kAlt;
    }

    if (modifiers.testFlag(Qt::MetaModifier)) {
        bits |= protocol::mods::kSuper;
    }

    return bits;
}

} // namespace matute::client
