// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/buttons.h"
#include "config/custom_shortcuts.h"
#include "config/keybindings.h"
#include "config/layouts.h"

#include <QLatin1StringView>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace matute::config {

// A color as 0xAARRGGBB (the same layout as QRgb, without needing QtGui).
using Rgba = std::uint32_t;

// Every user setting with its default. The defaults here are the only ones:
// the schema (schema.h) reads them to write the reference file, and the GUI
// and the daemon read the values. Adding a setting: a member here, a row in
// schema.cpp kSpecs, then the code that uses it.
struct Settings {
    // [interface]
    double interfaceScale = 1.0;
    bool titleBar = true;
    bool shortenHome = true;
    QString interfaceTheme = QStringLiteral("dark");

    // The window's buttons, next to the main menu (buttons.h): these unless
    // the file lists others. None is built in.
    std::vector<ButtonDefinition> buttons = {
        ButtonDefinition{.icon = QStringLiteral("cod-reply"), .kind = ButtonKind::Action, .command = QStringLiteral("go-back"), .enter = true, .middle = {}},
        ButtonDefinition{.icon = QStringLiteral("cod-add"), .kind = ButtonKind::Action, .command = QStringLiteral("new-tab"), .enter = true, .middle = {}},
        ButtonDefinition{.icon = QStringLiteral("oct-stack"), .kind = ButtonKind::Action, .command = QStringLiteral("new-subtab"), .enter = true, .middle = {}},
        ButtonDefinition{
            .icon = QStringLiteral("cod-split_vertical"),
            .kind = ButtonKind::Action,
            .command = QStringLiteral("split-down"),
            .enter = true,
            .middle = ButtonCommand{.kind = ButtonKind::Action, .command = QStringLiteral("split-up"), .enter = true},
        },
        ButtonDefinition{
            .icon = QStringLiteral("cod-split_horizontal"),
            .kind = ButtonKind::Action,
            .command = QStringLiteral("split-right"),
            .enter = true,
            .middle = ButtonCommand{.kind = ButtonKind::Action, .command = QStringLiteral("split-left"), .enter = true},
        },
    };

    // [font]
    QString fontFamily = QStringLiteral("JetBrains Mono");
    double fontSize = 11.0;
    double fontLineHeight = 1.0;
    bool fontBold = true;
    bool fontItalic = true;

    // [cursor]
    QString cursorShape = QStringLiteral("block");
    bool cursorBlink = true;

    // [terminal]
    int padding = 8;
    int scrollbackLines = 10000;
    QString shell;
    bool copyOnSelect = false;
    QString scrollbar = QStringLiteral("overlay");
    bool jumpToBottom = true;

    // [session]
    bool restoreSession = true;
    bool restoreScrollback = true;

    // [web]
    bool webEnabled = false;
    int webPort = 7717;
    bool webReadOnly = false;

    // [colors]
    // A built-in scheme (config/color_themes.h); the color keys below that
    // the file doesn't set come from it.
    QString colorTheme = QStringLiteral("matute");

    Rgba foreground = 0xFFD7DAE0;
    Rgba background = 0xFF0E1014;
    Rgba cursor = 0xFFC8CCFF;
    Rgba selection = 0x668A93FF;

    // Matute's own ANSI palette, tuned for the default background:
    // 0-7 normal, 8-15 bright.
    std::array<Rgba, 16> palette = {
        0xFF1C1F26, // black
        0xFFE26D75, // red
        0xFF7FC98F, // green
        0xFFE0B866, // yellow
        0xFF6F9BF0, // blue
        0xFFB98EF0, // magenta
        0xFF5FC4C9, // cyan
        0xFFC9CCD4, // white
        0xFF4A4F5C, // bright black
        0xFFF2858C, // bright red
        0xFF98DDA6, // bright green
        0xFFF0CC80, // bright yellow
        0xFF8DB2FA, // bright blue
        0xFFC9A3F5, // bright magenta
        0xFF7DD6DA, // bright cyan
        0xFFEEF0F4, // bright white
    };

    // [tabs]
    bool confirmTabClose = false;
    QString tabBell = QStringLiteral("sticky");
    bool stickyFilter = false;
    bool tabPaneCount = true;
    bool tabAutoCollapse = false;
    bool tabIcons = true;
    bool tabPeek = false;
    QString tabPeekSize = QStringLiteral("medium");

    // [panes]
    double unfocusedDim = 0.12;
    bool paneHeaders = true;

    // [notifications]
    bool desktopNotifications = true;
    bool notifyDone = true;
    bool notifyNeedsInput = true;
    bool notifyPrograms = true;
    bool notificationSound = true;

    // [background]
    QString backgroundAnimation = QStringLiteral("off");
    double backgroundOpacity = 0.7;
    double backgroundSpeed = 1.0;
    double backgroundBrightness = 0.7;
    double backgroundHue = 0.0;
    double backgroundSaturation = 1.0;
    bool backgroundPauseUnfocused = false;
    double backgroundRotateMinutes = 10.0;
    QStringList backgroundRotateSet;

