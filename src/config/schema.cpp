// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/schema.h"

#include "config/color_themes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace matute::config {

namespace {

using namespace Qt::StringLiterals;

// Reference comments are wrapped to this many columns (including "# ").
constexpr qsizetype kWrapColumn = 78;

// Every setting, in reference order (grouped by table). constexpr, so the
// colors.theme choices (an array defined in color_themes.cpp) are only
// referred to by address, whatever the order the files initialize in.
constexpr std::array kSpecs = {
    // [interface]
    SettingSpec{
        .table = "interface"_L1,
        .key = "scale"_L1,
        .field = &Settings::interfaceScale,
        .minimum = 0.5,
        .maximum = 3,
        .apply = Apply::Restart,
        .doc = "Zoom for the whole window: sidebar, tabs, menus, dialogs and the settings window. "
               "1.25 makes everything a quarter bigger. Terminal text keeps its font.size."_L1,
    },
    SettingSpec{
        .table = "interface"_L1,
        .key = "titlebar"_L1,
        .field = &Settings::titleBar,
        .doc = "Show the title bar across the top of the window: the main menu, the focused pane's title, and the "
               "minimize, maximize and close buttons. false moves the menu back to the top of the sidebar, which then "
               "also moves the window when dragged."_L1,
    },
    SettingSpec{
        .table = "interface"_L1,
        .key = "shorten-home"_L1,
        .field = &Settings::shortenHome,
        .doc = "Show directories inside your home directory with a ~ in the sidebar, the title bar and pane headers, "
               "as in ~/code. false shows every directory as its full path. The home directory itself is always "
               "shown in full."_L1,
    },
    SettingSpec{
        .table = "interface"_L1,
        .key = "theme"_L1,
        .field = &Settings::interfaceTheme,
        .apply = Apply::Restart,
        .choices = kInterfaceThemes,
        .doc = "Colors of the interface around the terminals: title bar, sidebar, menus, dialogs and the settings "
               "window. \"dark\", \"light\", or \"auto\" to follow the desktop's light or dark preference when "
               "Matute starts. The terminals keep their own colors (colors.theme); pick a light one to match."_L1,
    },
    SettingSpec{
        .table = "interface"_L1,
        .key = "buttons"_L1,
        .field = &Settings::buttons,
        .doc = "The buttons next to the Matute menu in the title bar (at the top of the sidebar with "
               "interface.titlebar = false). None is built in: the default ones below show unless you list your own, and "
               "then only the ones you list, in your order. Each one is an icon and what a click does: { icon = "
               "\"md-rocket\", action = \"split-right\" } runs an action (the names under [keybindings]), { icon = "
               "\"md-hammer\", layout = \"dev\" } opens a new tab with one of your layouts, and { icon = \"md-git\", "
               "run = \"git status\" } types a command into the focused pane and presses Enter (add enter = false to "
               "leave it at the prompt). { icon = \"md-robot\", combo = \"new-subtab => run claude\" } runs several "
               "of these in order, each once the one before it is done: steps separated by =>, each an action's name, "
               "\"layout dev\", \"run make\", \"type nano \" (no Enter) or \"wait 500ms\". Icons take the same values as [tabs.symbols]. Some actions' buttons do a "
               "little more: new-tab offers your layouts, go-back dims when there is no tab to go back to, and middle = { ... } gives a button a "
               "second command for a middle click, written the same way: { icon = \"md-rocket\", action = \"split-right\", "
               "middle = { action = \"split-left\" } }. Write one button per line between the brackets; "
               "\"Buttons\" in the main menu edits them without writing this by hand."_L1,
    },
    // [font]
    SettingSpec{
        .table = "font"_L1,
        .key = "family"_L1,
        .field = &Settings::fontFamily,
        .doc = R"(Terminal font family. JetBrains Mono ships with Matute and is used when the family named here isn't installed; an empty string gives the system's monospace font, and a generic name ("monospace", "sans-serif", "serif") the font your system uses for it. Icons (Nerd Font symbols) come from the bundled Symbols Nerd Font Mono.)"_L1,
    },
    SettingSpec{
        .table = "font"_L1,
        .key = "size"_L1,
        .field = &Settings::fontSize,
        .minimum = 4,
        .maximum = 96,
        .doc = "Terminal font size, in points."_L1,
    },
    SettingSpec{
        .table = "font"_L1,
        .key = "line-height"_L1,
        .field = &Settings::fontLineHeight,
        .minimum = 0.8,
        .maximum = 2,
        .doc = "Height of a row of text, as a multiple of the font's own line height: 1.2 adds a fifth more space "
               "between lines. Box drawing and block characters still join from row to row."_L1,
    },
    SettingSpec{
        .table = "font"_L1,
        .key = "bold"_L1,
        .field = &Settings::fontBold,
        .doc = "Draw bold text with the font's bold face. false draws it in the regular weight (its color is kept)."_L1,
    },
    SettingSpec{
        .table = "font"_L1,
        .key = "italic"_L1,
        .field = &Settings::fontItalic,
        .doc = "Draw italic text with the font's italic face. false draws it upright."_L1,
    },
    // [cursor]
    SettingSpec{
        .table = "cursor"_L1,
        .key = "shape"_L1,
        .field = &Settings::cursorShape,
        .choices = kCursorShapes,
        .doc = "Shape of the cursor until a program picks its own (editors often switch between a block and a bar): "
               "\"block\", \"bar\" or \"underline\". An unfocused pane shows a block as a hollow one."_L1,
    },
    SettingSpec{
        .table = "cursor"_L1,
        .key = "blink"_L1,
        .field = &Settings::cursorBlink,
        .doc = "Blink the cursor of the focused pane when the program asks for a blinking cursor. "
               "false keeps it steady."_L1,
    },
    // [terminal]
    SettingSpec{
        .table = "terminal"_L1,
        .key = "padding"_L1,
        .field = &Settings::padding,
        .minimum = 0,
        .maximum = 64,
        .doc = "Space between the text and the edges of a pane, in pixels."_L1,
    },
    SettingSpec{
        .table = "terminal"_L1,
        .key = "scrollback-lines"_L1,
        .field = &Settings::scrollbackLines,
        .minimum = 0,
        .maximum = 1'000'000,
        .apply = Apply::NewPanes,
        .doc = "Lines of history each pane keeps. A pane never keeps more than 1 GiB of it, which very wide panes reach before a million lines."_L1,
    },
    SettingSpec{
        .table = "terminal"_L1,
        .key = "shell"_L1,
        .field = &Settings::shell,
        .apply = Apply::NewPanes,
        .doc = "Program to run in new panes, started as a login shell. A name without a slash is "
               "looked up in $PATH. Empty: your login shell (from the user database, then $SHELL, "
               "then /bin/sh)."_L1,
    },
    SettingSpec{
        .table = "terminal"_L1,
        .key = "copy-on-select"_L1,
        .field = &Settings::copyOnSelect,
        .doc = "Copy selected text to the clipboard as soon as you release the mouse button, "
               "in addition to the primary (middle-click) selection."_L1,
    },
    SettingSpec{
        .table = "terminal"_L1,
        .key = "scrollbar"_L1,
        .field = &Settings::scrollbar,
        .choices = kScrollbarModes,
        .doc = "The scrollbar of a pane's history. \"overlay\": a thin bar over the right edge that shows while you "
               "scroll and gets wider under the pointer, where you can drag it or click above or below it to jump. "
               "\"always\": a bar that is always there, in a strip of its own next to the text (the pane loses a "
               "column or two). \"off\": none; the wheel and the keys still scroll."_L1,
    },
    SettingSpec{
        .table = "terminal"_L1,
        .key = "jump-to-bottom"_L1,
        .field = &Settings::jumpToBottom,
        .doc = "Show a Bottom button in a pane's lower right corner while you are scrolled back in its history; "
               "clicking it returns to the live output."_L1,
    },
    // [session]
    SettingSpec{
        .table = "session"_L1,
        .key = "restore"_L1,
        .field = &Settings::restoreSession,
        .doc = "Remember the open tabs (order, names, splits and their sizes, each pane's directory) and open them "
               "again when the daemon had to start anew: after a reboot, a crash, Quit and Kill All Sessions, or an "
               "update that needs a new daemon. Shells start fresh in their directories; what was running in them "
               "is not kept (see restore-scrollback for their text). false stops saving and never restores."_L1,
    },
    SettingSpec{
        .table = "session"_L1,
        .key = "restore-scrollback"_L1,
        .field = &Settings::restoreScrollback,
        .doc = "With session.restore, also keep the last lines of text of each pane and show them again above the "
               "new shell, ending in a line that says they are restored history: nothing in it is running. The text "
               "is saved next to the session file, readable only by you. false saves no terminal text and removes "
               "what was saved."_L1,
    },
    // [web]
    SettingSpec{
        .table = "web"_L1,
        .key = "enabled"_L1,
        .field = &Settings::webEnabled,
        .doc = "Serve a web page that shows your panes and lets you type into them, for checking on things from a "
               "phone or another computer. It listens on this machine only (127.0.0.1) and asks for an access "
               "token: `matutectl web` prints the address and the token. To reach it from other devices, put it on "
               "your tailnet: Web Access in the main menu, or `matutectl web --on --tailscale`. Anyone who gets in can "
               "run commands as you, so keep the token to yourself. It runs while the daemon does, also with the "
               "window closed: `matutectl web --off` stops it and takes it off the tailnet."_L1,
    },
    SettingSpec{
        .table = "web"_L1,
        .key = "port"_L1,
        .field = &Settings::webPort,
        .minimum = 1024,
        .maximum = 65535,
        .doc = "Port the web page is served on (on 127.0.0.1)."_L1,
    },
    SettingSpec{
        .table = "web"_L1,
        .key = "read_only"_L1,
        .field = &Settings::webReadOnly,
        .doc = "The web page only shows your panes: it can read their screens and history, but not type, paste, "
               "press keys or scroll inside programs. The daemon refuses that input, whatever the page sends."_L1,
    },
    // [colors]
    SettingSpec{
        .table = "colors"_L1,
        .key = "theme"_L1,
        .field = &Settings::colorTheme,
        .choices = kColorThemeNames,
        .doc = "Built-in terminal color scheme. The other colors settings start from it, and any of them "
               "set here wins over the theme's. The sidebar and menus keep their own colors."_L1,
    },
    SettingSpec{
        .table = "colors"_L1,
        .key = "foreground"_L1,
        .field = &Settings::foreground,
        .doc = "Default text color. Programs can change it while they run (OSC 10)."_L1,
    },
    SettingSpec{
        .table = "colors"_L1,
        .key = "background"_L1,
        .field = &Settings::background,
        .doc = "Default background color. Programs can change it while they run (OSC 11)."_L1,
    },
    SettingSpec{
        .table = "colors"_L1,
        .key = "cursor"_L1,
        .field = &Settings::cursor,
        .doc = "Cursor color, unless the program sets one (OSC 12)."_L1,
    },
    SettingSpec{
        .table = "colors"_L1,
        .key = "selection"_L1,
        .field = &Settings::selection,
        .doc = "Selection highlight, drawn over the text; use #rrggbbaa to keep the text readable "
               "through it."_L1,
    },
    SettingSpec{
        .table = "colors"_L1,
        .key = "palette"_L1,
        .field = &Settings::palette,
        .doc = "The 16 ANSI colors: black, red, green, yellow, blue, magenta, cyan and white, "
               "then the bright version of each. Programs can change them (OSC 4)."_L1,
    },
    // [tabs]
    SettingSpec{
        .table = "tabs"_L1,
        .key = "confirm-close"_L1,
        .field = &Settings::confirmTabClose,
        .doc = "Ask before closing a tab with its x button or its menu even when nothing but its "
               "shell runs. false closes idle tabs at once, like middle-click. A tab with a "
               "program running always asks."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "bell"_L1,
        .field = &Settings::tabBell,
        .choices = kTabBellModes,
        .doc = "How a terminal bell (or a background OSC 9/777 notification) shows up on a tab in "
               "the sidebar: \"sticky\" flashes the row and leaves a bell indicator on inactive tabs "
               "until you switch to them, \"flash\" only flashes the row briefly, and \"off\" ignores "
               "terminal bells."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "sticky-filter"_L1,
        .field = &Settings::stickyFilter,
        .doc = "Keep the sidebar filter after going to one of its tabs with a click or Enter, so a filter "
               "like >working stays until you clear it (Escape in the field, or Clear Filter in the filter "
               "menu). false, the default, clears the filter as soon as a tab is picked."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "pane-count"_L1,
        .field = &Settings::tabPaneCount,
        .doc = "Show the number of panes next to the name of a split tab in the sidebar. false hides it."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "auto-collapse"_L1,
        .field = &Settings::tabAutoCollapse,
        .doc = "Fold and unfold tab groups in the sidebar by themselves: only the group of the active tab shows "
               "its subtabs, every other one is a single row. false, the default, leaves each group the way "
               "you set it with the chevron on its row (or Collapse Group / Expand Group in a tab's menu), "
               "so the list doesn't jump as you go from tab to tab."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "icons"_L1,
        .field = &Settings::tabIcons,
        .doc = "Show a colored icon in front of each tab's name in the sidebar: a symbol for a name it knows "
               "(nix, ssh, git, docker, music, ...) or the first letter. It comes from the tab's own name, or "
               "from its directory while the name is automatic. Right-click a tab to pick its color. false "
               "hides the icons."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "peek"_L1,
        .field = &Settings::tabPeek,
        .doc = "Rest the pointer on a tab in the sidebar to peek at it: a card beside the sidebar shows the "
               "bottom of its pane, live, without leaving the tab you are on (the pane that needs you when an "
               "agent waits, else the tab's focused one). Click the card to go there. Off by default."_L1,
    },
    SettingSpec{
        .table = "tabs"_L1,
        .key = "peek-size"_L1,
        .field = &Settings::tabPeekSize,
        .choices = kTabPeekSizes,
        .doc = "How big the tab peek's card is (tabs.peek): \"small\" shows 12 rows of 70 columns, "
               "\"medium\" 20 rows of 100 and \"large\" 30 rows of 140, or what of it fits in the window. "
               "A wider pane is cut on the right."_L1,
    },
    // [panes]
    SettingSpec{
        .table = "panes"_L1,
        .key = "unfocused-dim"_L1,
        .field = &Settings::unfocusedDim,
        .minimum = 0,
        .maximum = 0.9,
        .doc = "How much the unfocused panes of a split tab are darkened: 0 turns it off."_L1,
    },
    SettingSpec{
        .table = "panes"_L1,
        .key = "headers"_L1,
        .field = &Settings::paneHeaders,
        .doc = "Show a bar over each pane of a split tab with its title, directory and a close button. It also "
               "drags the divider above it, so stacked panes need no visible divider. false hides the bars and "
               "puts a double line between stacked panes instead."_L1,
    },
    // [notifications]
    SettingSpec{
        .table = "notifications"_L1,
        .key = "desktop"_L1,
        .field = &Settings::desktopNotifications,
        .doc = "Desktop notifications when an agent in a pane you can't see finishes or needs "
               "input, and for notifications programs send (OSC 9 and 777). false turns all of them off; the "
               "settings below turn off one kind."_L1,
    },
    SettingSpec{
        .table = "notifications"_L1,
        .key = "done"_L1,
        .field = &Settings::notifyDone,
        .doc = "Notify when an agent finishes in a pane you can't see."_L1,
    },
    SettingSpec{
        .table = "notifications"_L1,
        .key = "needs-input"_L1,
        .field = &Settings::notifyNeedsInput,
        .doc = "Notify when an agent in a pane you can't see waits for your input or a permission."_L1,
    },
    SettingSpec{
        .table = "notifications"_L1,
        .key = "programs"_L1,
        .field = &Settings::notifyPrograms,
        .doc = "Show the notifications other programs send from a pane you can't see (OSC 9 and 777)."_L1,
    },
    SettingSpec{
        .table = "notifications"_L1,
        .key = "sound"_L1,
        .field = &Settings::notificationSound,
        .doc = "Let the desktop play its notification sound. false asks it to show Matute's notifications "
               "silently (desktops that don't support that keep their own behavior)."_L1,
    },
    // [background]
    SettingSpec{
        .table = "background"_L1,
        .key = "animation"_L1,
        .field = &Settings::backgroundAnimation,
        .choices = kBackgroundAnimations,
        .doc = "An animated background behind every tab, seen through the terminals (drawn with "
               "OpenGL). \"off\" keeps the plain, opaque terminal background. \"random\" picks one "
               "and fades to another every background.rotate-minutes."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "opacity"_L1,
        .field = &Settings::backgroundOpacity,
        .minimum = 0,
        .maximum = 1,
        .doc = "How opaque the terminals' default background is over the animation: 1 hides it, "
               "lower values let more of it through. Colored cell backgrounds stay opaque."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "speed"_L1,
        .field = &Settings::backgroundSpeed,
        .minimum = 0,
        .maximum = 5,
        .doc = "How fast the animation moves: 0.5 is half speed, 0 holds it still."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "brightness"_L1,
        .field = &Settings::backgroundBrightness,
        .minimum = 0,
        .maximum = 2,
        .doc = "Brightness of the animation: lower keeps text easier to read."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "hue"_L1,
        .field = &Settings::backgroundHue,
        .minimum = 0,
        .maximum = 360,
        .doc = "Turns every color of the animation around the color wheel by this many degrees: "
               "120 makes reds green and greens blue, 180 gives the opposite colors."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "saturation"_L1,
        .field = &Settings::backgroundSaturation,
        .minimum = 0,
        .maximum = 2,
        .doc = "How colorful the animation is: 0 is black and white, 1 its own colors, above 1 more vivid."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "pause-unfocused"_L1,
        .field = &Settings::backgroundPauseUnfocused,
        .doc = "Hold the animation still while the Matute window isn't focused, to save power. "
               "false keeps it moving while you work in another window beside it. It always "
               "stops while the window is minimized or hidden."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "rotate-minutes"_L1,
        .field = &Settings::backgroundRotateMinutes,
        .minimum = 0,
        .maximum = 1440,
        .doc = "With animation = \"random\", how many minutes each animation stays before it fades "
               "to another one. 0 keeps the one picked when Matute started."_L1,
    },
    SettingSpec{
        .table = "background"_L1,
        .key = "rotate-set"_L1,
        .field = &Settings::backgroundRotateSet,
        .choices = kBackgroundPresets,
        .doc = "The animations \"random\" picks from, like [\"drift\", \"mist\", \"aurora\"]. "
               "An empty list means all of them."_L1,
    },

};

// Lowercase with '_' read as '-', so "Scrollback_Lines" matches exactly.
QString normalized(QStringView word)
{
    QString out = word.toString().toLower();
    out.replace(QLatin1Char('_'), QLatin1Char('-'));
    return out;
}

// A TOML basic string literal.
QString quoted(const QString& text)
{
    QString out = QStringLiteral("\"");

    for (const QChar c : text) {
        switch (c.unicode()) {
        case '"':
            out += QStringLiteral("\\\"");
            break;
        case '\\':
            out += QStringLiteral("\\\\");
            break;
        case '\t':
            out += QStringLiteral("\\t");
            break;
        case '\n':
            out += QStringLiteral("\\n");
            break;
        case '\r':
            out += QStringLiteral("\\r");
            break;
        default:
            if (c.unicode() < 0x20 || c.unicode() == 0x7F) {
                out += QStringLiteral("\\u%1").arg(uint{c.unicode()}, 4, 16, QLatin1Char('0'));
            } else {
                out += c;
            }
        }
    }

    out += QLatin1Char('"');
    return out;
}

QString formatNumber(double value)
{
    QString text = QString::number(value, 'g', 15);

    // A TOML float needs a '.' or an exponent; 11 would read as an integer.
    if (!text.contains(QLatin1Char('.')) && !text.contains(QLatin1Char('e'))) {
        text += QStringLiteral(".0");
    }

    return text;
}

// Greedy word wrap into "# " comment lines.
void appendComment(QStringList& lines, const QString& text)
{
    QString line = QStringLiteral("#");

    for (const QString& word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (line.size() > 1 && line.size() + 1 + word.size() > kWrapColumn) {
            lines.append(line);
            line = QStringLiteral("#");
        }

        line += QLatin1Char(' ') + word;
    }

    lines.append(line);
}

} // namespace

