// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/screen.h"

#include "protocol/params.h"

#include <QJsonArray>
#include <QJsonValue>

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>

namespace matute::protocol {

namespace {

constexpr std::int64_t kMaxU32 = std::numeric_limits<std::uint32_t>::max();

// Longest grapheme cluster accepted in one cell (UTF-16 code units).
constexpr qsizetype kMaxClusterLength = 64;

// A style table never needs more entries than this.
constexpr qsizetype kMaxStyles = 65536;

// Mouse coordinates may be outside the grid while dragging, but not absurdly so.
constexpr double kMaxMouseCoordinate = 1e7;

// Maps between an enum and its wire names; the table order is irrelevant.
template <typename Enum>
struct NamedValue {
    Enum value;
    QLatin1StringView name;
};

template <typename Enum, std::size_t N>
QString nameOf(const std::array<NamedValue<Enum>, N>& table, Enum value)
{
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.name.toString();
        }
    }

    return table.front().name.toString();
}

template <typename Enum, std::size_t N>
std::expected<Enum, QString> valueOf(const std::array<NamedValue<Enum>, N>& table, const QJsonObject& json, QLatin1StringView key)
{
    const QJsonValue value = json.value(key);

    if (!value.isString()) {
        return std::unexpected(QStringLiteral("'%1' must be a string").arg(key.toString()));
    }

    const QString text = value.toString();

    for (const auto& entry : table) {
        if (text == entry.name) {
            return entry.value;
        }
    }

    return std::unexpected(QStringLiteral("unknown '%1' value").arg(key.toString()));
}

constexpr std::array kCursorStyles = {
    NamedValue<CursorStyle>{CursorStyle::Block, QLatin1StringView("block")},
    NamedValue<CursorStyle>{CursorStyle::BlockHollow, QLatin1StringView("block_hollow")},
    NamedValue<CursorStyle>{CursorStyle::Bar, QLatin1StringView("bar")},
    NamedValue<CursorStyle>{CursorStyle::Underline, QLatin1StringView("underline")},
};

constexpr std::array kMouseMotions = {
    NamedValue<MouseMotion>{MouseMotion::None, QLatin1StringView("none")},
    NamedValue<MouseMotion>{MouseMotion::Drag, QLatin1StringView("drag")},
    NamedValue<MouseMotion>{MouseMotion::Any, QLatin1StringView("any")},
};

constexpr std::array kKeyActions = {
    NamedValue<KeyAction>{KeyAction::Press, QLatin1StringView("press")},
    NamedValue<KeyAction>{KeyAction::Repeat, QLatin1StringView("repeat")},
    NamedValue<KeyAction>{KeyAction::Release, QLatin1StringView("release")},
};

constexpr std::array kMouseActions = {
    NamedValue<MouseAction>{MouseAction::Press, QLatin1StringView("press")},
    NamedValue<MouseAction>{MouseAction::Release, QLatin1StringView("release")},
    NamedValue<MouseAction>{MouseAction::Motion, QLatin1StringView("motion")},
};

constexpr std::array kMouseButtons = {
    NamedValue<MouseButton>{MouseButton::None, QLatin1StringView("none")},
    NamedValue<MouseButton>{MouseButton::Left, QLatin1StringView("left")},
    NamedValue<MouseButton>{MouseButton::Middle, QLatin1StringView("middle")},
    NamedValue<MouseButton>{MouseButton::Right, QLatin1StringView("right")},
    NamedValue<MouseButton>{MouseButton::WheelUp, QLatin1StringView("wheel_up")},
    NamedValue<MouseButton>{MouseButton::WheelDown, QLatin1StringView("wheel_down")},
    NamedValue<MouseButton>{MouseButton::WheelLeft, QLatin1StringView("wheel_left")},
    NamedValue<MouseButton>{MouseButton::WheelRight, QLatin1StringView("wheel_right")},
};

// The error of the first failed result; call only when at least one failed.
template <typename... Results>
QString firstError(const Results&... results)
{
    QString error;

    const auto take = [&error](const auto& result) {
        if (error.isEmpty() && !result) {
            error = result.error();
        }
    };

    (take(results), ...);
    return error;
}

QJsonValue optionalColor(const std::optional<Rgb>& color)
{
    return color ? QJsonValue(rgbName(*color)) : QJsonValue(QJsonValue::Null);
}

