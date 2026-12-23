// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/key_bindings.h"
#include "client/key_map.h"
#include "client/modifier_taps.h"
#include "client/mouse_gestures.h"
#include "config/settings.h"

#include <QKeyEvent>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <memory>

using namespace matute;
using namespace matute::client;

class TestKeyMap : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void cleanup();
    void evdevCodes();
    void qtKeyFallback();
    void modifierKeys();
    void unshifted();
    void translateCtrlLetter();
    void translateCtrlOnOtherLayouts();
    void translateShiftedSymbol();
    void translateRightModifier();
    void translateDeadKey();
    void translateWithoutScanCode();
    void bindings();
    void configuredBindings();
    void helpCoversEveryAction();
    void doubleTapBindings();
    void customShortcutBindings();
    void modifierTaps();
    void gestureBindings();
    void gestureTracker();

private:
    // A key event as Wayland delivers it: evdev code + 8 as the scan code.
    static std::unique_ptr<QKeyEvent> press(int key, Qt::KeyboardModifiers modifiers, std::uint32_t evdev, const QString& text);
};

std::unique_ptr<QKeyEvent> TestKeyMap::press(int key, Qt::KeyboardModifiers modifiers, std::uint32_t evdev, const QString& text)
{
    return std::make_unique<QKeyEvent>(QEvent::KeyPress, key, modifiers, evdev == 0 ? 0 : evdev + 8, 0, 0, text);
}