    // [layouts.<id>], in file order. Not in the schema table: they are
    // named by the user and checked by config_file.cpp itself.
    std::vector<LayoutDefinition> layouts;

    // [tabs.symbols]: what a tab icon shows for a word or a whole name
    // (lowercased) instead of the default: the icon text, one character (a
    // glyph of the bundled symbols font, or a letter or digit). Checked by
    // config_file.cpp (tab_symbols.h parseTabSymbol).
    std::map<QString, QString> tabSymbols;

    // [tabs.colors]: the color of a tab whose word or whole name (lowercased)
    // is listed, instead of the automatic one: one of protocol::kTabColors.
    // Checked by config_file.cpp.
    std::map<QString, QString> tabColors;

    // [tabs.backgrounds]: the animated background of a tab whose word or
    // whole name (lowercased) is listed, instead of background.animation:
    // one of kBackgroundAnimations. Checked by config_file.cpp.
    std::map<QString, QString> tabBackgrounds;

    // [keybindings]: the keys of the actions the file sets (an empty list
    // unbinds one); every other action keeps its default keys. Not in the
    // schema table either: keybindings.cpp has the actions.
    std::map<Action, std::vector<QKeyCombination>> keyBindings;

    // [keybindings] custom: the user's own shortcuts (a shell command or a
    // layout), in file order. Checked by config_file.cpp.
    std::vector<CustomShortcut> customShortcuts;

    // The keys an action has with these settings: its own list, or its
    // default.
    [[nodiscard]] std::vector<QKeyCombination> keysFor(Action action) const;

    friend bool operator==(const Settings&, const Settings&) = default;
};

// The interface.theme values: the colors of the sidebar, menus, dialogs and
// windows ("auto" follows the desktop's light or dark preference).
inline constexpr std::array kInterfaceThemes = {
    QLatin1StringView("dark"),
    QLatin1StringView("light"),
    QLatin1StringView("auto"),
};

// The cursor.shape values.
inline constexpr std::array kCursorShapes = {
    QLatin1StringView("block"),
    QLatin1StringView("bar"),
    QLatin1StringView("underline"),
};

// The terminal.scrollbar values: where a pane's scrollbar is ("overlay": over
// the text's right edge, shown while scrolling; "always": in a strip of its
// own next to the text).
inline constexpr std::array kScrollbarModes = {
    QLatin1StringView("overlay"),
    QLatin1StringView("always"),
    QLatin1StringView("off"),
};

// The tabs.bell values: how a terminal bell shows up on a tab in the sidebar.
inline constexpr std::array kTabBellModes = {
    QLatin1StringView("off"),
    QLatin1StringView("flash"),
    QLatin1StringView("sticky"),
};

// The tabs.peek-size values: the tab peek's card, small to large.
inline constexpr std::array kTabPeekSizes = {
    QLatin1StringView("small"),
    QLatin1StringView("medium"),
    QLatin1StringView("large"),
};

// The background.animation values: "off", "random" (one of the presets,
// changed every background.rotate-minutes), then the animated presets the GUI
// draws behind the terminals (client/background_view.cpp has one shader per name).
inline constexpr std::array kBackgroundAnimations = {
    QLatin1StringView("off"),
    QLatin1StringView("random"),
    QLatin1StringView("plasma"),
    QLatin1StringView("drift"),
    QLatin1StringView("ink"),
    QLatin1StringView("stars"),
    QLatin1StringView("kaleido"),
    QLatin1StringView("horizon"),
    QLatin1StringView("aurora"),
    QLatin1StringView("rain"),
    QLatin1StringView("mist"),
    QLatin1StringView("mandala"),
    QLatin1StringView("acid"),
    QLatin1StringView("waves"),
    QLatin1StringView("cells"),
    QLatin1StringView("hex"),
    QLatin1StringView("silk"),
    QLatin1StringView("tunnel"),
    QLatin1StringView("lava"),
};

// The presets alone: kBackgroundAnimations without "off" and "random".
inline constexpr std::span<const QLatin1StringView> kBackgroundPresets = std::span(kBackgroundAnimations).subspan(2);

// True for one of kBackgroundAnimations (exact case).
[[nodiscard]] inline bool isBackgroundAnimation(QStringView name)
{
    return std::ranges::any_of(kBackgroundAnimations, [name](QLatin1StringView animation) {
        return name == animation;
    });
}

// "#rrggbb" or "#rrggbbaa" (case-insensitive) to a color; nullopt otherwise.
std::optional<Rgba> parseColor(QStringView text);

// "#rrggbb", or "#rrggbbaa" when the color isn't opaque.
QString formatColor(Rgba color);

} // namespace matute::config