// A missing or null key means "no color"; anything else must be "#rrggbb".
std::expected<std::optional<Rgb>, QString> readOptionalColor(const QJsonObject& json, QLatin1StringView key)
{
    const QJsonValue value = json.value(key);

    if (value.isUndefined() || value.isNull()) {
        return std::nullopt;
    }

    const auto color = value.isString() ? parseRgb(value.toString()) : std::nullopt;

    if (!color) {
        return std::unexpected(QStringLiteral("'%1' must be a #rrggbb color").arg(key.toString()));
    }

    return color;
}

std::expected<Rgb, QString> readColor(const QJsonObject& json, QLatin1StringView key)
{
    auto color = readOptionalColor(json, key);

    if (!color) {
        return std::unexpected(color.error());
    }

    if (!*color) {
        return std::unexpected(QStringLiteral("missing '%1'").arg(key.toString()));
    }

    return **color;
}

// Number of codepoints in text; a lone surrogate counts as one.
qsizetype codepointCount(QStringView text)
{
    qsizetype count = 0;

    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i].isHighSurrogate() && i + 1 < text.size() && text[i + 1].isLowSurrogate()) {
            ++i;
        }

        ++count;
    }

    return count;
}

// UTF-16 length of the codepoint starting at index.
qsizetype codepointLength(QStringView text, qsizetype index)
{
    const bool pair = text[index].isHighSurrogate() && index + 1 < text.size() && text[index + 1].isLowSurrogate();
    return pair ? 2 : 1;
}

// Removes C0 controls and DEL, which must never come from the client as text.
QString withoutControls(QString text)
{
    text.removeIf([](QChar c) {
        return c.unicode() < 0x20 || c.unicode() == 0x7F;
    });

    return text;
}

QJsonObject styleToJson(const Style& style)
{
    // Default fields are omitted: most styles only set one or two.
    QJsonObject json;

    if (style.fg) {
        json.insert(QStringLiteral("fg"), rgbName(*style.fg));
    }

    if (style.bg) {
        json.insert(QStringLiteral("bg"), rgbName(*style.bg));
    }

    if (style.underlineColor) {
        json.insert(QStringLiteral("ul"), rgbName(*style.underlineColor));
    }

    if (style.flags != 0) {
        json.insert(QStringLiteral("flags"), style.flags);
    }

    return json;
}

std::expected<Style, QString> styleFromJson(const QJsonValue& value)
{
    if (!value.isObject()) {
        return std::unexpected(QStringLiteral("style must be an object"));
    }

    const QJsonObject json = value.toObject();
    auto fg = readOptionalColor(json, QLatin1StringView("fg"));
    auto bg = readOptionalColor(json, QLatin1StringView("bg"));
    auto ul = readOptionalColor(json, QLatin1StringView("ul"));
    auto flags = optionalInt(json, QLatin1StringView("flags"), 0, styleflag::kAllFlags);

    if (!fg || !bg || !ul) {
        return std::unexpected(firstError(fg, bg, ul));
    }

    if (!flags) {
        return std::unexpected(flags.error());
    }

    return Style{*fg, *bg, *ul, static_cast<std::uint16_t>(flags->value_or(0))};
}

QJsonArray stylesToJson(const std::vector<Style>& styles)
{
    QJsonArray array;

    for (const Style& style : styles) {
        array.append(styleToJson(style));
    }

    return array;
}

std::expected<std::vector<Style>, QString> stylesFromJson(const QJsonValue& value)
{
    if (!value.isArray()) {
        return std::unexpected(QStringLiteral("'styles' must be an array"));
    }

    const QJsonArray array = value.toArray();

    if (array.size() > kMaxStyles) {
        return std::unexpected(QStringLiteral("too many styles"));
    }

    std::vector<Style> styles;
    styles.reserve(static_cast<std::size_t>(array.size()));

    for (const auto& entry : array) {
        auto style = styleFromJson(entry);

        if (!style) {
            return std::unexpected(style.error());
        }

        styles.push_back(*style);
    }

    return styles;
}

QJsonObject runToJson(const Run& run)
{
    QJsonObject json{
        {QStringLiteral("x"), run.x},
        {QStringLiteral("s"), run.style},
    };

    if (run.width != 1) {
        json.insert(QStringLiteral("w"), run.width);
    }

    if (run.clusters.empty()) {
        json.insert(QStringLiteral("t"), run.text);
    } else {
        QJsonArray cells;

        for (const QStringView cell : run.cells()) {
            cells.append(cell.toString());
        }

        json.insert(QStringLiteral("g"), cells);
    }

    return json;
}

