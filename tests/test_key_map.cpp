// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_bindings.h"
#include "client/key_map.h"

#include <QKeyEvent>
#include <QSet>
#include <QTest>

#include <memory>

using namespace matute;
using namespace matute::client;

class TestKeyMap : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void evdevCodes();
    void qtKeyFallback();
    void unshifted();
    void translateCtrlLetter();
    void translateShiftedSymbol();
    void translateRightModifier();
    void translateWithoutScanCode();
    void bindings();

private:
    // A key event as Wayland delivers it: evdev code + 8 as the scan code.
    static std::unique_ptr<QKeyEvent> press(int key, Qt::KeyboardModifiers modifiers, std::uint32_t evdev, const QString& text);
};

std::unique_ptr<QKeyEvent> TestKeyMap::press(int key, Qt::KeyboardModifiers modifiers, std::uint32_t evdev, const QString& text)
{
    return std::make_unique<QKeyEvent>(QEvent::KeyPress, key, modifiers, evdev == 0 ? 0 : evdev + 8, 0, 0, text);
}

void TestKeyMap::evdevCodes()
{
    QCOMPARE(codeForEvdev(1), QStringLiteral("Escape"));
    QCOMPARE(codeForEvdev(30), QStringLiteral("KeyA"));
    QCOMPARE(codeForEvdev(28), QStringLiteral("Enter"));
    QCOMPARE(codeForEvdev(96), QStringLiteral("NumpadEnter"));
    QCOMPARE(codeForEvdev(103), QStringLiteral("ArrowUp"));
    QCOMPARE(codeForEvdev(125), QStringLiteral("MetaLeft"));
    QCOMPARE(codeForEvdev(194), QStringLiteral("F24"));
    QVERIFY(codeForEvdev(0).isEmpty());
    QVERIFY(codeForEvdev(84).isEmpty());
    QVERIFY(codeForEvdev(9999).isEmpty());
}

void TestKeyMap::qtKeyFallback()
{
    QCOMPARE(codeForQtKey(Qt::Key_A, false), QStringLiteral("KeyA"));
    QCOMPARE(codeForQtKey(Qt::Key_Exclam, false), QStringLiteral("Digit1"));
    QCOMPARE(codeForQtKey(Qt::Key_BraceLeft, false), QStringLiteral("BracketLeft"));
    QCOMPARE(codeForQtKey(Qt::Key_Return, false), QStringLiteral("Enter"));
    QCOMPARE(codeForQtKey(Qt::Key_Enter, false), QStringLiteral("NumpadEnter"));
    QCOMPARE(codeForQtKey(Qt::Key_Backtab, false), QStringLiteral("Tab"));
    QCOMPARE(codeForQtKey(Qt::Key_F12, false), QStringLiteral("F12"));
    QCOMPARE(codeForQtKey(Qt::Key_5, true), QStringLiteral("Numpad5"));
    QCOMPARE(codeForQtKey(Qt::Key_Plus, true), QStringLiteral("NumpadAdd"));
    QCOMPARE(codeForQtKey(Qt::Key_5, false), QStringLiteral("Digit5"));
    QVERIFY(codeForQtKey(Qt::Key_unknown, false).isEmpty());
}

void TestKeyMap::unshifted()
{
    QCOMPARE(unshiftedCodepoint(QStringLiteral("KeyA"), QStringLiteral("A")), std::uint32_t{'a'});
    QCOMPARE(unshiftedCodepoint(QStringLiteral("Digit1"), QStringLiteral("!")), std::uint32_t{'1'});
    QCOMPARE(unshiftedCodepoint(QStringLiteral("Quote"), QStringLiteral("\"")), std::uint32_t{'\''});

    // AZERTY: the key in the Q position types 'a'; the layout's letter wins.
    QCOMPARE(unshiftedCodepoint(QStringLiteral("KeyQ"), QStringLiteral("A")), std::uint32_t{'a'});
    QCOMPARE(unshiftedCodepoint(QStringLiteral("KeyE"), QStringLiteral("É")), std::uint32_t{U'é'});

    // Ctrl+C: no text, the code decides.
    QCOMPARE(unshiftedCodepoint(QStringLiteral("KeyC"), QString()), std::uint32_t{'c'});
    QCOMPARE(unshiftedCodepoint(QStringLiteral("Enter"), QString()), std::uint32_t{0});
}

