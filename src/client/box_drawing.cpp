// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/box_drawing.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace matute::client {

namespace {

constexpr char32_t kBoxFirst = 0x2500;
constexpr char32_t kBlockFirst = 0x2580;
constexpr char32_t kBlockLast = 0x259F;
constexpr char32_t kBrailleFirst = 0x2800;
constexpr char32_t kBrailleLast = 0x28FF;
constexpr char32_t kSextantFirst = 0x1FB00;
constexpr char32_t kSextantLast = 0x1FB3B;
constexpr char32_t kPowerlineFirst = 0xE0B0;
constexpr char32_t kPowerlineLast = 0xE0BF;

enum class Weight : std::uint8_t {
    None = 0,
    Light = 1,
    Heavy = 2,
    Double = 3,
};

enum class Direction : std::uint8_t {
    Up = 0,
    Right = 1,
    Down = 2,
    Left = 3,
};

// Line weights of U+2500-U+257F, two bits per direction: up (bits 0-1),
// right (2-3), down (4-5), left (6-7); 0 none, 1 light, 2 heavy, 3 double.
// Generated from the Unicode character names. 0 marks the characters drawn
// as special shapes (dashes, arcs, diagonals).
constexpr std::array<std::uint8_t, 128> kBoxLines = {
    0x44, 0x88, 0x11, 0x22, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x14, 0x18, 0x24, 0x28,
    0x50, 0x90, 0x60, 0xA0, 0x05, 0x09, 0x06, 0x0A, 0x41, 0x81, 0x42, 0x82, 0x15, 0x19, 0x16, 0x25,
    0x26, 0x1A, 0x29, 0x2A, 0x51, 0x91, 0x52, 0x61, 0x62, 0x92, 0xA1, 0xA2, 0x54, 0x94, 0x58, 0x98,
    0x64, 0xA4, 0x68, 0xA8, 0x45, 0x85, 0x49, 0x89, 0x46, 0x86, 0x4A, 0x8A, 0x55, 0x95, 0x59, 0x99,
    0x56, 0x65, 0x66, 0x96, 0x5A, 0xA5, 0x69, 0x9A, 0xA9, 0xA6, 0x6A, 0xAA, 0x00, 0x00, 0x00, 0x00,
    0xCC, 0x33, 0x1C, 0x34, 0x3C, 0xD0, 0x70, 0xF0, 0x0D, 0x07, 0x0F, 0xC1, 0x43, 0xC3, 0x1D, 0x37,
    0x3F, 0xD1, 0x73, 0xF3, 0xDC, 0x74, 0xFC, 0xCD, 0x47, 0xCF, 0xDD, 0x77, 0xFF, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x40, 0x01, 0x04, 0x10, 0x80, 0x02, 0x08, 0x20, 0x48, 0x21, 0x84, 0x12,
};

Weight weightOf(std::uint8_t code, Direction direction)
{
    return static_cast<Weight>((static_cast<unsigned>(code) >> (2U * static_cast<unsigned>(direction))) & 3U);
}

// Fills a rectangle given in device pixels.
void fill(QPainter& painter, qreal dpr, int x, int y, int width, int height, const QColor& color)
{
    if (width > 0 && height > 0) {
        painter.fillRect(QRectF(x / dpr, y / dpr, width / dpr, height / dpr), color);
    }
}

class LinePainter {
public:
    LinePainter(QPainter& painter, const QRect& cell, qreal dpr, int light, const QColor& color)
        : m_painter(painter)
        , m_cell(cell)
        , m_dpr(dpr)
        , m_light(std::max(1, light))
        , m_color(color)
        , m_centerX(cell.x() + (cell.width() / 2))
        , m_centerY(cell.y() + (cell.height() / 2))
    {
    }