// Decodes one run and checks it fits the grid and the style table.
std::expected<Run, QString> runFromJson(const QJsonValue& value, int cols, std::size_t styleCount)
{
    if (!value.isObject()) {
        return std::unexpected(QStringLiteral("run must be an object"));
    }

    const QJsonObject json = value.toObject();
    auto x = requireInt(json, QLatin1StringView("x"), 0, cols - 1);
    auto style = requireInt(json, QLatin1StringView("s"), 0, static_cast<std::int64_t>(styleCount) - 1);
    auto width = optionalInt(json, QLatin1StringView("w"), 1, 2);

    if (!x || !style || !width) {
        return std::unexpected(firstError(x, style, width));
    }

    Run run;
    run.x = static_cast<std::uint16_t>(*x);
    run.style = static_cast<std::uint16_t>(*style);
    run.width = static_cast<std::uint8_t>(width->value_or(1));
    const QJsonValue text = json.value(QLatin1String("t"));
    const QJsonValue graphemes = json.value(QLatin1String("g"));

    if (text.isString()) {
        run.text = text.toString();
        const qsizetype count = codepointCount(run.text);

        if (count == 0 || count > cols) {
            return std::unexpected(QStringLiteral("run text has a bad length"));
        }

        run.count = static_cast<std::uint16_t>(count);
    } else if (graphemes.isArray()) {
        const QJsonArray cells = graphemes.toArray();

        if (cells.isEmpty() || cells.size() > cols) {
            return std::unexpected(QStringLiteral("run has a bad cell count"));
        }

        for (const auto& cell : cells) {
            const QString cellText = cell.toString();

            if (!cell.isString() || cellText.isEmpty() || cellText.size() > kMaxClusterLength) {
                return std::unexpected(QStringLiteral("bad grapheme cell"));
            }

            run.text.append(cellText);
            run.clusters.push_back(static_cast<std::uint16_t>(cellText.size()));
        }

        run.count = static_cast<std::uint16_t>(cells.size());
    } else {
        return std::unexpected(QStringLiteral("run needs 't' or 'g'"));
    }

    if (run.x + run.columns() > cols) {
        return std::unexpected(QStringLiteral("run extends past the last column"));
    }

    return run;
}

QJsonObject lineToJson(const Line& line)
{
    QJsonArray runs;

    for (const Run& run : line.runs) {
        runs.append(runToJson(run));
    }

    QJsonObject json{
        {QStringLiteral("y"), static_cast<qint64>(line.y)},
        {QStringLiteral("runs"), runs},
    };

    if (line.wrapped) {
        json.insert(QStringLiteral("wrapped"), true);
    }

    return json;
}

// Decodes one line; y must be at most maxY and runs must not overlap.
std::expected<Line, QString> lineFromJson(const QJsonValue& value, int cols, std::int64_t maxY, std::size_t styleCount)
{
    if (!value.isObject()) {
        return std::unexpected(QStringLiteral("line must be an object"));
    }

    const QJsonObject json = value.toObject();
    auto y = requireInt(json, QLatin1StringView("y"), 0, maxY);
    auto wrapped = optionalBool(json, QLatin1StringView("wrapped"), false);
    const QJsonValue runsValue = json.value(QLatin1String("runs"));

    if (!y || !wrapped) {
        return std::unexpected(!y ? y.error() : wrapped.error());
    }

    if (!runsValue.isArray()) {
        return std::unexpected(QStringLiteral("'runs' must be an array"));
    }

    const QJsonArray runs = runsValue.toArray();

    if (runs.size() > cols) {
        return std::unexpected(QStringLiteral("too many runs"));
    }

    Line line;
    line.y = static_cast<std::uint32_t>(*y);
    line.wrapped = *wrapped;
    line.runs.reserve(static_cast<std::size_t>(runs.size()));
    std::uint16_t nextColumn = 0;

    for (const auto& entry : runs) {
        auto run = runFromJson(entry, cols, styleCount);

        if (!run) {
            return std::unexpected(run.error());
        }

        if (run->x < nextColumn) {
            return std::unexpected(QStringLiteral("runs overlap or are out of order"));
        }

        nextColumn = static_cast<std::uint16_t>(run->x + run->columns());
        line.runs.push_back(std::move(*run));
    }

    return line;
}