void TestKeyMap::translateCtrlLetter()
{
    const auto event = press(Qt::Key_C, Qt::ControlModifier, 46, QStringLiteral("\x03"));
    const protocol::KeyInput key = translateKey(*event, protocol::KeyAction::Press);
    QCOMPARE(key.code, QStringLiteral("KeyC"));
    QCOMPARE(key.mods, protocol::mods::kCtrl);
    QVERIFY(key.text.isEmpty());
    QCOMPARE(key.unshifted, std::uint32_t{'c'});
    QCOMPARE(key.consumedMods, std::uint16_t{0});
}

void TestKeyMap::translateShiftedSymbol()
{
    const auto event = press(Qt::Key_Exclam, Qt::ShiftModifier, 2, QStringLiteral("!"));
    const protocol::KeyInput key = translateKey(*event, protocol::KeyAction::Repeat);
    QCOMPARE(key.action, protocol::KeyAction::Repeat);
    QCOMPARE(key.code, QStringLiteral("Digit1"));
    QCOMPARE(key.text, QStringLiteral("!"));
    QCOMPARE(key.unshifted, std::uint32_t{'1'});
    QCOMPARE(key.consumedMods, protocol::mods::kShift);
}

void TestKeyMap::translateRightModifier()
{
    // Platforms deliver a modifier key with the state before the press; Qt's
    // modifiers() then adds the key's own modifier.
    const auto event = press(Qt::Key_Control, Qt::NoModifier, 97, QString());
    const protocol::KeyInput key = translateKey(*event, protocol::KeyAction::Press);
    QCOMPARE(key.code, QStringLiteral("ControlRight"));
    QCOMPARE(key.mods, static_cast<std::uint16_t>(protocol::mods::kCtrl | protocol::mods::kCtrlRight));
}

void TestKeyMap::translateWithoutScanCode()
{
    // Synthesized events (tests, offscreen) carry no scan code.
    const auto event = press(Qt::Key_Return, Qt::NoModifier, 0, QStringLiteral("\r"));
    const protocol::KeyInput key = translateKey(*event, protocol::KeyAction::Press);
    QCOMPARE(key.code, QStringLiteral("Enter"));
    QVERIFY(key.text.isEmpty());
}

void TestKeyMap::bindings()
{
    const auto copy = press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, 46, QStringLiteral("\x03"));
    QCOMPARE(actionForKey(*copy), std::optional(Action::Copy));
    const auto paste = press(Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier | Qt::KeypadModifier, 47, QString());
    QCOMPARE(actionForKey(*paste), std::optional(Action::Paste));
    const auto interrupt = press(Qt::Key_C, Qt::ControlModifier, 46, QStringLiteral("\x03"));
    QVERIFY(!actionForKey(*interrupt).has_value());
    const auto newTab = press(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier, 28, QString());
    QCOMPARE(actionForKey(*newTab), std::optional(Action::NewTab));
    const auto nextTab = press(Qt::Key_PageDown, Qt::ControlModifier, 117, QString());
    QCOMPARE(actionForKey(*nextTab), std::optional(Action::NextTab));
    const auto focusLeft = press(Qt::Key_Left, Qt::ControlModifier | Qt::ShiftModifier, 113, QString());
    QCOMPARE(actionForKey(*focusLeft), std::optional(Action::FocusLeft));

    // Every action has exactly one binding, and no two bindings share keys.
    QSet<int> actions;
    QSet<int> keys;

    for (const KeyBinding& binding : keyBindings()) {
        QVERIFY(!actions.contains(static_cast<int>(binding.action)));
        QVERIFY(!keys.contains(binding.keys.toCombined()));
        actions.insert(static_cast<int>(binding.action));
        keys.insert(binding.keys.toCombined());
    }

    QCOMPARE(actions.size(), static_cast<int>(Action::Settings) + 1);
    QCOMPARE(shortcutText(Action::SplitRight), QStringLiteral("Ctrl+Shift+D"));
}

QTEST_GUILESS_MAIN(TestKeyMap)
#include "test_key_map.moc"
