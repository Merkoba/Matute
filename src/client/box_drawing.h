// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QColor>
#include <QRect>

class QPainter;

namespace matute::client {

// Draws box drawing (U+2500-U+257F) and block element (U+2580-U+259F)
// characters procedurally, filling the cell exactly, so lines and blocks
// join across cells and rows at any scale (font glyphs only cover the
// font's ascent and descent and leave gaps). cell is in device pixels; the
// painter targets a device with the given pixel ratio. lightWidth is the
// thin line thickness in device pixels. Returns false for other characters.
bool paintBoxCharacter(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, int lightWidth, const QColor& color);

} // namespace matute::client