// Decodes lines in strictly ascending y order.
std::expected<std::vector<Line>, QString> linesFromJson(
    const QJsonValue& value,
    int cols,
    std::int64_t maxY,
    qsizetype maxCount,
    std::size_t styleCount
)
{
    if (!value.isArray()) {
        return std::unexpected(QStringLiteral("lines must be an array"));
    }

    const QJsonArray array = value.toArray();

    if (array.size() > maxCount) {
        return std::unexpected(QStringLiteral("too many lines"));
    }

    std::vector<Line> lines;
    lines.reserve(static_cast<std::size_t>(array.size()));

    for (const auto& entry : array) {
        auto line = lineFromJson(entry, cols, maxY, styleCount);

        if (!line) {
            return std::unexpected(line.error());
        }

        if (!lines.empty() && line->y <= lines.back().y) {
            return std::unexpected(QStringLiteral("lines are not in ascending order"));
        }

        lines.push_back(std::move(*line));
    }

    return lines;
}

QJsonObject cursorToJson(const Cursor& cursor)
{
    return QJsonObject{
        {QStringLiteral("x"), cursor.x},
        {QStringLiteral("y"), cursor.y},
        {QStringLiteral("visible"), cursor.visible},
        {QStringLiteral("in_viewport"), cursor.inViewport},
        {QStringLiteral("style"), nameOf(kCursorStyles, cursor.style)},
        {QStringLiteral("blink"), cursor.blink},
        {QStringLiteral("wide"), cursor.wide},
    };
}

std::expected<Cursor, QString> cursorFromJson(const QJsonValue& value, int cols, int rows)
{
    const QJsonObject json = value.toObject();
    auto x = requireInt(json, QLatin1StringView("x"), 0, cols - 1);
    auto y = requireInt(json, QLatin1StringView("y"), 0, rows - 1);
    auto visible = optionalBool(json, QLatin1StringView("visible"), true);
    auto inViewport = optionalBool(json, QLatin1StringView("in_viewport"), true);
    auto style = valueOf(kCursorStyles, json, QLatin1StringView("style"));
    auto blink = optionalBool(json, QLatin1StringView("blink"), false);
    auto wide = optionalBool(json, QLatin1StringView("wide"), false);

    if (!value.isObject() || !x || !y || !visible || !inViewport || !style || !blink || !wide) {
        return std::unexpected(QStringLiteral("invalid cursor"));
    }

    return Cursor{
        static_cast<std::uint16_t>(*x),
        static_cast<std::uint16_t>(*y),
        *visible,
        *inViewport,
        *style,
        *blink,
        *wide,
    };
}

QJsonObject modesToJson(const Modes& modes)
{
    return QJsonObject{
        {QStringLiteral("mouse_tracking"), modes.mouseTracking},
        {QStringLiteral("mouse_motion"), nameOf(kMouseMotions, modes.mouseMotion)},
        {QStringLiteral("alt_screen"), modes.altScreen},
        {QStringLiteral("focus_reporting"), modes.focusReporting},
        {QStringLiteral("bracketed_paste"), modes.bracketedPaste},
        {QStringLiteral("alt_scroll"), modes.altScroll},
    };
}

std::expected<Modes, QString> modesFromJson(const QJsonValue& value)
{
    const QJsonObject json = value.toObject();
    auto mouseTracking = optionalBool(json, QLatin1StringView("mouse_tracking"), false);
    auto altScreen = optionalBool(json, QLatin1StringView("alt_screen"), false);
    auto focusReporting = optionalBool(json, QLatin1StringView("focus_reporting"), false);
    auto bracketedPaste = optionalBool(json, QLatin1StringView("bracketed_paste"), false);
    auto altScroll = optionalBool(json, QLatin1StringView("alt_scroll"), false);

    if (!value.isObject() || !mouseTracking || !altScreen || !focusReporting || !bracketedPaste || !altScroll) {
        return std::unexpected(QStringLiteral("invalid modes"));
    }

    // Older daemons may not send mouse_motion; treat that as "none".
    MouseMotion motion = MouseMotion::None;

    if (json.contains(QLatin1String("mouse_motion"))) {
        auto parsed = valueOf(kMouseMotions, json, QLatin1StringView("mouse_motion"));

        if (!parsed) {
            return std::unexpected(parsed.error());
        }

        motion = *parsed;
    }

    return Modes{*mouseTracking, motion, *altScreen, *focusReporting, *bracketedPaste, *altScroll};
}

