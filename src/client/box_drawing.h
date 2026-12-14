// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QColor>
#include <QRect>

class QPainter;

namespace matute::client {

// Draws box drawing (U+2500-U+257F), block element (U+2580-U+259F), braille
// (U+2800-U+28FF), sextant (U+1FB00-U+1FB3B) and Powerline separator
// (U+E0B0-U+E0BF) characters procedurally, laid out on the cell exactly, so
// lines, blocks, dot graphs and prompt segments join across cells and rows
// at any scale (font glyphs only cover the font's ascent and descent and
// leave gaps). cell is in device pixels; the
// painter targets a device with the given pixel ratio. lightWidth is the
// thin line thickness in device pixels. Returns false for other characters.
bool paintBoxCharacter(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, int lightWidth, const QColor& color);

} // namespace matute::client
