// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QString>

#include <map>
#include <optional>

namespace matute::client {

// The small icon in front of a tab's name in the sidebar (tabs.icons): a
// glyph on a tint of the tab's color.
struct TabBadge {
    // A Symbols Nerd Font character (symbol) or an uppercase letter or digit
    // in the UI font.
    QString text;
    bool symbol = false;

    // One of protocol::kTabColors: the tab's own color, else the key's from
    // [tabs.colors], else one picked from the key (the same key always gets
    // the same color).
    QString color;
};

// What a tab's badge is derived from: its custom name, or for an automatic
// name the last segment of `cwd` (the focused pane's directory; "~" for the
// home directory, "/" for the root), or the tab's name while no directory is
// known.
QString tabBadgeKey(const protocol::TabLayout& tab, const QString& cwd);

// The badge of a tab. Its symbol, first found:
//   - the tab's own icon (TabLayout::icon: a layout's icon, or Icon… in
//     the tab's menu), whatever its name or program;
//   - for an automatic name, the symbol of `program` (the focused pane's
//     running program, empty at the prompt), so "ssh" or "nvim" shows
//     while it runs;
//   - the symbol of the key (tabBadgeKey): `symbols` ([tabs.symbols], by
//     the whole key, then by any of its words), home or root, then the
//     built-in words (config/tab_symbols.h);
//   - else the key's first letter or digit.
// A glyph the bundled font can't draw is skipped, so a dropped icon falls
// back to the next choice instead of a blank box. The color comes from the
// key only (not the program), so a tab keeps it while programs come and go:
// the tab's own color, else `colors` ([tabs.colors], by the whole key, then
// by any of its words), else automaticTabColor.
TabBadge tabBadge(
    const protocol::TabLayout& tab,
    const QString& cwd,
    const QString& program = {},
    const std::map<QString, QString>& symbols = {},
    const std::map<QString, QString>& colors = {}
);

// How an icon text (a [tabs.symbols] value, a tab's own icon) shows: a
// letter or digit as the uppercase letter, else the glyph if the bundled
// symbols font can draw it. Nullopt for anything else.
std::optional<TabBadge> iconBadge(const QString& text);

// The animated background a tab asks for instead of background.animation
// (one of config::kBackgroundAnimations), empty for none: the tab's own
// (TabLayout::background: a layout's, or Background in the tab's menu),
// else the key's (tabBadgeKey) from `backgrounds` ([tabs.backgrounds], by
// the whole key, then by any of its words), like the badge's color. A
// subtab's parent is the caller's business.
QString tabBackground(const protocol::TabLayout& tab, const QString& cwd, const std::map<QString, QString>& backgrounds);

// The automatic color of a key, stable across runs (case-insensitive).
QString automaticTabColor(const QString& key);

} // namespace matute::client