void TestKeyMap::cleanup()
{
    // Back to the default bindings after each test, so a failure partway
    // through one that rebinds keys doesn't leak into the next.
    setKeyBindings(matute::config::Settings{});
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

void TestKeyMap::modifierKeys()
{
    QVERIFY(isModifierKey(Qt::Key_Control));
    QVERIFY(isModifierKey(Qt::Key_Shift));
    QVERIFY(isModifierKey(Qt::Key_Alt));
    QVERIFY(isModifierKey(Qt::Key_AltGr));
    QVERIFY(isModifierKey(Qt::Key_Meta));
    QVERIFY(isModifierKey(Qt::Key_Super_L));
    QVERIFY(isModifierKey(Qt::Key_CapsLock));
    QVERIFY(!isModifierKey(Qt::Key_C));
    QVERIFY(!isModifierKey(Qt::Key_Return));
    QVERIFY(!isModifierKey(Qt::Key_Space));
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

void TestKeyMap::translateCtrlOnOtherLayouts()
{
    // Dvorak's C sits on the US "I" key: Ctrl+C must not become Ctrl+I.
    const auto dvorak = press(Qt::Key_C, Qt::ControlModifier, 23, QStringLiteral("\x03"));
    const protocol::KeyInput letter = translateKey(*dvorak, protocol::KeyAction::Press);
    QCOMPARE(letter.code, QStringLiteral("KeyC"));
    QCOMPARE(letter.unshifted, std::uint32_t{'c'});

    // ...and its "[" on the US "-" key: Ctrl+[ is Esc there too.
    const auto bracket = press(Qt::Key_BracketLeft, Qt::ControlModifier, 12, QStringLiteral("\x1b"));
    QCOMPARE(translateKey(*bracket, protocol::KeyAction::Press).code, QStringLiteral("BracketLeft"));

    // A Cyrillic letter has no ASCII key: its position decides, as before.
    const auto cyrillic = press(0x0421, Qt::ControlModifier, 46, QString());
    QCOMPARE(translateKey(*cyrillic, protocol::KeyAction::Press).code, QStringLiteral("KeyC"));

    // Without Ctrl the text says it all: the physical key stays.
    const auto plain = press(Qt::Key_C, Qt::NoModifier, 23, QStringLiteral("c"));
    QCOMPARE(translateKey(*plain, protocol::KeyAction::Press).code, QStringLiteral("KeyI"));

    // The keypad keeps its own keys.
    const auto keypad = press(Qt::Key_5, Qt::ControlModifier | Qt::KeypadModifier, 76, QString());
    QCOMPARE(translateKey(*keypad, protocol::KeyAction::Press).code, QStringLiteral("Numpad5"));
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

void TestKeyMap::translateDeadKey()
{
    // A dead acute on the quote key is part of a composition, never a key
    // of its own; the letter it makes arrives as an ordinary key.
    const auto dead = press(Qt::Key_Dead_Acute, Qt::NoModifier, 40, QString());
    const protocol::KeyInput key = translateKey(*dead, protocol::KeyAction::Press);
    QCOMPARE(key.code, QStringLiteral("Quote"));
    QVERIFY(key.composing);

    const auto letter = press(Qt::Key_Eacute, Qt::NoModifier, 18, QStringLiteral("é"));
    QVERIFY(!translateKey(*letter, protocol::KeyAction::Press).composing);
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
    const auto closePane = press(Qt::Key_W, Qt::ControlModifier | Qt::ShiftModifier, 17, QString());
    QCOMPARE(actionForKey(*closePane), std::optional(Action::ClosePane));

    // Non-core actions are unbound by default so they reach TUI apps and editors.
    const auto closeTab = press(Qt::Key_Q, Qt::ControlModifier | Qt::ShiftModifier, 16, QString());
    QVERIFY(!actionForKey(*closeTab).has_value());
    const auto focusLeft = press(Qt::Key_Left, Qt::ControlModifier | Qt::ShiftModifier, 113, QString());
    QVERIFY(!actionForKey(*focusLeft).has_value());
    const auto altThree = press(Qt::Key_3, Qt::AltModifier, 12, QString());
    QVERIFY(!actionForKey(*altThree).has_value());

    // Find, the command palette and font zoom are unbound too (editors like
    // Flow use Ctrl+Shift+P / Ctrl+Shift+F themselves).
    const auto palette = press(Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier, 33, QString());
    QVERIFY(!actionForKey(*palette).has_value());
    const auto find = press(Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier, 41, QString());
    QVERIFY(!actionForKey(*find).has_value());
    const auto fontBigger = press(Qt::Key_Equal, Qt::ControlModifier, 21, QStringLiteral("="));
    QVERIFY(!actionForKey(*fontBigger).has_value());

    // By default only the 6 core actions have keys, and no two share keys.
    QSet<int> actions;
    QSet<int> keys;

    for (const KeyBinding& binding : keyBindings()) {
        QVERIFY(!actions.contains(static_cast<int>(binding.action)));
        QVERIFY(!keys.contains(binding.keys.toCombined()));
        actions.insert(static_cast<int>(binding.action));
        keys.insert(binding.keys.toCombined());
    }

    QCOMPARE(actions.size(), 6);
    QVERIFY(keysFor(Action::CloseTab).empty());
    QVERIFY(keysFor(Action::SplitRight).empty());
    QCOMPARE(shortcutText(Action::NewTab), QStringLiteral("Ctrl+Shift+T"));
    QCOMPARE(shortcutText(Action::ScrollPageDown), QStringLiteral("Shift+PgDn"));
    QVERIFY(shortcutText(Action::SplitUp).isEmpty());

    // tabNumber maps GoToTab1..8 to 1..8 and GoToLastTab to 0.
    QCOMPARE(tabNumber(Action::GoToTab1), std::optional(1));
    QCOMPARE(tabNumber(Action::GoToTab8), std::optional(8));
    QCOMPARE(tabNumber(Action::GoToLastTab), std::optional(0));
    QVERIFY(!tabNumber(Action::NewTab).has_value());

    // Shift+PgUp scrolls; Ctrl+Shift+PgUp is unbound by default.
    const auto pageUp = press(Qt::Key_PageUp, Qt::ShiftModifier, 112, QString());
    QCOMPARE(actionForKey(*pageUp), std::optional(Action::ScrollPageUp));
    const auto moveUp = press(Qt::Key_PageUp, Qt::ControlModifier | Qt::ShiftModifier, 112, QString());
    QVERIFY(!actionForKey(*moveUp).has_value());

    // Keypad +, - and 0 change the font size like the main-row keys.
    matute::config::Settings fontKeys;
    fontKeys.keyBindings[Action::FontBigger] = {QKeyCombination(Qt::ControlModifier, Qt::Key_Equal)};
    fontKeys.keyBindings[Action::FontSmaller] = {QKeyCombination(Qt::ControlModifier, Qt::Key_Minus)};
    fontKeys.keyBindings[Action::FontReset] = {QKeyCombination(Qt::ControlModifier, Qt::Key_0)};
    setKeyBindings(fontKeys);
    const auto keypadPlus = press(Qt::Key_Plus, Qt::ControlModifier | Qt::KeypadModifier, 78, QStringLiteral("+"));
    QCOMPARE(actionForKey(*keypadPlus), std::optional(Action::FontBigger));
    const auto keypadMinus = press(Qt::Key_Minus, Qt::ControlModifier | Qt::KeypadModifier, 74, QStringLiteral("-"));
    QCOMPARE(actionForKey(*keypadMinus), std::optional(Action::FontSmaller));
    const auto keypadZero = press(Qt::Key_0, Qt::ControlModifier | Qt::KeypadModifier, 82, QStringLiteral("0"));
    QCOMPARE(actionForKey(*keypadZero), std::optional(Action::FontReset));

    // Keypad Enter matches an Enter binding; Shift+Tab (Backtab) a Tab one.
    matute::config::Settings settings;
    settings.keyBindings[Action::NewTab] = {QKeyCombination(Qt::ControlModifier, Qt::Key_Return)};
    settings.keyBindings[Action::NextTab] = {QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_Tab)};
    setKeyBindings(settings);
    const auto keypadEnter = press(Qt::Key_Enter, Qt::ControlModifier | Qt::KeypadModifier, 96, QString());
    QCOMPARE(actionForKey(*keypadEnter), std::optional(Action::NewTab));
    const auto backtab = press(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier, 15, QString());
    QCOMPARE(actionForKey(*backtab), std::optional(Action::NextTab));
    setKeyBindings(matute::config::Settings{});
}

void TestKeyMap::configuredBindings()
{
    // Several keys, none, and the defaults for the rest.
    matute::config::Settings settings;
    settings.keyBindings[Action::NewTab] = {QKeyCombination(Qt::NoModifier, Qt::Key_F2), QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_T)};
    settings.keyBindings[Action::Copy] = {};
    settings.keyBindings[Action::GoToTab1] = {QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_1)};
    settings.keyBindings[Action::GoToTab3] = {QKeyCombination(Qt::AltModifier, Qt::Key_3)};
    settings.keyBindings[Action::FontSmaller] = {QKeyCombination(Qt::ControlModifier, Qt::Key_Minus)};
    setKeyBindings(settings);

    const auto f2 = press(Qt::Key_F2, {}, 60, QString());
    QCOMPARE(actionForKey(*f2), std::optional(Action::NewTab));
    const auto newTab = press(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier, 20, QString());
    QCOMPARE(actionForKey(*newTab), std::optional(Action::NewTab));
    QCOMPARE(shortcutText(Action::NewTab), QStringLiteral("F2"));
    const auto copy = press(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier, 46, QString());
    QVERIFY(!actionForKey(*copy).has_value());
    QVERIFY(shortcutText(Action::Copy).isEmpty());
    QCOMPARE(actionForKey(*press(Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier, 47, QString())), std::optional(Action::Paste));

    // Ctrl+Shift+1 arrives as "!" on a US keyboard: the key's US position matches.
    const auto shiftedDigit = press(Qt::Key_Exclam, Qt::ControlModifier | Qt::ShiftModifier, 2, QStringLiteral("!"));
    QCOMPARE(actionForKey(*shiftedDigit), std::optional(Action::GoToTab1));

    // A Russian layout types "Е" on the T key: Ctrl+Shift+T still opens a tab.
    const auto cyrillic = press(0x0415, Qt::ControlModifier | Qt::ShiftModifier, 20, QString());
    QCOMPARE(actionForKey(*cyrillic), std::optional(Action::NewTab));

    // Dvorak's Ctrl+[ (Esc) sits on the US "-" key: it stays a terminal key
    // instead of matching Ctrl+- (Smaller Font).
    const auto dvorakBracket = press(Qt::Key_BracketLeft, Qt::ControlModifier, 12, QStringLiteral("\x1b"));
    QVERIFY(!actionForKey(*dvorakBracket).has_value());

    // AZERTY's digit row types ASCII without Shift ('"' on the 3 key): Alt+"
    // is still Alt+3. (Tab 3, since Go to Tab 1 is rebound above.)
    const auto azertyThree = press(Qt::Key_QuoteDbl, Qt::AltModifier, 4, QStringLiteral("\""));
    QCOMPARE(actionForKey(*azertyThree), std::optional(Action::GoToTab3));

    // A Latin letter is taken as typed (AZERTY's Z isn't matched by its US position, W).
    settings.keyBindings[Action::ToggleZoom] = {QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_W)};
    settings.keyBindings[Action::ClosePane] = {};
    setKeyBindings(settings);
    const auto azertyZ = press(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier, 17, QString());
    QVERIFY(!actionForKey(*azertyZ).has_value());

    setKeyBindings(matute::config::Settings{});
    QCOMPARE(actionForKey(*copy), std::optional(Action::Copy));
}

