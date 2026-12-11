// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/screen_model.h"

#include <QColor>
#include <QFont>
#include <QImage>
#include <QRawFont>
#include <QRectF>
#include <QSize>

#include <array>

class QPainter;

namespace matute::client {

// Cell geometry in device pixels. Every cell and row starts on a whole device
// pixel, so there are no seams between cells at fractional scales.
struct CellMetrics {
    qreal dpr = 1;
    int cellWidth = 1;
    int cellHeight = 1;

    // Baseline offset from the top of a cell.
    int baseline = 0;

    // Inner padding around the grid.
    int padding = 0;

    // Underline/strikethrough thickness and positions (below the cell top).
    int lineWidth = 1;
    int underline = 0;
    int strikeout = 0;

    // Grid size that fits a widget of this logical size (at least 1x1).
    [[nodiscard]] QSize gridSize(QSize logicalSize) const;

    // Logical rectangle of cells [x, x + width) in row y.
    [[nodiscard]] QRectF cellRect(int x, int y, int width = 1) const;
};

// Paints terminal rows, the cursor and selections with QPainter. The painter
// must target a device with the renderer's device pixel ratio (a QImage with
// setDevicePixelRatio). ASCII text is placed glyph by glyph on the cell grid
// with QRawFont (no shaping, no drift); other text is drawn cell by cell so
// Qt's font fallback handles CJK, emoji and symbols.
class TerminalRenderer {
public:
    explicit TerminalRenderer(const QFont& font);

    // Recomputes the metrics for a device pixel ratio; true if they changed.
    bool setDevicePixelRatio(qreal dpr);

    [[nodiscard]] const CellMetrics& metrics() const { return m_metrics; }

    // Fills the padding frame around a grid of cols x rows cells. The default
    // background replaces what was there (it may be translucent, see
    // theme::terminalBackgroundAlpha), so repainting never stacks alpha.
    void paintPadding(QPainter& painter, QSize logicalSize, const protocol::ScreenColors& colors) const;

    // Paints screen row y: background, text and decorations. A null row is blank.
    void paintRow(QPainter& painter, int y, const Row* row, int cols, const protocol::ScreenColors& colors) const;

    // Paints the cursor at screen row y over an already painted row.
    void paintCursor(QPainter& painter, int y, const protocol::Cursor& cursor, const Row* row, bool focused, const protocol::ScreenColors& colors) const;

    // Draws IME preedit text at the cursor: on the terminal background,
    // underlined, covering as many cells as it needs.
    void paintPreedit(QPainter& painter, const protocol::Cursor& cursor, const QString& text, const protocol::ScreenColors& colors) const;

    // Highlights cells [from, to] (inclusive) of screen row y.
    void paintSelection(QPainter& painter, int y, int from, int to) const;

    // Renders a whole screen into a new image (screenshots and tests).
    [[nodiscard]] QImage renderScreen(const ScreenModel& model, QSize logicalSize, bool focused) const;

private:
    // Regular, bold, italic, bold italic.
    struct FontVariant {
        QFont font;
        QRawFont raw;
    };

    [[nodiscard]] const FontVariant& variant(const protocol::Style& style) const;

    // The default background at the alpha this renderer was built with.
    [[nodiscard]] QColor defaultBackground(const protocol::ScreenColors& colors) const;

    // Fills a rectangle with the default background, replacing its pixels.
    void fillDefaultBackground(QPainter& painter, const QRectF& rect, const protocol::ScreenColors& colors) const;

    // Draws one run's text in color.
    void paintText(QPainter& painter, int y, const protocol::Run& run, const FontVariant& font, const QColor& color) const;

    void paintDecorations(QPainter& painter, int y, const StyledRun& styled, const QColor& foreground) const;

    std::array<FontVariant, 4> m_fonts;
    CellMetrics m_metrics;

    // theme::terminalBackgroundAlpha() when the renderer was built.
    qreal m_backgroundAlpha = 1;
};

} // namespace matute::client
