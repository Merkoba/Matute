// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/terminal_renderer.h"

#include "client/box_drawing.h"
#include "client/theme.h"

#include <QFontMetricsF>
#include <QGlyphRun>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>

#include <algorithm>
#include <cmath>
#include <utility>

namespace matute::client {

namespace {

QColor toColor(protocol::Rgb rgb)
{
    return {rgb.r, rgb.g, rgb.b};
}

// Device pixels for a logical length, never below 1.
int devicePixels(qreal logical, qreal dpr)
{
    return std::max(1, static_cast<int>(std::lround(logical * dpr)));
}

// Point sizes depend on the paint device's DPI (a QImage defaults to 72),
// so the terminal font is converted to a pixel size once, at screen DPI.
QFont withPixelSize(QFont font)
{
    if (font.pixelSize() > 0) {
        return font;
    }

    const QScreen* screen = QGuiApplication::primaryScreen();
    const qreal dpi = screen != nullptr ? screen->logicalDotsPerInch() : 96.0;
    font.setPixelSize(std::max(1, static_cast<int>(std::lround(font.pointSizeF() * dpi / 72.0))));
    return font;
}

bool isPlainAscii(const QString& text)
{
    return std::ranges::all_of(text, [](QChar c) {
        return c.unicode() >= 0x20 && c.unicode() < 0x7F;
    });
}

struct RunColors {
    QColor foreground;
    QColor background;
    bool paintBackground = false;
};

RunColors resolveColors(const protocol::Style& style, const protocol::ScreenColors& colors)
{
    RunColors out;
    out.foreground = toColor(style.fg.value_or(colors.foreground));
    out.background = toColor(style.bg.value_or(colors.background));
    out.paintBackground = style.bg.has_value();

    if (style.has(protocol::styleflag::kInverse)) {
        std::swap(out.foreground, out.background);
        out.paintBackground = true;
    }

    if (style.has(protocol::styleflag::kFaint)) {
        out.foreground.setAlphaF(static_cast<float>(theme::kFaintOpacity));
    }

    return out;
}

} // namespace

QSize CellMetrics::gridSize(QSize logicalSize) const
{
    const qreal width = (logicalSize.width() * dpr) - (2.0 * padding);
    const qreal height = (logicalSize.height() * dpr) - (2.0 * padding);
    const int cols = std::clamp(static_cast<int>(width / cellWidth), 1, protocol::kMaxGridCols);
    const int rows = std::clamp(static_cast<int>(height / cellHeight), 1, protocol::kMaxGridRows);
    return {cols, rows};
}

QRectF CellMetrics::cellRect(int x, int y, int width) const
{
    return {
        (padding + (x * cellWidth)) / dpr,
        (padding + (y * cellHeight)) / dpr,
        (width * cellWidth) / dpr,
        cellHeight / dpr,
    };
}

TerminalRenderer::TerminalRenderer(const QFont& font)
    : m_backgroundAlpha(theme::terminalBackgroundAlpha())
{
    const QFont base = withPixelSize(font);

    for (std::size_t i = 0; i < m_fonts.size(); ++i) {
        QFont variantFont = base;
        // font.bold / font.italic = false keep the regular face for those styles.
        variantFont.setBold((i & 1U) != 0 && theme::settings().fontBold);
        variantFont.setItalic((i & 2U) != 0 && theme::settings().fontItalic);
        m_fonts.at(i) = FontVariant{variantFont, QRawFont::fromFont(variantFont)};
    }

    setDevicePixelRatio(1.0);
}

bool TerminalRenderer::setDevicePixelRatio(qreal dpr)
{
    const QFontMetricsF metrics(m_fonts[0].font);
    CellMetrics next;
    next.dpr = dpr;

    // Round up to whole device pixels; the tiny epsilon keeps an exact
    // 8.0 from becoming 9 through floating-point noise.
    next.cellWidth = std::max(1, static_cast<int>(std::ceil((metrics.horizontalAdvance(QLatin1Char('M')) * dpr) - 1e-3)));
    // font.line-height stretches the row; the text stays centered in it.
    next.cellHeight = std::max(1, static_cast<int>(std::ceil((metrics.lineSpacing() * theme::settings().fontLineHeight * dpr) - 1e-3)));

    // Center the font's ascent + descent in the cell.
    const int ascent = static_cast<int>(std::lround(metrics.ascent() * dpr));
    const int glyphHeight = static_cast<int>(std::lround((metrics.ascent() + metrics.descent()) * dpr));
    next.baseline = ((next.cellHeight - glyphHeight) / 2) + ascent;
    next.padding = devicePixels(theme::settings().padding, dpr);
    next.lineWidth = devicePixels(std::max<qreal>(metrics.lineWidth(), 1.0), dpr);
    next.underline = std::min(next.cellHeight - next.lineWidth, next.baseline + devicePixels(metrics.underlinePos(), dpr));
    next.strikeout = next.baseline - static_cast<int>(std::lround(metrics.strikeOutPos() * dpr));

    const bool changed = next.dpr != m_metrics.dpr || next.cellWidth != m_metrics.cellWidth || next.cellHeight != m_metrics.cellHeight;
    m_metrics = next;
    return changed;
}

const TerminalRenderer::FontVariant& TerminalRenderer::variant(const protocol::Style& style) const
{
    const std::size_t index = (style.has(protocol::styleflag::kBold) ? 1U : 0U) | (style.has(protocol::styleflag::kItalic) ? 2U : 0U);
    return m_fonts.at(index);
}

QColor TerminalRenderer::defaultBackground(const protocol::ScreenColors& colors) const
{
    QColor color = toColor(colors.background);
    color.setAlphaF(static_cast<float>(m_backgroundAlpha));
    return color;
}

void TerminalRenderer::fillDefaultBackground(QPainter& painter, const QRectF& rect, const protocol::ScreenColors& colors) const
{
    // Source, not SourceOver: a translucent fill over the row's old pixels
    // would blend with them and get more opaque on every repaint.
    const QPainter::CompositionMode mode = painter.compositionMode();
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect, defaultBackground(colors));
    painter.setCompositionMode(mode);
}