QString SettingSpec::name() const
{
    return table + QLatin1Char('.') + key;
}

QString describeApply(Apply apply)
{
    switch (apply) {
    case Apply::Live:
        break;
    case Apply::NewPanes:
        return QStringLiteral("applies to new panes");
    case Apply::Restart:
        return QStringLiteral("applies after restarting Matute");
    }

    return QStringLiteral("applies at once");
}

std::span<const SettingSpec> settingSpecs()
{
    return kSpecs;
}

QStringList settingTables()
{
    QStringList tables;

    for (const SettingSpec& spec : kSpecs) {
        if (!tables.contains(spec.table)) {
            tables.append(spec.table);
        }
    }

    return tables;
}

const SettingSpec* findSetting(QStringView table, QStringView key)
{
    const auto* found = std::ranges::find_if(kSpecs, [&](const SettingSpec& spec) {
        return spec.table == table && spec.key == key;
    });

    return found != kSpecs.end() ? found : nullptr;
}

QString describeType(const SettingSpec& spec)
{
    const auto bounds = [&spec] {
        // Plain digits: "1000000", not "1e+06".
        const auto number = [](double value) {
            return QString::number(value, 'g', 10);
        };

        return QStringLiteral("from %1 to %2").arg(number(spec.minimum), number(spec.maximum));
    };

    return std::visit(
        [&](auto member) -> QString {
            using T = std::remove_cvref_t<decltype(std::declval<Settings>().*member)>;

            // "plasma", "drift", ...
            const auto quotedChoices = [&spec] {
                QStringList items;

                for (const QLatin1StringView choice : spec.choices) {
                    items.append(QStringLiteral("\"%1\"").arg(choice));
                }

                return items.join(QStringLiteral(", "));
            };

            if constexpr (std::is_same_v<T, bool>) {
                return QStringLiteral("true or false");
            } else if constexpr (std::is_same_v<T, int>) {
                return QStringLiteral("a whole number ") + bounds();
            } else if constexpr (std::is_same_v<T, double>) {
                return QStringLiteral("a number ") + bounds();
            } else if constexpr (std::is_same_v<T, QString>) {
                if (spec.choices.empty()) {
                    return QStringLiteral("a string");
                }

                return QStringLiteral("one of ") + quotedChoices();
            } else if constexpr (std::is_same_v<T, QStringList>) {
                if (spec.choices.empty()) {
                    return QStringLiteral("a list of strings");
                }

                return QStringLiteral("a list of any of ") + quotedChoices();
            } else if constexpr (std::is_same_v<T, Rgba>) {
                return QStringLiteral("a color (\"#rrggbb\" or \"#rrggbbaa\")");
            } else if constexpr (std::is_same_v<T, Palette>) {
                return QStringLiteral("a list of 16 colors");
            } else {
                return QStringLiteral("a list of up to %1 buttons, each { icon = \"...\", action = \"...\" } (or layout, or run with an optional enter; and an optional middle)").arg(kMaxButtons);
            }
        },
        spec.field
    );
}