    // Lines from the cell center to the edges, per the weight table.
    void paintLines(std::uint8_t code)
    {
        for (const Direction direction : {Direction::Up, Direction::Right, Direction::Down, Direction::Left}) {
            const Weight weight = weightOf(code, direction);

            if (weight == Weight::None) {
                continue;
            }

            // A line reaches past the center far enough to cover the
            // thickest crossing line, so joints are closed.
            const bool vertical = direction == Direction::Up || direction == Direction::Down;
            const int across = std::max(halfWidth(weightOf(code, vertical ? Direction::Left : Direction::Up)), halfWidth(weightOf(code, vertical ? Direction::Right : Direction::Down)));
            const int reach = across > 0 ? across : halfWidth(weight);

            for (const int offset : offsets(weight)) {
                const int thickness = weight == Weight::Heavy ? 2 * m_light : m_light;
                segment(direction, offset, thickness, reach);
            }
        }
    }

    // Dashed horizontal or vertical line with `count` dashes.
    void paintDashes(bool horizontal, bool heavy, int count)
    {
        const int thickness = heavy ? 2 * m_light : m_light;
        const int length = horizontal ? m_cell.width() : m_cell.height();

        for (int i = 0; i < count; ++i) {
            const int start = (length * i) / count + (length / (4 * count));
            const int dash = std::max(1, length / (2 * count));

            if (horizontal) {
                fill(m_painter, m_dpr, m_cell.x() + start, m_centerY - (thickness / 2), dash, thickness, m_color);
            } else {
                fill(m_painter, m_dpr, m_centerX - (thickness / 2), m_cell.y() + start, thickness, dash, m_color);
            }
        }
    }

    // Rounded corner joining the two given edges.
    void paintArc(Direction vertical, Direction horizontal)
    {
        // The stroke's center, matching the straight lines' pixels.
        const int strokeLeft = m_centerX - (m_light / 2);
        const int strokeTop = m_centerY - (m_light / 2);
        const qreal x = (strokeLeft + (m_light / 2.0)) / m_dpr;
        const qreal y = (strokeTop + (m_light / 2.0)) / m_dpr;
        const qreal edgeY = (vertical == Direction::Up ? m_cell.top() : m_cell.y() + m_cell.height()) / m_dpr;
        const qreal edgeX = (horizontal == Direction::Left ? m_cell.left() : m_cell.x() + m_cell.width()) / m_dpr;
        QPainterPath path;
        path.moveTo(x, edgeY);
        path.quadTo(x, y, edgeX, y);
        stroke(path);
    }

    void paintDiagonals(bool rising, bool falling)
    {
        const QRectF cell(m_cell.x() / m_dpr, m_cell.y() / m_dpr, m_cell.width() / m_dpr, m_cell.height() / m_dpr);
        QPainterPath path;

        if (rising) {
            path.moveTo(cell.bottomLeft());
            path.lineTo(cell.topRight());
        }

        if (falling) {
            path.moveTo(cell.topLeft());
            path.lineTo(cell.bottomRight());
        }

        stroke(path);
    }

private:
    [[nodiscard]] int halfWidth(Weight weight) const
    {
        switch (weight) {
        case Weight::None:
            return 0;
        case Weight::Light:
            return (m_light + 1) / 2;
        case Weight::Heavy:
            return m_light;
        case Weight::Double:
            return ((3 * m_light) + 1) / 2;
        }

        return 0;
    }

    // Centers of the strokes of a line, relative to the cell center: one, or
    // two a gap apart for a double line.
    [[nodiscard]] std::vector<int> offsets(Weight weight) const
    {
        if (weight == Weight::Double) {
            return {-m_light, m_light};
        }

        return {0};
    }

    void segment(Direction direction, int offset, int thickness, int reach)
    {
        const int half = thickness / 2;
        const int right = m_cell.x() + m_cell.width();
        const int bottom = m_cell.y() + m_cell.height();

        switch (direction) {
        case Direction::Up:
            fill(m_painter, m_dpr, m_centerX + offset - half, m_cell.y(), thickness, m_centerY + reach - m_cell.y(), m_color);
            break;
        case Direction::Down:
            fill(m_painter, m_dpr, m_centerX + offset - half, m_centerY - reach, thickness, bottom - (m_centerY - reach), m_color);
            break;
        case Direction::Left:
            fill(m_painter, m_dpr, m_cell.x(), m_centerY + offset - half, m_centerX + reach - m_cell.x(), thickness, m_color);
            break;
        case Direction::Right:
            fill(m_painter, m_dpr, m_centerX - reach, m_centerY + offset - half, right - (m_centerX - reach), thickness, m_color);
            break;
        }
    }