void TerminalRenderer::paintPadding(QPainter& painter, QSize logicalSize, const protocol::ScreenColors& colors) const
{
    // The whole area: rows paint over the grid part afterwards.
    fillDefaultBackground(painter, QRectF(QPointF(0, 0), logicalSize), colors);
}

void TerminalRenderer::paintRow(QPainter& painter, int y, const Row* row, int cols, const protocol::ScreenColors& colors) const
{
    fillDefaultBackground(painter, m_metrics.cellRect(0, y, cols), colors);

    if (row == nullptr) {
        return;
    }

    // Rows are repainted one at a time, so nothing may leave this one: a
    // fallback font's taller glyph or a stack of combining marks would stay
    // behind in the rows next to it (and in the padding) after this row
    // changed.
    painter.save();
    painter.setClipRect(m_metrics.cellRect(0, y, cols));

    // Backgrounds first, so wide or overhanging glyphs aren't cut by the
    // next run's background.
    for (const StyledRun& styled : row->runs) {
        const RunColors runColors = resolveColors(styled.style, colors);

        if (runColors.paintBackground) {
            painter.fillRect(m_metrics.cellRect(styled.run.x, y, styled.run.columns()), runColors.background);
        }
    }

    for (const StyledRun& styled : row->runs) {
        const RunColors runColors = resolveColors(styled.style, colors);

        if (!styled.style.has(protocol::styleflag::kInvisible)) {
            paintText(painter, y, styled.run, variant(styled.style), runColors.foreground);
        }

        paintDecorations(painter, y, styled, runColors.foreground);
    }

    painter.restore();
}

namespace {

// The code point of a cell holding exactly one (a surrogate pair counts as
// one), else 0: clusters are never drawn as shapes.
char32_t soleCodepoint(QStringView cell)
{
    if (cell.size() == 1) {
        return cell[0].unicode();
    }

    if (cell.size() == 2 && cell[0].isHighSurrogate() && cell[1].isLowSurrogate()) {
        return QChar::surrogateToUcs4(cell[0], cell[1]);
    }

    return 0;
}

} // namespace