QString tomlString(const QString& text)
{
    return quoted(text);
}

QString formatValue(const SettingSpec& spec, const Settings& settings)
{
    return std::visit(
        [&](auto member) -> QString {
            const auto& value = settings.*member;
            using T = std::remove_cvref_t<decltype(value)>;

            if constexpr (std::is_same_v<T, bool>) {
                return value ? QStringLiteral("true") : QStringLiteral("false");
            } else if constexpr (std::is_same_v<T, int>) {
                return QString::number(value);
            } else if constexpr (std::is_same_v<T, double>) {
                return formatNumber(value);
            } else if constexpr (std::is_same_v<T, QString>) {
                return quoted(value);
            } else if constexpr (std::is_same_v<T, QStringList>) {
                QStringList items;

                for (const QString& item : value) {
                    items.append(quoted(item));
                }

                return QLatin1Char('[') + items.join(QStringLiteral(", ")) + QLatin1Char(']');
            } else if constexpr (std::is_same_v<T, Rgba>) {
                return quoted(formatColor(value));
            } else if constexpr (std::is_same_v<T, Buttons>) {
                return formatButtons(value);
            } else {
                // Two rows of eight: the normal colors, then the bright ones.
                QString out = QStringLiteral("[\n");

                for (std::size_t row = 0; row < 2; ++row) {
                    out += QStringLiteral("    ");

                    for (std::size_t column = 0; column < 8; ++column) {
                        out += quoted(formatColor(value.at((row * 8) + column))) + QLatin1Char(',');
                        out += column < 7 ? QStringLiteral(" ") : QStringLiteral("\n");
                    }
                }

                return out + QLatin1Char(']');
            }
        },
        spec.field
    );
}