void TestKeyMap::helpCoversEveryAction()
{
    // The Keyboard Shortcuts card lists every action once; a row shows keys
    // unless its action is unbound.
    QSet<int> listed;

    for (const HelpSection& section : helpSections()) {
        QVERIFY(!section.title.isEmpty());
        QVERIFY(!section.rows.empty());

        for (const HelpRow& row : section.rows) {
            QVERIFY(!row.label.isEmpty());

            const bool allUnbound = !row.actions.empty() && std::ranges::all_of(row.actions, [](Action action) {
                return keysFor(action).empty();
            });

            QVERIFY(!row.keys.empty() || allUnbound);

            for (const Action action : row.actions) {
                QVERIFY2(!listed.contains(static_cast<int>(action)), qPrintable(actionLabel(action)));
                listed.insert(static_cast<int>(action));
            }
        }
    }

    QCOMPARE(listed.size(), matute::config::kActionCount);

    // Grouped rows split up once one of them is rebound.
    const auto rowCount = [] {
        std::size_t count = 0;

        for (const HelpSection& section : helpSections()) {
            count += section.rows.size();
        }

        return count;
    };

    const std::size_t grouped = rowCount();
    matute::config::Settings settings;
    settings.keyBindings[Action::FocusLeft] = {QKeyCombination(Qt::AltModifier, Qt::Key_H)};
    setKeyBindings(settings);
    QCOMPARE(rowCount(), grouped + 3);

    // Binding all four directions with matching modifiers collapses them back
    // into one row ("Alt+Arrows").
    settings.keyBindings[Action::FocusLeft] = {QKeyCombination(Qt::AltModifier, Qt::Key_Left)};
    settings.keyBindings[Action::FocusRight] = {QKeyCombination(Qt::AltModifier, Qt::Key_Right)};
    settings.keyBindings[Action::FocusUp] = {QKeyCombination(Qt::AltModifier, Qt::Key_Up)};
    settings.keyBindings[Action::FocusDown] = {QKeyCombination(Qt::AltModifier, Qt::Key_Down)};
    setKeyBindings(settings);
    QCOMPARE(rowCount(), grouped);
    setKeyBindings(matute::config::Settings{});
}