void TerminalRenderer::paintText(QPainter& painter, int y, const protocol::Run& run, const FontVariant& font, const QColor& color) const
{
    const qreal cell = m_metrics.cellWidth / m_metrics.dpr;
    const qreal baseline = (m_metrics.padding + (y * m_metrics.cellHeight) + m_metrics.baseline) / m_metrics.dpr;
    const qreal left = (m_metrics.padding + (run.x * m_metrics.cellWidth)) / m_metrics.dpr;
    painter.setPen(color);

    // Fast path: plain ASCII the primary font has, glyphs placed on the grid.
    if (run.width == 1 && run.clusters.empty() && isPlainAscii(run.text) && font.raw.isValid()) {
        const QList<quint32> glyphs = font.raw.glyphIndexesForString(run.text);

        const bool allPresent = std::ranges::none_of(glyphs, [](quint32 glyph) {
            return glyph == 0;
        });

        if (allPresent && glyphs.size() == run.text.size()) {
            QList<QPointF> positions;
            positions.reserve(glyphs.size());

            for (qsizetype i = 0; i < glyphs.size(); ++i) {
                positions.append(QPointF(static_cast<qreal>(i) * cell, 0));
            }

            QGlyphRun glyphRun;
            glyphRun.setRawFont(font.raw);
            glyphRun.setGlyphIndexes(glyphs);
            glyphRun.setPositions(positions);
            painter.drawGlyphRun(QPointF(left, baseline), glyphRun);
            return;
        }
    }

    // Everything else, one cell at a time (font fallback per cell). Box
    // drawing, block, braille, sextant and Powerline separator characters
    // are drawn as shapes laid out on the cell.
    painter.setFont(font.font);
    int column = run.x;

    for (const QStringView text : run.cells()) {
        const QRect device(
            m_metrics.padding + (column * m_metrics.cellWidth),
            m_metrics.padding + (y * m_metrics.cellHeight),
            m_metrics.cellWidth * run.width,
            m_metrics.cellHeight
        );

        const char32_t codepoint = soleCodepoint(text);
        const bool shape = codepoint != 0 && paintBoxCharacter(painter, codepoint, device, m_metrics.dpr, m_metrics.lineWidth, color);

        if (!shape && text != u" ") {
            painter.drawText(QPointF(device.x() / m_metrics.dpr, baseline), text.toString());
        }

        column += run.width;
    }
}

void TerminalRenderer::paintDecorations(QPainter& painter, int y, const StyledRun& styled, const QColor& foreground) const
{
    const protocol::Underline underline = styled.style.underline();
    const bool strike = styled.style.has(protocol::styleflag::kStrikethrough);
    const bool overline = styled.style.has(protocol::styleflag::kOverline);

    if (underline == protocol::Underline::None && !strike && !overline) {
        return;
    }

    const CellMetrics& m = m_metrics;
    const QRectF cells = m.cellRect(styled.run.x, y, styled.run.columns());
    const qreal line = m.lineWidth / m.dpr;
    const qreal top = cells.top();

    const auto bar = [&painter, &cells, line](qreal at, const QColor& color) {
        painter.fillRect(QRectF(cells.left(), at, cells.width(), line), color);
    };

    if (strike) {
        bar(top + (m.strikeout / m.dpr), foreground);
    }

    if (overline) {
        bar(top, foreground);
    }

    const QColor color = styled.style.underlineColor ? toColor(*styled.style.underlineColor) : foreground;
    const qreal under = top + (m.underline / m.dpr);

    switch (underline) {
    case protocol::Underline::None:
        break;
    case protocol::Underline::Single:
        bar(under, color);
        break;
    case protocol::Underline::Double:
        bar(under, color);
        bar(std::max(top, under - (2 * line)), color);
        break;
    case protocol::Underline::Curly: {
        // One wave per cell, as tall as three line widths.
        QPainterPath path;
        const qreal amplitude = line * 1.5;
        const qreal cell = m.cellWidth / m.dpr;
        const qreal middle = std::min(under, cells.bottom() - amplitude - line);
        path.moveTo(cells.left(), middle);

        for (int i = 0; i < styled.run.columns(); ++i) {
            const qreal x = cells.left() + (i * cell);
            path.cubicTo(x + (cell / 4), middle - amplitude, x + (cell / 4), middle - amplitude, x + (cell / 2), middle);
            path.cubicTo(x + (cell * 3 / 4), middle + amplitude, x + (cell * 3 / 4), middle + amplitude, x + cell, middle);
        }

        painter.save();
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color, line));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);
        painter.restore();
        break;
    }
    case protocol::Underline::Dotted:
    case protocol::Underline::Dashed: {
        // Dots one line wide; dashes about a third of a cell.
        const qreal step = underline == protocol::Underline::Dotted ? 2 * line : m.cellWidth / m.dpr / 2;
        const qreal length = underline == protocol::Underline::Dotted ? line : step * 0.6;

        const int steps = static_cast<int>(std::ceil(cells.width() / step));

        for (int i = 0; i < steps; ++i) {
            const qreal x = cells.left() + (i * step);
            painter.fillRect(QRectF(x, under, std::min(length, cells.right() - x), line), color);
        }

        break;
    }
    }
}