QString formatAssignment(const SettingSpec& spec, const Settings& settings)
{
    return spec.name() + QStringLiteral(" = ") + formatValue(spec, settings);
}

int editDistance(QStringView a, QStringView b)
{
    const auto rows = static_cast<std::size_t>(a.size()) + 1;
    const auto columns = static_cast<std::size_t>(b.size()) + 1;
    std::vector<int> d(rows * columns);

    const auto at = [columns, &d](std::size_t i, std::size_t j) -> int& {
        return d.at((i * columns) + j);
    };

    for (std::size_t i = 0; i < rows; ++i) {
        at(i, 0) = static_cast<int>(i);
    }

    for (std::size_t j = 0; j < columns; ++j) {
        at(0, j) = static_cast<int>(j);
    }

    for (std::size_t i = 1; i < rows; ++i) {
        for (std::size_t j = 1; j < columns; ++j) {
            const QChar ca = a.at(static_cast<qsizetype>(i - 1));
            const QChar cb = b.at(static_cast<qsizetype>(j - 1));
            const int cost = ca == cb ? 0 : 1;
            at(i, j) = std::min({at(i - 1, j) + 1, at(i, j - 1) + 1, at(i - 1, j - 1) + cost});

            // Swapped neighbors ("szie") count as one edit.
            if (i > 1 && j > 1 && ca == b.at(static_cast<qsizetype>(j - 2)) && a.at(static_cast<qsizetype>(i - 2)) == cb) {
                at(i, j) = std::min(at(i, j), at(i - 2, j - 2) + 1);
            }
        }
    }

    return at(rows - 1, columns - 1);
}