QJsonObject colorsToJson(const ScreenColors& colors)
{
    return QJsonObject{
        {QStringLiteral("foreground"), rgbName(colors.foreground)},
        {QStringLiteral("background"), rgbName(colors.background)},
        {QStringLiteral("cursor"), optionalColor(colors.cursor)},
    };
}

std::expected<ScreenColors, QString> colorsFromJson(const QJsonValue& value)
{
    const QJsonObject json = value.toObject();
    auto foreground = readColor(json, QLatin1StringView("foreground"));
    auto background = readColor(json, QLatin1StringView("background"));
    auto cursor = readOptionalColor(json, QLatin1StringView("cursor"));

    if (!value.isObject() || !foreground || !background || !cursor) {
        return std::unexpected(QStringLiteral("invalid colors"));
    }

    return ScreenColors{*foreground, *background, *cursor};
}

QJsonObject pointToJson(const ScreenPoint& point)
{
    return QJsonObject{
        {QStringLiteral("x"), point.x},
        {QStringLiteral("y"), static_cast<qint64>(point.y)},
    };
}

std::expected<ScreenPoint, QString> pointFromJson(const QJsonValue& value)
{
    const QJsonObject json = value.toObject();
    auto x = requireInt(json, QLatin1StringView("x"), 0, kMaxGridCols - 1);
    auto y = requireInt(json, QLatin1StringView("y"), 0, kMaxU32);

    if (!value.isObject() || !x || !y) {
        return std::unexpected(QStringLiteral("invalid point"));
    }

    return ScreenPoint{static_cast<std::uint16_t>(*x), static_cast<std::uint32_t>(*y)};
}

qint64 paneValue(PaneId pane)
{
    return static_cast<qint64>(pane);
}

} // namespace

QString rgbName(Rgb color)
{
    // Hand-rolled: this runs for every style of every screen update.
    static constexpr std::array<char16_t, 16> kHex = {
        u'0', u'1', u'2', u'3', u'4', u'5', u'6', u'7', u'8', u'9', u'a', u'b', u'c', u'd', u'e', u'f',
    };

    QString name(7, QLatin1Char('#'));
    const std::array<std::uint8_t, 3> channels = {color.r, color.g, color.b};

    qsizetype index = 1;

    for (const std::uint8_t channel : channels) {
        name[index] = QChar(kHex.at(channel >> 4U));
        name[index + 1] = QChar(kHex.at(channel & 0xFU));
        index += 2;
    }

    return name;
}

std::optional<Rgb> parseRgb(QStringView text)
{
    if (text.size() != 7 || text[0] != QLatin1Char('#')) {
        return std::nullopt;
    }

    bool ok = false;
    const uint value = text.sliced(1).toUInt(&ok, 16);

    if (!ok) {
        return std::nullopt;
    }

    return Rgb{
        static_cast<std::uint8_t>((value >> 16U) & 0xFFU),
        static_cast<std::uint8_t>((value >> 8U) & 0xFFU),
        static_cast<std::uint8_t>(value & 0xFFU),
    };
}

Underline Style::underline() const
{
    const auto kind = static_cast<unsigned>((flags & styleflag::kUnderlineMask) >> styleflag::kUnderlineShift);
    return kind <= static_cast<unsigned>(Underline::Dashed) ? static_cast<Underline>(kind) : Underline::Single;
}

std::vector<QStringView> Run::cells() const
{
    std::vector<QStringView> result;
    result.reserve(count);
    const QStringView all(text);
    qsizetype offset = 0;

    if (!clusters.empty()) {
        for (const std::uint16_t length : clusters) {
            result.push_back(all.sliced(offset, length));
            offset += length;
        }

        return result;
    }

    while (offset < all.size()) {
        const qsizetype length = codepointLength(all, offset);
        result.push_back(all.sliced(offset, length));
        offset += length;
    }

    return result;
}

void Run::appendCell(QStringView cell)
{
    if (cell.isEmpty()) {
        cell = u" ";
    }

    const bool single = codepointLength(cell, 0) == cell.size();

    // The first multi-codepoint cell switches the run to explicit cluster lengths.
    if (!single && clusters.empty()) {
        const QStringView all(text);

        for (qsizetype offset = 0; offset < all.size();) {
            const qsizetype length = codepointLength(all, offset);
            clusters.push_back(static_cast<std::uint16_t>(length));
            offset += length;
        }
    }

    if (!clusters.empty() || !single) {
        clusters.push_back(static_cast<std::uint16_t>(cell.size()));
    }

    text.append(cell);
    ++count;
}

