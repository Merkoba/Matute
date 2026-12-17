// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QString>

#include <map>

namespace matute::client {

// The small icon in front of a tab's name in the sidebar (tabs.icons): a
// glyph on a tint of the tab's color.
struct TabBadge {
    // A Symbols Nerd Font character (symbol) or an uppercase letter or digit
    // in the UI font.
    QString text;
    bool symbol = false;

    // One of protocol::kTabColors: the tab's own color, else one picked from
    // the key (the same key always gets the same color).
    QString color;
};

// What a tab's badge is derived from: its custom name, or for an automatic
// name the last segment of `cwd` (the focused pane's directory; "~" for the
// home directory, "/" for the root), or the tab's name while no directory is
// known.
QString tabBadgeKey(const protocol::TabLayout& tab, const QString& cwd);

// The badge of a tab. Its symbol, first found:
//   - for an automatic name, the symbol of `program` (the focused pane's
//     running program, empty at the prompt), so "ssh" or "nvim" shows
//     while it runs;
//   - the symbol of the key (tabBadgeKey): `symbols` ([tabs.symbols], by
//     the whole key, then by any of its words), home or root, then the
//     built-in words (config/tab_symbols.h);
//   - else the key's first letter or digit.
// A glyph the bundled font can't draw is skipped, so a dropped icon falls
// back to the next choice instead of a blank box. The color comes from the
// key only (not the program), so a tab keeps it while programs come and go;
// the tab's own color wins.
TabBadge tabBadge(const protocol::TabLayout& tab, const QString& cwd, const QString& program = {}, const std::map<QString, QString>& symbols = {});

// The automatic color of a key, stable across runs (case-insensitive).
QString automaticTabColor(const QString& key);

} // namespace matute::client