QString closestMatch(QStringView word, const QStringList& candidates)
{
    const QString target = normalized(word);

    if (target.isEmpty()) {
        return {};
    }

    // Short words tolerate fewer edits, or everything would match "a".
    int allowed = 3;

    if (target.size() <= 4) {
        allowed = 1;
    } else if (target.size() <= 8) {
        allowed = 2;
    }

    QString best;
    int bestScore = std::numeric_limits<int>::max();

    for (const QString& candidate : candidates) {
        const QString other = normalized(candidate);
        int score = editDistance(target, other);

        // A cut-off name ("scrollback" for "scrollback-lines") is a good guess too.
        if (target.size() >= 4 && other.startsWith(target)) {
            score = std::min(score, 1);
        }

        if (score < bestScore && score <= allowed && score < target.size()) {
            best = candidate;
            bestScore = score;
        }
    }

    return best;
}

const ReferenceEntry* Reference::entryAt(int line) const
{
    const auto found = std::ranges::find_if(entries, [line](const ReferenceEntry& entry) {
        return line >= entry.firstLine && line <= entry.lastLine;
    });

    return found != entries.end() ? &*found : nullptr;
}

Reference buildReference(const Settings* user, std::span<const SettingSpec* const> overridden)
{
    static const Settings defaults;
    QStringList lines;
    std::vector<ReferenceEntry> entries;

    lines.append(QStringLiteral("# Matute settings reference"));
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("Every setting with its default value, generated by Matute itself, so it always matches "
        "the version you run. Copy only the settings you want to change into your own "
        "config.toml; everything you leave out keeps its default, including defaults that "
        "improve in later versions.")
    );
    lines.append(QStringLiteral("#"));
    appendComment(lines, QStringLiteral("Strings and colors are quoted. Colors are \"#rrggbb\", or \"#rrggbbaa\" with transparency."));
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("Each setting is one line with its full name (group.name = value), so it can be copied on its own. "
        "In your file, keep these lines above the first [section] ([keybindings], [layouts.<name>]): below one, a line "
        "is read as part of that section.")
    );

    for (const SettingSpec& spec : kSpecs) {
        lines.append(QString());
        ReferenceEntry entry{.spec = &spec, .firstLine = static_cast<int>(lines.size())};
        appendComment(lines, spec.doc.toString());
        QString accepts = QStringLiteral("Accepts %1.").arg(describeType(spec));

        if (spec.apply != Apply::Live) {
            QString applies = describeApply(spec.apply);
            applies[0] = applies[0].toUpper();
            accepts += QLatin1Char(' ') + applies + QLatin1Char('.');
        }

        appendComment(lines, accepts);

        if (user != nullptr && std::ranges::find(overridden, &spec) != overridden.end()) {
            // A multi-line value (the palette) is shown as a note only.
            const QString mine = formatValue(spec, *user);
            appendComment(lines, mine.contains(QLatin1Char('\n')) ? QStringLiteral("You set this one.") : QStringLiteral("Yours: ") + mine);
        }

        lines.append(formatAssignment(spec, defaults).split(QLatin1Char('\n')));
        entry.lastLine = static_cast<int>(lines.size()) - 1;
        entries.push_back(entry);
    }

    // Keybindings: every action with its default keys.
    lines.append(QString());
    lines.append(QStringLiteral("[keybindings]"));
    lines.append(QString());
    appendComment(
        lines,
        QStringLiteral("Keyboard shortcuts. Each action takes a key (\"ctrl+shift+t\"), a list of keys "
        "([\"ctrl+shift+t\", \"f2\"]) or \"\" for none. Modifiers: ctrl, alt, shift, super. Keys: a to z, 0 to 9, "
        "f1 to f24, punctuation as itself (\"ctrl+=\", \"ctrl+shift+?\"), left, right, up, down, home, end, pageup, "
        "pagedown, insert, delete, backspace, tab, enter, escape, space. A bound key never reaches the terminal, so "
        "letters, digits and Enter need ctrl, alt or super. A modifier written twice with a space (\"ctrl ctrl\", "
        "\"shift shift\", \"alt alt\", \"super super\") is a double tap: the modifier pressed and released twice "
        "quickly, with no other key in between. \"middle\" and a direction (\"middle up\", \"middle down\", "
        "\"middle left\", \"middle right\", \"middle up-down\", \"middle down-up\", \"middle left-right\", "
        "\"middle right-left\") is a mouse gesture in the terminal: hold the middle button and move one way, or one "
        "way and back, then let go. A middle click that doesn't move still pastes; over a program that uses the "
        "mouse, hold Shift. A key can run one action only. Applies at once.")
    );

    for (const ActionSpec& action : actionSpecs()) {
        lines.append(QString());
        ReferenceEntry entry{.spec = nullptr, .action = action.action, .firstLine = static_cast<int>(lines.size())};
        appendComment(lines, action.doc.isEmpty() ? action.label + QLatin1Char('.') : action.label + QStringLiteral(". ") + action.doc);

        if (user != nullptr && user->keyBindings.contains(action.action)) {
            appendComment(lines, QStringLiteral("Yours: ") + formatKeysValue(user->keyBindings.at(action.action)));
        }

        lines.append(formatKeyBinding(action.action, defaultKeys(action.action)));
        entry.lastLine = static_cast<int>(lines.size()) - 1;
        entries.push_back(entry);
    }

    // Custom shortcuts have no defaults: a commented-out example.
    lines.append(QString());
    appendComment(
        lines,
        QStringLiteral("Your own shortcuts: keys that type a shell command into the focused pane (run, with enter = false "
        "to leave it at the prompt), open a new tab with one of your layouts (layout) or run several commands in order "
        "(combo: steps separated by =>, each an action's name, \"layout dev\", \"run make\", \"type nano \" or "
        "\"wait 500ms\"). keys takes a key or a list, "
        "like an action, and a key can run one thing only. \"Key Bindings…\" in the main menu edits these and the "
        "actions' keys without writing them by hand.")
    );
    lines.append(QStringLiteral("# custom = ["));
    lines.append(QStringLiteral("#     { keys = \"ctrl+alt+g\", run = \"git status\" },"));
    lines.append(QStringLiteral("#     { keys = \"ctrl+alt+e\", run = \"nano \", enter = false },"));
    lines.append(QStringLiteral("#     { keys = \"ctrl+alt+d\", layout = \"dev\" },"));
    lines.append(QStringLiteral("#     { keys = \"ctrl+alt+c\", combo = \"new-subtab => run claude\" },"));
    lines.append(QStringLiteral("# ]"));

    // Layouts have no defaults, so they are documented with a commented-out
    // example.
    lines.append(QString());
    lines.append(QStringLiteral("# [layouts.<name>]"));
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("Tab layouts. With at least one, the New Tab button offers them (Single Pane stays first, the "
        "last choice is preselected); Ctrl+Shift+T always opens a single pane. \"Layouts…\" in the main menu edits them "
        "without writing this by hand.")
    );
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("shape (required): \"|\" puts panes side by side, \"/\" stacks them, parentheses group, and \":N\" "
        "gives a pane or group N percent of its group (the rest share what is left). Pane names are letters, digits, "
        "\"_\" and \"-\"; \"_\" alone is an unnamed shell. Mixing \"|\" and \"/\" in one group needs parentheses.")
    );
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("Optional: name (the tab's name), color, icon and background (the tab's; values as in [tabs.colors], "
        "[tabs.symbols] and [tabs.backgrounds]), cwd (where panes start; default: the current tab's directory), "
        "focus (the pane with the cursor; default: the first), subtabs (a list of other layouts, opened as this "
        "tab's subtabs; the subtabs those name themselves are not opened), and per pane under [layouts.<name>.panes]: command "
        "(typed into its shell; a list types several, one after the other), cwd (relative paths are under the "
        "layout's cwd), exec (true runs the command in place of the shell, so the pane closes when it ends) and hold "
        "(with exec: true keeps the pane, with the command's last output and exit status, until Enter is pressed).")
    );
    lines.append(QStringLiteral("#"));
    lines.append(QStringLiteral("# [layouts.dev]"));
    lines.append(QStringLiteral("# shape = \"editor:60 / (shell | logs | tests | monitor)\""));
    lines.append(QStringLiteral("# cwd = \"~/code/app\""));
    lines.append(QStringLiteral("# icon = \"md-rocket\""));
    lines.append(QStringLiteral("# background = \"ink\""));
    lines.append(QStringLiteral("# focus = \"editor\""));
    lines.append(QStringLiteral("# subtabs = [\"notes\", \"servers\"]"));
    lines.append(QStringLiteral("#"));
    lines.append(QStringLiteral("# [layouts.dev.panes]"));
    lines.append(QStringLiteral("# editor = { command = \"nvim .\" }"));
    lines.append(QStringLiteral("# logs = { command = \"tail -f dev.log\", cwd = \"log\" }"));
    lines.append(QStringLiteral("# tests = { command = [\"source .venv/bin/activate\", \"make test\"] }"));
    lines.append(QStringLiteral("# monitor = { command = \"htop\", exec = true, hold = true }"));

    // Tab symbols have no defaults to list either (the built-in words are
    // in the README).
    lines.append(QString());
    lines.append(QStringLiteral("# [tabs.symbols]"));
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("What a tab's icon (tabs.icons) shows for a word of its name or directory, or for a whole name, "
        "before the built-in symbols. A value is a Nerd Font name from nerdfonts.com/cheat-sheet (\"nf-md-rocket\", "
        "\"md-rocket\" or just \"rocket\"), a code point (\"U+F135\"), a glyph pasted in, or a letter or digit. "
        "Quote names with spaces. Only glyphs of the bundled Symbols Nerd Font Mono can show. Applies at once.")
    );
    lines.append(QStringLiteral("#"));
    lines.append(QStringLiteral("# [tabs.symbols]"));
    lines.append(QStringLiteral("# jabo = \"md-rocket\""));
    lines.append(QStringLiteral("# hoff = \"U+F0E7\""));
    lines.append(QStringLiteral("# \"real enough records\" = \"md-album\""));
    lines.append(QString());
    lines.append(QStringLiteral("# [tabs.colors]"));
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("The color of a tab's icon for a word of its name or directory, or for a whole name, instead of the "
        "automatic one: red, orange, yellow, green, teal, blue, purple or pink. A color chosen for the tab itself "
        "(its menu, a layout's color) wins. Quote names with spaces. Applies at once.")
    );
    lines.append(QStringLiteral("#"));
    lines.append(QStringLiteral("# [tabs.colors]"));
    lines.append(QStringLiteral("# jabo = \"pink\""));
    lines.append(QStringLiteral("# \"real enough records\" = \"purple\""));
    lines.append(QString());
    lines.append(QStringLiteral("# [tabs.backgrounds]"));
    lines.append(QStringLiteral("#"));
    appendComment(
        lines,
        QStringLiteral("The animated background of a tab for a word of its name or directory, or for a whole name, instead "
        "of background.animation: any value background.animation takes, \"off\" and \"random\" included. A background "
        "chosen for the tab itself (its menu, a layout's background) wins, and a subtab without one of its own shows its "
        "parent's. Quote names with spaces. Applies at once.")
    );
    lines.append(QStringLiteral("#"));
    lines.append(QStringLiteral("# [tabs.backgrounds]"));
    lines.append(QStringLiteral("# matute = \"kaleido\""));
    lines.append(QStringLiteral("# logs = \"off\""));
    lines.append(QString());
    return Reference{.text = lines.join(QLatin1Char('\n')), .entries = std::move(entries)};
}

} // namespace matute::config