QJsonObject ScreenUpdate::toJson() const
{
    QJsonArray lineArray;

    for (const Line& line : lines) {
        lineArray.append(lineToJson(line));
    }

    QJsonObject json{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("seq"), static_cast<qint64>(seq)},
        {QStringLiteral("full"), full},
        {QStringLiteral("cols"), cols},
        {QStringLiteral("rows"), rows},
        {QStringLiteral("history_rows"), static_cast<qint64>(historyRows)},
        {QStringLiteral("cursor"), cursorToJson(cursor)},
        {QStringLiteral("modes"), modesToJson(modes)},
        {QStringLiteral("styles"), stylesToJson(styles)},
        {QStringLiteral("lines"), lineArray},
    };

    if (colors) {
        json.insert(QStringLiteral("colors"), colorsToJson(*colors));
    }

    return json;
}

std::expected<ScreenUpdate, QString> ScreenUpdate::fromJson(const QJsonObject& json)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    auto seq = requireInt(json, QLatin1StringView("seq"), 0, std::int64_t{9007199254740991});
    auto full = optionalBool(json, QLatin1StringView("full"), false);
    auto cols = requireInt(json, QLatin1StringView("cols"), 1, kMaxGridCols);
    auto rows = requireInt(json, QLatin1StringView("rows"), 1, kMaxGridRows);
    auto history = requireInt(json, QLatin1StringView("history_rows"), 0, kMaxU32);

    if (!pane || !seq || !full || !cols || !rows || !history) {
        return std::unexpected(QStringLiteral("invalid screen update header"));
    }

    ScreenUpdate update;
    update.pane = *pane;
    update.seq = static_cast<std::uint64_t>(*seq);
    update.full = *full;
    update.cols = static_cast<std::uint16_t>(*cols);
    update.rows = static_cast<std::uint16_t>(*rows);
    update.historyRows = static_cast<std::uint32_t>(*history);
    auto cursor = cursorFromJson(json.value(QLatin1String("cursor")), update.cols, update.rows);
    auto modes = modesFromJson(json.value(QLatin1String("modes")));
    auto styles = stylesFromJson(json.value(QLatin1String("styles")));

    if (!cursor || !modes || !styles) {
        return std::unexpected(firstError(cursor, modes, styles));
    }

    update.cursor = *cursor;
    update.modes = *modes;
    update.styles = std::move(*styles);

    if (const QJsonValue colors = json.value(QLatin1String("colors")); !colors.isUndefined() && !colors.isNull()) {
        auto parsed = colorsFromJson(colors);

        if (!parsed) {
            return std::unexpected(parsed.error());
        }

        update.colors = *parsed;
    }

    auto lines = linesFromJson(json.value(QLatin1String("lines")), update.cols, update.rows - 1, update.rows, update.styles.size());

    if (!lines) {
        return std::unexpected(lines.error());
    }

    update.lines = std::move(*lines);
    return update;
}

QJsonObject RowsPage::toJson() const
{
    QJsonArray rowArray;

    for (const Line& line : rows) {
        rowArray.append(lineToJson(line));
    }

    return QJsonObject{
        {QStringLiteral("total_rows"), static_cast<qint64>(totalRows)},
        {QStringLiteral("history_rows"), static_cast<qint64>(historyRows)},
        {QStringLiteral("styles"), stylesToJson(styles)},
        {QStringLiteral("rows"), rowArray},
    };
}

std::expected<RowsPage, QString> RowsPage::fromJson(const QJsonObject& json, int cols)
{
    auto total = requireInt(json, QLatin1StringView("total_rows"), 0, kMaxU32);
    auto history = requireInt(json, QLatin1StringView("history_rows"), 0, kMaxU32);
    auto styles = stylesFromJson(json.value(QLatin1String("styles")));

    if (!total || !history || cols < 1 || cols > kMaxGridCols) {
        return std::unexpected(QStringLiteral("invalid rows page"));
    }

    if (!styles) {
        return std::unexpected(styles.error());
    }

    RowsPage page;
    page.totalRows = static_cast<std::uint32_t>(*total);
    page.historyRows = static_cast<std::uint32_t>(*history);
    page.styles = std::move(*styles);
    auto rows = linesFromJson(json.value(QLatin1String("rows")), cols, kMaxU32, kMaxReadRows, page.styles.size());

    if (!rows) {
        return std::unexpected(rows.error());
    }

    page.rows = std::move(*rows);
    return page;
}