void TestKeyMap::doubleTapBindings()
{
    matute::config::Settings settings;
    settings.keyBindings[Action::CommandPalette] = {QKeyCombination(Qt::Key_Control)};
    setKeyBindings(settings);

    QCOMPARE(actionForDoubleTap(Qt::Key_Control), std::optional(Action::CommandPalette));
    QVERIFY(!actionForDoubleTap(Qt::Key_Shift).has_value());
    QCOMPARE(shortcutText(Action::CommandPalette), QStringLiteral("Ctrl Ctrl"));

    // The lone Ctrl press and release stay terminal keys.
    const auto ctrl = press(Qt::Key_Control, Qt::ControlModifier, 29, QString());
    QVERIFY(!actionForKey(*ctrl).has_value());
    const QKeyEvent release(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
    QVERIFY(!actionForKey(release).has_value());

    setKeyBindings(matute::config::Settings{});
}

void TestKeyMap::customShortcutBindings()
{
    using matute::config::ButtonKind;
    using matute::config::CustomShortcut;

    matute::config::Settings settings;

    settings.customShortcuts = {
        CustomShortcut{.keys = {QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_G)}, .command = {.kind = ButtonKind::Run, .command = QStringLiteral("git status"), .enter = true}},
        CustomShortcut{.keys = {QKeyCombination(Qt::Key_Shift)}, .command = {.kind = ButtonKind::Layout, .command = QStringLiteral("dev"), .enter = true}},
    };

    setKeyBindings(settings);

    // Matched like an action's key, other layouts included; never an action.
    const auto git = press(Qt::Key_G, Qt::ControlModifier | Qt::AltModifier, 34, QString());
    QCOMPARE(customShortcutForKey(*git), std::optional(0));
    QVERIFY(!actionForKey(*git).has_value());
    QVERIFY(isBoundKey(*git));
    const auto cyrillic = press(0x41F, Qt::ControlModifier | Qt::AltModifier, 34, QString());
    QCOMPARE(customShortcutForKey(*cyrillic), std::optional(0));

    // Actions aren't shortcuts.
    const auto newTab = press(Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier, 20, QString());
    QVERIFY(!customShortcutForKey(*newTab).has_value());
    QVERIFY(isBoundKey(*newTab));
    QVERIFY(!isBoundKey(*press(Qt::Key_G, Qt::ControlModifier, 34, QString())));

    // Double taps, and the Keyboard Shortcuts card's Custom section.
    QCOMPARE(customShortcutForDoubleTap(Qt::Key_Shift), std::optional(1));
    QVERIFY(!customShortcutForDoubleTap(Qt::Key_Control).has_value());
    const std::vector<HelpSection> sections = helpSections();

    const auto custom = std::ranges::find_if(sections, [](const HelpSection& section) {
        return section.title == QStringLiteral("Custom");
    });

    QVERIFY(custom != sections.end());
    QCOMPARE(custom->rows.size(), std::size_t{2});
    QCOMPARE(custom->rows.front().label, QStringLiteral("git status"));
    QCOMPARE(custom->rows.back().label, QStringLiteral("New Tab: dev"));

    // What the Key Bindings window records: the key as written, a letter of
    // another layout as the US key at its place, nothing for a lone modifier.
    QCOMPARE(boundKeyOf(*cyrillic), std::optional(QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_G)));
    QCOMPARE(boundKeyOf(*newTab), std::optional(QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_T)));
    QVERIFY(!boundKeyOf(*press(Qt::Key_Control, Qt::ControlModifier, 29, QString())).has_value());

    setKeyBindings(matute::config::Settings{});
}