    void stroke(const QPainterPath& path)
    {
        m_painter.save();
        m_painter.setRenderHint(QPainter::Antialiasing);
        m_painter.setPen(QPen(m_color, m_light / m_dpr, Qt::SolidLine, Qt::FlatCap));
        m_painter.setBrush(Qt::NoBrush);
        m_painter.drawPath(path);
        m_painter.restore();
    }

    QPainter& m_painter;
    QRect m_cell;
    qreal m_dpr;
    int m_light;
    QColor m_color;
    int m_centerX;
    int m_centerY;
};

// Blocks, halves, eighths, quadrants and shades.
void paintBlock(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, const QColor& color)
{
    const int x = cell.x();
    const int y = cell.y();
    const int width = cell.width();
    const int height = cell.height();

    // Fills the part of the cell between fractions of its width and height.
    const auto part = [&](int x0, int y0, int x1, int y1, int denominator, const QColor& partColor) {
        const int left = x + ((width * x0) / denominator);
        const int top = y + ((height * y0) / denominator);
        const int right = x + ((width * x1) / denominator);
        const int bottom = y + ((height * y1) / denominator);
        fill(painter, dpr, left, top, right - left, bottom - top, partColor);
    };

    // Quadrants: upper left 1, upper right 2, lower left 4, lower right 8.
    const auto quadrants = [&](unsigned mask) {
        if ((mask & 1U) != 0) {
            part(0, 0, 1, 1, 2, color);
        }

        if ((mask & 2U) != 0) {
            part(1, 0, 2, 1, 2, color);
        }

        if ((mask & 4U) != 0) {
            part(0, 1, 1, 2, 2, color);
        }

        if ((mask & 8U) != 0) {
            part(1, 1, 2, 2, 2, color);
        }
    };

    constexpr std::array<unsigned, 10> kQuadrants = {4, 8, 1, 1 | 4 | 8, 1 | 8, 1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4, 2 | 4 | 8};

    if (codepoint == 0x2580) {
        part(0, 0, 2, 1, 2, color);
    } else if (codepoint >= 0x2581 && codepoint <= 0x2588) {
        // Lower n eighths (U+2588 is the full block).
        const int eighths = static_cast<int>(codepoint - 0x2580);
        part(0, 8 - eighths, 8, 8, 8, color);
    } else if (codepoint >= 0x2589 && codepoint <= 0x258F) {
        // Left n eighths, from seven down to one.
        const int eighths = static_cast<int>(0x2590 - codepoint);
        part(0, 0, eighths, 8, 8, color);
    } else if (codepoint == 0x2590) {
        part(1, 0, 2, 2, 2, color);
    } else if (codepoint >= 0x2591 && codepoint <= 0x2593) {
        QColor shade = color;
        shade.setAlphaF(color.alphaF() * static_cast<float>(codepoint - 0x2590) / 4.0F);
        part(0, 0, 1, 1, 1, shade);
    } else if (codepoint == 0x2594) {
        part(0, 0, 8, 1, 8, color);
    } else if (codepoint == 0x2595) {
        part(7, 0, 8, 8, 8, color);
    } else {
        quadrants(kQuadrants.at(codepoint - 0x2596));
    }
}

// Braille patterns (U+2800-U+28FF): square dots on a 2 x 4 grid whose
// pitch divides the cell, so dots keep the same spacing across cells and
// rows (graphs drawn with them, as in btop, stay even). The low eight bits
// of the code point are the dots: 1-3 down the left column, 4-6 down the
// right, then 7 and 8 in the bottom row.
void paintBraille(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, const QColor& color)
{
    // Bit index of the dot at [row][column].
    constexpr std::array<std::array<unsigned, 2>, 4> kDotBits = {{{0, 3}, {1, 4}, {2, 5}, {6, 7}}};
    const unsigned dots = static_cast<unsigned>(codepoint - kBrailleFirst);

    // Dots take three fifths of the tighter pitch, leaving a visible gap.
    const int pitch = std::min(cell.width() / 2, cell.height() / 4);
    const int size = std::max(1, ((pitch * 3) + 2) / 5);

    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 2; ++column) {
            if ((dots & (1U << kDotBits.at(static_cast<std::size_t>(row)).at(static_cast<std::size_t>(column)))) == 0) {
                continue;
            }

            // Each dot is centered in its eighth of the cell.
            const int left = cell.x() + ((cell.width() * column) / 2);
            const int right = cell.x() + ((cell.width() * (column + 1)) / 2);
            const int top = cell.y() + ((cell.height() * row) / 4);
            const int bottom = cell.y() + ((cell.height() * (row + 1)) / 4);
            fill(painter, dpr, left + ((right - left - size) / 2), top + ((bottom - top - size) / 2), size, size, color);
        }
    }
}