QJsonObject TerminalTheme::toJson() const
{
    QJsonArray colors;

    for (const Rgb color : palette) {
        colors.append(rgbName(color));
    }

    return QJsonObject{
        {QStringLiteral("foreground"), rgbName(foreground)},
        {QStringLiteral("background"), rgbName(background)},
        {QStringLiteral("cursor"), rgbName(cursor)},
        {QStringLiteral("palette"), colors},
    };
}

std::expected<TerminalTheme, QString> TerminalTheme::fromJson(const QJsonObject& json)
{
    auto foreground = readColor(json, QLatin1StringView("foreground"));
    auto background = readColor(json, QLatin1StringView("background"));
    auto cursor = readColor(json, QLatin1StringView("cursor"));
    const QJsonArray colors = json.value(QLatin1String("palette")).toArray();

    if (!foreground || !background || !cursor) {
        return std::unexpected(QStringLiteral("invalid theme colors"));
    }

    TerminalTheme theme;
    theme.foreground = *foreground;
    theme.background = *background;
    theme.cursor = *cursor;

    if (colors.size() != static_cast<qsizetype>(theme.palette.size())) {
        return std::unexpected(QStringLiteral("'palette' must have 16 colors"));
    }

    for (std::size_t i = 0; i < theme.palette.size(); ++i) {
        const QJsonValue entry = colors.at(static_cast<qsizetype>(i));
        const auto color = entry.isString() ? parseRgb(entry.toString()) : std::nullopt;

        if (!color) {
            return std::unexpected(QStringLiteral("invalid palette color"));
        }

        theme.palette.at(i) = *color;
    }

    return theme;
}

QJsonObject KeyInput::toJson() const
{
    return QJsonObject{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("action"), nameOf(kKeyActions, action)},
        {QStringLiteral("code"), code},
        {QStringLiteral("mods"), mods},
        {QStringLiteral("consumed_mods"), consumedMods},
        {QStringLiteral("text"), text},
        {QStringLiteral("unshifted"), static_cast<qint64>(unshifted)},
        {QStringLiteral("composing"), composing},
    };
}

std::expected<KeyInput, QString> KeyInput::fromJson(const QJsonObject& json)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    auto action = valueOf(kKeyActions, json, QLatin1StringView("action"));
    auto code = requireString(json, QLatin1StringView("code"), 32);
    auto modifiers = optionalInt(json, QLatin1StringView("mods"), 0, mods::kAll);
    auto consumed = optionalInt(json, QLatin1StringView("consumed_mods"), 0, mods::kAll);
    auto text = optionalString(json, QLatin1StringView("text"), kMaxKeyText);
    auto unshifted = optionalInt(json, QLatin1StringView("unshifted"), 0, 0x10FFFF);
    auto composing = optionalBool(json, QLatin1StringView("composing"), false);

    if (!pane || !action || !code || !modifiers || !consumed || !text || !unshifted || !composing) {
        return std::unexpected(QStringLiteral("invalid key event"));
    }

    // Code names are W3C identifiers: ASCII letters and digits only.
    const bool plainCode = std::ranges::all_of(*code, [](QChar c) {
        return c.isLetterOrNumber() && c.unicode() < 0x80;
    });

    if (!plainCode) {
        return std::unexpected(QStringLiteral("invalid key code"));
    }

    KeyInput key;
    key.pane = *pane;
    key.action = *action;
    key.code = *code;
    key.mods = static_cast<std::uint16_t>(modifiers->value_or(0));
    key.consumedMods = static_cast<std::uint16_t>(consumed->value_or(0));
    key.text = withoutControls(text->value_or(QString()));
    key.unshifted = static_cast<std::uint32_t>(unshifted->value_or(0));
    key.composing = *composing;
    return key;
}

QJsonObject TextInput::toJson(bool paste) const
{
    QJsonObject json{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("text"), text},
    };

    if (paste) {
        json.insert(QStringLiteral("source"), primary ? QStringLiteral("primary") : QStringLiteral("clipboard"));
    }

    return json;
}