void TestKeyMap::modifierTaps()
{
    QObject window;
    ModifierTaps taps;
    taps.watch(&window);
    QSignalSpy spy(&taps, &ModifierTaps::doubleTapped);

    const auto send = [&window](QEvent::Type type, int key, Qt::KeyboardModifiers modifiers) {
        QKeyEvent event(type, key, modifiers);
        QCoreApplication::sendEvent(&window, &event);
    };

    const auto tap = [&send](int key, Qt::KeyboardModifier flag) {
        send(QEvent::KeyPress, key, flag);
        send(QEvent::KeyRelease, key, Qt::NoModifier);
    };

    // Two quick taps fire once; a third in the same run doesn't.
    tap(Qt::Key_Control, Qt::ControlModifier);
    QCOMPARE(spy.count(), 0);
    tap(Qt::Key_Control, Qt::ControlModifier);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).value<Qt::Key>(), Qt::Key_Control);
    tap(Qt::Key_Control, Qt::ControlModifier);
    QCOMPARE(spy.count(), 1);

    // A chord in between (Ctrl+C Ctrl+C) never counts.
    QTest::qWait(400);
    spy.clear();
    send(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
    send(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
    send(QEvent::KeyRelease, Qt::Key_C, Qt::ControlModifier);
    send(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
    send(QEvent::KeyPress, Qt::Key_Control, Qt::ControlModifier);
    send(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
    send(QEvent::KeyRelease, Qt::Key_C, Qt::ControlModifier);
    send(QEvent::KeyRelease, Qt::Key_Control, Qt::NoModifier);
    QCOMPARE(spy.count(), 0);

    // Different modifiers, or one held with another, don't pair up.
    tap(Qt::Key_Control, Qt::ControlModifier);
    tap(Qt::Key_Shift, Qt::ShiftModifier);
    QCOMPARE(spy.count(), 0);
    send(QEvent::KeyPress, Qt::Key_Shift, Qt::ShiftModifier | Qt::ControlModifier);
    send(QEvent::KeyRelease, Qt::Key_Shift, Qt::ControlModifier);
    QCOMPARE(spy.count(), 0);

    // Too slow between taps, or held too long, starts over.
    QTest::qWait(400);
    tap(Qt::Key_Shift, Qt::ShiftModifier);
    QTest::qWait(400);
    tap(Qt::Key_Shift, Qt::ShiftModifier);
    QCOMPARE(spy.count(), 0);
    QTest::qWait(400);
    send(QEvent::KeyPress, Qt::Key_Alt, Qt::AltModifier);
    QTest::qWait(300);
    send(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier);
    tap(Qt::Key_Alt, Qt::AltModifier);
    QCOMPARE(spy.count(), 0);
    tap(Qt::Key_Alt, Qt::AltModifier);
    QCOMPARE(spy.count(), 1);
}

QTEST_GUILESS_MAIN(TestKeyMap)
void TestKeyMap::gestureBindings()
{
    using matute::config::Gesture;
    using matute::config::gestureKey;

    // Nothing bound by default, so the middle button stays a plain paste.
    QVERIFY(!hasGestureBindings());
    QVERIFY(!actionForGesture(Gesture::Up).has_value());

    matute::config::Settings settings;
    settings.keyBindings[Action::ScrollToTop] = {gestureKey(Gesture::Up)};

    settings.customShortcuts = {
        matute::config::CustomShortcut{
            .keys = {gestureKey(Gesture::DownUp)},
            .command = {.kind = matute::config::ButtonKind::Run, .command = QStringLiteral("ls"), .enter = true},
        },
    };

    setKeyBindings(settings);
    QVERIFY(hasGestureBindings());
    QCOMPARE(actionForGesture(Gesture::Up), std::optional(Action::ScrollToTop));
    QVERIFY(!actionForGesture(Gesture::Down).has_value());
    QVERIFY(!customShortcutForGesture(Gesture::Up).has_value());
    QCOMPARE(customShortcutForGesture(Gesture::DownUp), std::optional(0));
    QVERIFY(!actionForGesture(Gesture::DownUp).has_value());
    QCOMPARE(shortcutText(Action::ScrollToTop), QStringLiteral("Middle Up"));

    // A shortcut's gesture alone is enough to hold the middle press back.
    settings.keyBindings.clear();
    setKeyBindings(settings);
    QVERIFY(hasGestureBindings());

    setKeyBindings(matute::config::Settings{});
    QVERIFY(!hasGestureBindings());
}

void TestKeyMap::gestureTracker()
{
    using matute::config::Gesture;

    // Moves a fresh tracker from (100, 100) through `points`.
    const auto track = [](std::initializer_list<QPointF> points) {
        GestureTracker tracker;
        tracker.start(QPointF(100, 100));

        for (const QPointF point : points) {
            tracker.move(point);
        }

        return tracker;
    };

    // A click's wobble isn't a stroke.
    const GestureTracker still = track({QPointF(103, 98), QPointF(110, 105)});
    QVERIFY(!still.hasMoved());
    QVERIFY(!still.gesture().has_value());

    // Straight strokes, a little off axis, in many small steps.
    QCOMPARE(track({QPointF(102, 80), QPointF(104, 60), QPointF(105, 20)}).gesture(), std::optional(Gesture::Up));
    QCOMPARE(track({QPointF(95, 160)}).gesture(), std::optional(Gesture::Down));
    QCOMPARE(track({QPointF(40, 108)}).gesture(), std::optional(Gesture::Left));
    QCOMPARE(track({QPointF(140, 100), QPointF(200, 95)}).gesture(), std::optional(Gesture::Right));

    // One way and back.
    QCOMPARE(track({QPointF(100, 50), QPointF(100, 110)}).gesture(), std::optional(Gesture::UpDown));
    QCOMPARE(track({QPointF(100, 150), QPointF(100, 90)}).gesture(), std::optional(Gesture::DownUp));
    QCOMPARE(track({QPointF(50, 100), QPointF(110, 100)}).gesture(), std::optional(Gesture::LeftRight));
    QCOMPARE(track({QPointF(150, 100), QPointF(90, 100)}).gesture(), std::optional(Gesture::RightLeft));

    // A turn or a zigzag moved but is no gesture.
    const GestureTracker turn = track({QPointF(100, 50), QPointF(50, 50)});
    QVERIFY(turn.hasMoved());
    QVERIFY(!turn.gesture().has_value());
    QVERIFY(!track({QPointF(100, 50), QPointF(100, 110), QPointF(100, 50)}).gesture().has_value());

    // start() forgets the last path.
    GestureTracker reused = track({QPointF(100, 50)});
    reused.start(QPointF(0, 0));
    QVERIFY(!reused.hasMoved());
}

#include "test_key_map.moc"