void TerminalRenderer::paintCursor(
    QPainter& painter,
    int y,
    const protocol::Cursor& cursor,
    const Row* row,
    bool focused,
    const protocol::ScreenColors& colors
) const
{
    // A program-set cursor color (OSC 12) wins over the theme's.
    const QColor color = colors.cursor ? toColor(*colors.cursor) : theme::color(theme::settings().cursor);

    const QRectF cell = m_metrics.cellRect(cursor.x, y, cursor.wide ? 2 : 1);
    const qreal line = std::max(m_metrics.lineWidth, 2) / m_metrics.dpr;
    protocol::CursorStyle style = cursor.style;

    // An unfocused block cursor is drawn hollow.
    if (!focused && style == protocol::CursorStyle::Block) {
        style = protocol::CursorStyle::BlockHollow;
    }

    switch (style) {
    case protocol::CursorStyle::Bar:
        painter.fillRect(QRectF(cell.left(), cell.top(), line, cell.height()), color);
        return;
    case protocol::CursorStyle::Underline:
        painter.fillRect(QRectF(cell.left(), cell.bottom() - line, cell.width(), line), color);
        return;
    case protocol::CursorStyle::BlockHollow: {
        const qreal thin = m_metrics.lineWidth / m_metrics.dpr;
        painter.save();
        painter.setPen(QPen(color, thin));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(cell.adjusted(thin / 2, thin / 2, -thin / 2, -thin / 2));
        painter.restore();
        return;
    }
    case protocol::CursorStyle::Block:
        break;
    }

    painter.fillRect(cell, color);

    if (row == nullptr) {
        return;
    }

    // Redraw the character under the block in the terminal background color.
    for (const StyledRun& styled : row->runs) {
        const int end = styled.run.x + styled.run.columns();

        if (std::cmp_less(cursor.x, styled.run.x) || std::cmp_greater_equal(cursor.x, end)) {
            continue;
        }

        const int index = (cursor.x - styled.run.x) / styled.run.width;
        const auto cells = styled.run.cells();
        protocol::Run single;
        single.x = static_cast<std::uint16_t>(styled.run.x + (index * styled.run.width));
        single.width = styled.run.width;
        single.appendCell(cells.at(static_cast<std::size_t>(index)));
        paintText(painter, y, single, variant(styled.style), toColor(colors.background));
        return;
    }
}

void TerminalRenderer::paintPreedit(QPainter& painter, const protocol::Cursor& cursor, const QString& text, const protocol::ScreenColors& colors) const
{
    const QFontMetricsF metrics(m_fonts[0].font);
    const qreal cell = m_metrics.cellWidth / m_metrics.dpr;
    const int cells = std::max(1, static_cast<int>(std::ceil((metrics.horizontalAdvance(text) / cell) - 1e-3)));
    const QRectF area = m_metrics.cellRect(cursor.x, cursor.y, cells);
    const qreal baseline = (m_metrics.padding + (cursor.y * m_metrics.cellHeight) + m_metrics.baseline) / m_metrics.dpr;
    painter.fillRect(area, toColor(colors.background));
    painter.setFont(m_fonts[0].font);
    painter.setPen(toColor(colors.foreground));
    painter.drawText(QPointF(area.left(), baseline), text);
    const qreal line = m_metrics.lineWidth / m_metrics.dpr;
    painter.fillRect(QRectF(area.left(), area.top() + (m_metrics.underline / m_metrics.dpr), area.width(), line), toColor(colors.foreground));
}

void TerminalRenderer::paintSelection(QPainter& painter, int y, int from, int to) const
{
    if (to < from) {
        return;
    }

    painter.fillRect(m_metrics.cellRect(from, y, to - from + 1), theme::color(theme::settings().selection));
}

QImage TerminalRenderer::renderScreen(const ScreenModel& model, QSize logicalSize, bool focused) const
{
    const qreal dpr = m_metrics.dpr;
    QImage image(QSize(static_cast<int>(std::lround(logicalSize.width() * dpr)), static_cast<int>(std::lround(logicalSize.height() * dpr))), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    QPainter painter(&image);
    paintPadding(painter, logicalSize, model.colors());
    const int top = static_cast<int>(model.viewTop());

    for (int y = 0; y < int{model.rows()}; ++y) {
        paintRow(painter, y, model.rowAt(static_cast<std::uint32_t>(top + y)), model.cols(), model.colors());
    }

    const protocol::Cursor& cursor = model.cursor();

    if (model.following() && cursor.visible && cursor.inViewport) {
        paintCursor(painter, cursor.y, cursor, model.rowAt(model.historyRows() + cursor.y), focused, model.colors());
    }

    for (int y = 0; y < int{model.rows()}; ++y) {
        if (const auto columns = model.selectedColumns(static_cast<std::uint32_t>(top + y))) {
            paintSelection(painter, y, columns->first, columns->second);
        }
    }

    return image;
}

} // namespace matute::client
