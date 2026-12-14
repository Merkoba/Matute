// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/settings.h"

#include <QLatin1StringView>
#include <QStringView>

#include <array>
#include <cstddef>
#include <span>

namespace matute::config {

// Built-in terminal color schemes for colors.theme. A theme gives the
// terminal's foreground, background, cursor, selection and 16-color palette;
// any of those the user sets in [colors] wins over the theme's. The UI
// chrome (sidebar, menus, cards) keeps its own dark colors.
struct ColorTheme {
    QLatin1StringView name;

    // Shown in the GUI's picker ("Catppuccin Mocha").
    QLatin1StringView title;

    // The picker's submenu the theme is in ("Soft Dark"); empty for the
    // default theme, which sits at the top level. Themes of a group are
    // consecutive.
    QLatin1StringView group;

    Rgba foreground = 0;
    Rgba background = 0;
    Rgba cursor = 0;

    // Drawn over the text, so it should be translucent (#rrggbbaa).
    Rgba selection = 0;

    std::array<Rgba, 16> palette{};
};

// How many themes color_themes.cpp has (checked there).
inline constexpr std::size_t kColorThemeCount = 64;

// The colors.theme values, in colorThemes() order. "matute", the first, is
// the default (the Settings color defaults).
extern const std::array<QLatin1StringView, kColorThemeCount> kColorThemeNames;

// Every built-in theme, group by group in menu order.
std::span<const ColorTheme> colorThemes();

// The theme called name, or null.
const ColorTheme* findColorTheme(QStringView name);

// Sets the theme's colors in settings, except the [colors] keys listed in
// keep (the ones the user's file sets itself).
void applyColorTheme(const ColorTheme& theme, Settings& settings, std::span<const QLatin1StringView> keep = {});

} // namespace matute::config