// Sextants (U+1FB00-U+1FB3B, Symbols for Legacy Computing): the cell split
// into 2 x 3 blocks, numbered left to right, top to bottom; block n is bit
// n - 1 of the pattern. The code points run through patterns 1 to 62 but
// skip 21 and 42, which are the left and right half blocks (U+258C, U+2590).
void paintSextant(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, const QColor& color)
{
    unsigned pattern = static_cast<unsigned>(codepoint - kSextantFirst) + 1;

    if (pattern >= 21) {
        ++pattern;
    }

    if (pattern >= 42) {
        ++pattern;
    }

    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 2; ++column) {
            if ((pattern & (1U << static_cast<unsigned>((row * 2) + column))) == 0) {
                continue;
            }

            const int left = cell.x() + ((cell.width() * column) / 2);
            const int right = cell.x() + ((cell.width() * (column + 1)) / 2);
            const int top = cell.y() + ((cell.height() * row) / 3);
            const int bottom = cell.y() + ((cell.height() * (row + 1)) / 3);
            fill(painter, dpr, left, top, right - left, bottom - top, color);
        }
    }
}

// Powerline separators (U+E0B0-U+E0BF, Private Use Area code points as
// Powerline and Nerd Fonts assign them): solid and outlined arrows, half
// circles, corner triangles and diagonals. Their flat sides lie exactly on
// the cell edges, so a segment's background runs into its separator with no
// gap; only the slanted and curved sides are antialiased.
void paintPowerline(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, int lightWidth, const QColor& color)
{
    const QRectF rect(cell.x() / dpr, cell.y() / dpr, cell.width() / dpr, cell.height() / dpr);
    const QPointF middleLeft(rect.left(), rect.center().y());
    const QPointF middleRight(rect.right(), rect.center().y());

    // Ellipses centered on the left and right cell edges: half of each is a
    // half circle bulging into the cell.
    const QRectF aroundLeft(rect.left() - rect.width(), rect.top(), 2 * rect.width(), rect.height());
    const QRectF aroundRight(rect.left(), rect.top(), 2 * rect.width(), rect.height());

    QPainterPath path;
    bool filled = true;

    const auto triangle = [&path](const QPointF& a, const QPointF& b, const QPointF& c) {
        path.addPolygon(QPolygonF{a, b, c});
        path.closeSubpath();
    };

    switch (codepoint) {
    case 0xE0B0:
        triangle(rect.topLeft(), middleRight, rect.bottomLeft());
        break;
    case 0xE0B1:
        path.addPolygon(QPolygonF{rect.topLeft(), middleRight, rect.bottomLeft()});
        filled = false;
        break;
    case 0xE0B2:
        triangle(rect.topRight(), middleLeft, rect.bottomRight());
        break;
    case 0xE0B3:
        path.addPolygon(QPolygonF{rect.topRight(), middleLeft, rect.bottomRight()});
        filled = false;
        break;
    case 0xE0B4:
    case 0xE0B5:
        // From the top, clockwise through the right edge's middle.
        path.moveTo(rect.topLeft());
        path.arcTo(aroundLeft, 90, -180);
        filled = codepoint == 0xE0B4;
        break;
    case 0xE0B6:
    case 0xE0B7:
        // From the top, counter-clockwise through the left edge's middle.
        path.moveTo(rect.topRight());
        path.arcTo(aroundRight, 90, 180);
        filled = codepoint == 0xE0B6;
        break;
    case 0xE0B8:
        triangle(rect.topLeft(), rect.bottomRight(), rect.bottomLeft());
        break;
    case 0xE0BA:
        triangle(rect.topRight(), rect.bottomRight(), rect.bottomLeft());
        break;
    case 0xE0BC:
        triangle(rect.topLeft(), rect.topRight(), rect.bottomLeft());
        break;
    case 0xE0BE:
        triangle(rect.topLeft(), rect.topRight(), rect.bottomRight());
        break;
    case 0xE0B9:
    case 0xE0BF:
        path.moveTo(rect.topLeft());
        path.lineTo(rect.bottomRight());
        filled = false;
        break;
    default:
        // U+E0BB and U+E0BD.
        path.moveTo(rect.bottomLeft());
        path.lineTo(rect.topRight());
        filled = false;
        break;
    }

    // Outlines are centered on the cell edges; the clip keeps their outer
    // half out of the neighboring cells.
    painter.save();
    painter.setClipRect(rect, Qt::IntersectClip);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(filled ? QPen(Qt::NoPen) : QPen(color, std::max(1, lightWidth) / dpr, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    painter.setBrush(filled ? QBrush(color) : QBrush(Qt::NoBrush));
    painter.drawPath(path);
    painter.restore();
}

} // namespace

bool paintBoxCharacter(QPainter& painter, char32_t codepoint, const QRect& cell, qreal dpr, int lightWidth, const QColor& color)
{
    if (codepoint >= kPowerlineFirst && codepoint <= kPowerlineLast) {
        paintPowerline(painter, codepoint, cell, dpr, lightWidth, color);
        return true;
    }

    if (codepoint >= kBrailleFirst && codepoint <= kBrailleLast) {
        paintBraille(painter, codepoint, cell, dpr, color);
        return true;
    }

    if (codepoint >= kSextantFirst && codepoint <= kSextantLast) {
        paintSextant(painter, codepoint, cell, dpr, color);
        return true;
    }

    if (codepoint < kBoxFirst || codepoint > kBlockLast) {
        return false;
    }

    if (codepoint >= kBlockFirst) {
        paintBlock(painter, codepoint, cell, dpr, color);
        return true;
    }

    LinePainter lines(painter, cell, dpr, lightWidth, color);

    switch (codepoint) {
    case 0x2504:
    case 0x2505:
    case 0x2508:
    case 0x2509:
        lines.paintDashes(true, (codepoint & 1U) != 0, codepoint < 0x2508 ? 3 : 4);
        return true;
    case 0x2506:
    case 0x2507:
    case 0x250A:
    case 0x250B:
        lines.paintDashes(false, (codepoint & 1U) != 0, codepoint < 0x2508 ? 3 : 4);
        return true;
    case 0x254C:
    case 0x254D:
        lines.paintDashes(true, codepoint == 0x254D, 2);
        return true;
    case 0x254E:
    case 0x254F:
        lines.paintDashes(false, codepoint == 0x254F, 2);
        return true;
    case 0x256D:
        lines.paintArc(Direction::Down, Direction::Right);
        return true;
    case 0x256E:
        lines.paintArc(Direction::Down, Direction::Left);
        return true;
    case 0x256F:
        lines.paintArc(Direction::Up, Direction::Left);
        return true;
    case 0x2570:
        lines.paintArc(Direction::Up, Direction::Right);
        return true;
    case 0x2571:
        lines.paintDiagonals(true, false);
        return true;
    case 0x2572:
        lines.paintDiagonals(false, true);
        return true;
    case 0x2573:
        lines.paintDiagonals(true, true);
        return true;
    default:
        lines.paintLines(kBoxLines.at(codepoint - kBoxFirst));
        return true;
    }
}

} // namespace matute::client