std::expected<TextInput, QString> TextInput::fromJson(const QJsonObject& json, bool paste)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    auto text = requireString(json, QLatin1StringView("text"), paste ? kMaxPasteText : kMaxInputText);
    auto source = optionalString(json, QLatin1StringView("source"), 16);

    if (!pane || !text || !source) {
        return std::unexpected(QStringLiteral("invalid text input"));
    }

    const QString sourceName = source->value_or(QStringLiteral("clipboard"));

    if (sourceName != QLatin1String("clipboard") && sourceName != QLatin1String("primary")) {
        return std::unexpected(QStringLiteral("unknown paste source"));
    }

    return TextInput{*pane, *text, sourceName == QLatin1String("primary")};
}

QJsonObject MouseInput::toJson() const
{
    return QJsonObject{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("action"), nameOf(kMouseActions, action)},
        {QStringLiteral("button"), nameOf(kMouseButtons, button)},
        {QStringLiteral("mods"), mods},
        {QStringLiteral("x"), x},
        {QStringLiteral("y"), y},
        {QStringLiteral("buttons_down"), buttonsDown},
    };
}

std::expected<MouseInput, QString> MouseInput::fromJson(const QJsonObject& json)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    auto action = valueOf(kMouseActions, json, QLatin1StringView("action"));
    auto button = valueOf(kMouseButtons, json, QLatin1StringView("button"));
    auto modifiers = optionalInt(json, QLatin1StringView("mods"), 0, mods::kAll);
    auto buttonsDown = optionalBool(json, QLatin1StringView("buttons_down"), false);
    const QJsonValue x = json.value(QLatin1String("x"));
    const QJsonValue y = json.value(QLatin1String("y"));

    if (!pane || !action || !button || !modifiers || !buttonsDown || !x.isDouble() || !y.isDouble()) {
        return std::unexpected(QStringLiteral("invalid mouse event"));
    }

    const auto inRange = [](double value) {
        return std::isfinite(value) && std::abs(value) <= kMaxMouseCoordinate;
    };

    if (!inRange(x.toDouble()) || !inRange(y.toDouble())) {
        return std::unexpected(QStringLiteral("mouse position out of range"));
    }

    MouseInput mouse;
    mouse.pane = *pane;
    mouse.action = *action;
    mouse.button = *button;
    mouse.mods = static_cast<std::uint16_t>(modifiers->value_or(0));
    mouse.x = x.toDouble();
    mouse.y = y.toDouble();
    mouse.buttonsDown = *buttonsDown;
    return mouse;
}

QJsonObject FocusInput::toJson() const
{
    return QJsonObject{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("focused"), focused},
    };
}

std::expected<FocusInput, QString> FocusInput::fromJson(const QJsonObject& json)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    const QJsonValue focused = json.value(QLatin1String("focused"));

    if (!pane || !focused.isBool()) {
        return std::unexpected(QStringLiteral("invalid focus event"));
    }

    return FocusInput{*pane, focused.toBool()};
}

QJsonObject ReadRowsRequest::toJson() const
{
    return QJsonObject{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("from"), static_cast<qint64>(from)},
        {QStringLiteral("count"), count},
    };
}

std::expected<ReadRowsRequest, QString> ReadRowsRequest::fromJson(const QJsonObject& json)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    auto from = requireInt(json, QLatin1StringView("from"), 0, kMaxU32);
    auto count = requireInt(json, QLatin1StringView("count"), 1, kMaxReadRows);

    if (!pane || !from || !count) {
        return std::unexpected(firstError(pane, from, count));
    }

    return ReadRowsRequest{*pane, static_cast<std::uint32_t>(*from), static_cast<std::uint16_t>(*count)};
}

QJsonObject SelectionRequest::toJson() const
{
    return QJsonObject{
        {QStringLiteral("pane"), paneValue(pane)},
        {QStringLiteral("start"), pointToJson(start)},
        {QStringLiteral("end"), pointToJson(end)},
        {QStringLiteral("rectangle"), rectangle},
    };
}

std::expected<SelectionRequest, QString> SelectionRequest::fromJson(const QJsonObject& json)
{
    auto pane = requireId(json, QLatin1StringView("pane"));
    auto start = pointFromJson(json.value(QLatin1String("start")));
    auto end = pointFromJson(json.value(QLatin1String("end")));
    auto rectangle = optionalBool(json, QLatin1StringView("rectangle"), false);

    if (!pane || !start || !end || !rectangle) {
        return std::unexpected(QStringLiteral("invalid selection"));
    }

    return SelectionRequest{*pane, *start, *end, *rectangle};
}

} // namespace matute::protocol
