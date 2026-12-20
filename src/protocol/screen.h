// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/messages.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QJsonObject>
#include <QString>

#include <array>
#include <cstdint>
#include <expected>
#include <optional>
#include <vector>

namespace matute::protocol {

// Screen contents and input events as they cross the socket
// (docs/protocol.md §5.2, §5.3). Every fromJson() validates types and ranges,
// so a decoded value can be used without further checks.

// Grid limits shared by the daemon and the client.
inline constexpr int kMaxGridCols = 4096;
inline constexpr int kMaxGridRows = 4096;

// pane.read_rows returns at most this many rows per request.
inline constexpr int kMaxReadRows = 500;

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;

    friend bool operator==(const Rgb&, const Rgb&) = default;
};

// "#rrggbb".
QString rgbName(Rgb color);
std::optional<Rgb> parseRgb(QStringView text);

// Style flag bits, same layout as GhosttyStyleFlags.
namespace styleflag {
inline constexpr std::uint16_t kBold = 1U << 0U;
inline constexpr std::uint16_t kItalic = 1U << 1U;
inline constexpr std::uint16_t kFaint = 1U << 2U;
inline constexpr std::uint16_t kBlink = 1U << 3U;
inline constexpr std::uint16_t kInverse = 1U << 4U;
inline constexpr std::uint16_t kInvisible = 1U << 5U;
inline constexpr std::uint16_t kStrikethrough = 1U << 6U;
inline constexpr std::uint16_t kOverline = 1U << 7U;
inline constexpr std::uint16_t kUnderlineShift = 8;
inline constexpr std::uint16_t kUnderlineMask = 0x7U << kUnderlineShift;
inline constexpr std::uint16_t kAllFlags = 0xFFU | kUnderlineMask;
} // namespace styleflag

enum class Underline : std::uint8_t {
    None = 0,
    Single = 1,
    Double = 2,
    Curly = 3,
    Dotted = 4,
    Dashed = 5,
};

// Colors are resolved RGB; std::nullopt means "the default color".
struct Style {
    std::optional<Rgb> fg;
    std::optional<Rgb> bg;
    std::optional<Rgb> underlineColor;
    std::uint16_t flags = 0;

    [[nodiscard]] bool has(std::uint16_t flag) const { return (flags & flag) != 0; }
    [[nodiscard]] Underline underline() const;

    friend bool operator==(const Style&, const Style&) = default;
};

// Consecutive cells of one row sharing a style and a cell width.
struct Run {
    std::uint16_t x = 0;
    std::uint16_t style = 0;

    // Columns each cell covers: 1, or 2 for wide characters.
    std::uint8_t width = 1;

    // Number of cells in the run.
    std::uint16_t count = 0;

    // Text of all cells, concatenated.
    QString text;

    // UTF-16 length of each cell's text. Empty when every cell holds exactly
    // one codepoint (the common case), which keeps the wire format compact.
    std::vector<std::uint16_t> clusters;

    [[nodiscard]] int cellCount() const { return count; }

    // Columns covered by the run.
    [[nodiscard]] int columns() const { return cellCount() * width; }

    // The text of each cell, in order.
    [[nodiscard]] std::vector<QStringView> cells() const;

    // Appends one cell. A cell without text should be passed as a space.
    void appendCell(QStringView cell);

    friend bool operator==(const Run&, const Run&) = default;
};

// One row. y is a viewport row in screen.update and an absolute screen row
// (0 = oldest scrollback row) in pane.read_rows.
struct Line {
    std::uint32_t y = 0;

    // The row continues on the next one (soft wrap).
    bool wrapped = false;

    std::vector<Run> runs;

    friend bool operator==(const Line&, const Line&) = default;
};

enum class CursorStyle : std::uint8_t {
    Block,
    BlockHollow,
    Bar,
    Underline,
};

struct Cursor {
    std::uint16_t x = 0;
    std::uint16_t y = 0;
    bool visible = true;
    bool inViewport = true;
    CursorStyle style = CursorStyle::Block;
    bool blink = false;

    // The cursor sits on a wide character.
    bool wide = false;

    friend bool operator==(const Cursor&, const Cursor&) = default;
};

enum class MouseMotion : std::uint8_t {
    // No motion reports (X10 or normal tracking, or tracking off).
    None,

    // Motion while a button is held (mode 1002).
    Drag,

    // All motion (mode 1003).
    Any,
};

// The terminal modes the client needs for UI decisions.
struct Modes {
    bool mouseTracking = false;
    MouseMotion mouseMotion = MouseMotion::None;
    bool altScreen = false;
    bool focusReporting = false;
    bool bracketedPaste = false;
    bool altScroll = false;

    friend bool operator==(const Modes&, const Modes&) = default;
};

struct ScreenColors {
    Rgb foreground;
    Rgb background;

    // Set when a program changed the cursor color (OSC 12).
    std::optional<Rgb> cursor;

    friend bool operator==(const ScreenColors&, const ScreenColors&) = default;
};

// screen.update notification.
struct ScreenUpdate {
    PaneId pane = 0;
    std::uint64_t seq = 0;

    // Every viewport row is included; rows not in `lines` are blank.
    bool full = false;

    std::uint16_t cols = 0;
    std::uint16_t rows = 0;

    // Scrollback rows above the viewport (absolute row of the viewport top).
    std::uint32_t historyRows = 0;

    // Rows dropped off the top of the scrollback since the pane started
    // (only ever grows). When it grows by n, every absolute row number moved
    // up by n: a full scrollback drops old rows while historyRows stays put.
    std::uint64_t historyDropped = 0;

    Cursor cursor;
    Modes modes;

    // Present when full or when the colors changed.
    std::optional<ScreenColors> colors;

    std::vector<Style> styles;
    std::vector<Line> lines;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<ScreenUpdate, QString> fromJson(const QJsonObject& json);

    // The binary form, sent as a frame of kind 0x02 to clients that asked for
    // it (docs/protocol.md §5.3). Same content and validation as the JSON form.
    [[nodiscard]] QByteArray toBinary() const;
    static std::expected<ScreenUpdate, QString> fromBinary(QByteArrayView bytes);
};

// First byte of a binary (kind 0x02) frame payload: what it holds.
inline constexpr std::uint8_t kBinaryScreenUpdate = 1;

// pane.read_rows result.
struct RowsPage {
    std::uint32_t totalRows = 0;
    std::uint32_t historyRows = 0;

    // As in ScreenUpdate: the row numbering the page was read with.
    std::uint64_t historyDropped = 0;

    std::vector<Style> styles;
    std::vector<Line> rows;

    [[nodiscard]] QJsonObject toJson() const;

    // cols bounds the runs (the requesting pane's width).
    static std::expected<RowsPage, QString> fromJson(const QJsonObject& json, int cols);
};

// Default terminal colors sent with session.attach (client theme).
struct TerminalTheme {
    Rgb foreground;
    Rgb background;
    Rgb cursor;
    std::array<Rgb, 16> palette{};

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<TerminalTheme, QString> fromJson(const QJsonObject& json);

    friend bool operator==(const TerminalTheme&, const TerminalTheme&) = default;
};

// Modifier bits, same layout as GhosttyMods.
namespace mods {
inline constexpr std::uint16_t kShift = 1U << 0U;
inline constexpr std::uint16_t kCtrl = 1U << 1U;
inline constexpr std::uint16_t kAlt = 1U << 2U;
inline constexpr std::uint16_t kSuper = 1U << 3U;
inline constexpr std::uint16_t kCapsLock = 1U << 4U;
inline constexpr std::uint16_t kNumLock = 1U << 5U;
inline constexpr std::uint16_t kShiftRight = 1U << 6U;
inline constexpr std::uint16_t kCtrlRight = 1U << 7U;
inline constexpr std::uint16_t kAltRight = 1U << 8U;
inline constexpr std::uint16_t kSuperRight = 1U << 9U;
inline constexpr std::uint16_t kAll = 0x3FFU;
} // namespace mods

enum class KeyAction : std::uint8_t {
    Press,
    Repeat,
    Release,
};

// pane.input.key notification.
struct KeyInput {
    PaneId pane = 0;
    KeyAction action = KeyAction::Press;

    // W3C KeyboardEvent.code name ("KeyA", "Enter", ...).
    QString code;

    std::uint16_t mods = 0;
    std::uint16_t consumedMods = 0;

    // Layout text without Ctrl transformations; never C0 controls.
    QString text;

    // The key's codepoint without Shift, 0 if unknown.
    std::uint32_t unshifted = 0;

    bool composing = false;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<KeyInput, QString> fromJson(const QJsonObject& json);
};

// pane.input.text (IME commit) and pane.input.paste notifications.
struct TextInput {
    PaneId pane = 0;
    QString text;

    // Paste only: from the primary selection instead of the clipboard.
    bool primary = false;

    [[nodiscard]] QJsonObject toJson(bool paste) const;
    static std::expected<TextInput, QString> fromJson(const QJsonObject& json, bool paste);
};

enum class MouseAction : std::uint8_t {
    Press,
    Release,
    Motion,
};

enum class MouseButton : std::uint8_t {
    None,
    Left,
    Middle,
    Right,
    WheelUp,
    WheelDown,
    WheelLeft,
    WheelRight,
};

// pane.input.mouse notification.
struct MouseInput {
    PaneId pane = 0;
    MouseAction action = MouseAction::Press;
    MouseButton button = MouseButton::None;
    std::uint16_t mods = 0;

    // Device pixels relative to the grid origin (inside the padding).
    double x = 0;
    double y = 0;

    // x and y count cells instead (2.5 = the middle of the third): from a
    // client that doesn't draw the pane at its cell size (the web page).
    bool cells = false;

    // Some button is held (for drag reports).
    bool buttonsDown = false;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<MouseInput, QString> fromJson(const QJsonObject& json);
};

// True for a wheel step (a press of a wheel button): the only mouse input
// a mirror (the web client) may send. Clicks, drags and motion are not.
[[nodiscard]] bool isWheelStep(const MouseInput& mouse);

// pane.input.focus notification.
struct FocusInput {
    PaneId pane = 0;
    bool focused = false;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<FocusInput, QString> fromJson(const QJsonObject& json);
};

// pane.read_rows request.
struct ReadRowsRequest {
    PaneId pane = 0;
    std::uint32_t from = 0;
    std::uint16_t count = 0;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<ReadRowsRequest, QString> fromJson(const QJsonObject& json);
};

// A cell in absolute screen coordinates (0 = oldest scrollback row).
struct ScreenPoint {
    std::uint16_t x = 0;
    std::uint32_t y = 0;

    friend bool operator==(const ScreenPoint&, const ScreenPoint&) = default;
};

// pane.selection_text request. Both ends are inclusive.
struct SelectionRequest {
    PaneId pane = 0;
    ScreenPoint start;
    ScreenPoint end;
    bool rectangle = false;

    // The history_dropped the coordinates are numbered with (the client's
    // last screen update); the daemon shifts them by rows dropped since.
    // Absent: taken as current.
    std::optional<std::uint64_t> historyDropped;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<SelectionRequest, QString> fromJson(const QJsonObject& json);
};

// pane.search: the text to find (UTF-16 code units) and the most matches a
// result carries.
inline constexpr qsizetype kMaxSearchText = 1024;
inline constexpr int kMaxSearchMatches = 5000;

// One place the text was found, both ends inclusive; it can run over
// several rows of a soft-wrapped line.
struct SearchMatch {
    ScreenPoint start;
    ScreenPoint end;

    friend bool operator==(const SearchMatch&, const SearchMatch&) = default;
};

// pane.search result.
struct SearchResult {
    // Matches found: exact up to kMaxSearchMatches, which is what `matches`
    // holds (the newest); a larger number only says there are more (the
    // daemon stops searching there).
    std::uint32_t total = 0;

    // The row numbering the matches were read with (as in ScreenUpdate).
    std::uint64_t historyDropped = 0;

    // Oldest first (top to bottom).
    std::vector<SearchMatch> matches;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<SearchResult, QString> fromJson(const QJsonObject& json);

    friend bool operator==(const SearchResult&, const SearchResult&) = default;
};

// pane.hyperlink request: the cell to look at.
struct CellRequest {
    PaneId pane = 0;
    ScreenPoint cell;

    // As in SelectionRequest.
    std::optional<std::uint64_t> historyDropped;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<CellRequest, QString> fromJson(const QJsonObject& json);
};

// Longest link target reported (UTF-16 code units) and the most rows one
// link is followed over.
inline constexpr qsizetype kMaxHyperlinkUri = 8192;
inline constexpr int kMaxHyperlinkRows = 64;

// pane.hyperlink result: the link a program put on a cell (OSC 8) and the
// cells around it that carry the same one. An empty uri: no link there.
struct Hyperlink {
    struct Span {
        std::uint32_t row = 0;
        std::uint16_t firstColumn = 0;
        std::uint16_t lastColumn = 0;

        friend bool operator==(const Span&, const Span&) = default;
    };

    QString uri;

    // The row numbering of the spans (as in ScreenUpdate).
    std::uint64_t historyDropped = 0;

    std::vector<Span> spans;

    [[nodiscard]] QJsonObject toJson() const;
    static std::expected<Hyperlink, QString> fromJson(const QJsonObject& json);

    friend bool operator==(const Hyperlink&, const Hyperlink&) = default;
};

// Longest texts accepted in input notifications (UTF-16 code units).
inline constexpr qsizetype kMaxKeyText = 64;
inline constexpr qsizetype kMaxInputText = qsizetype{64} * 1024;
inline constexpr qsizetype kMaxPasteText = qsizetype{4} * 1024 * 1024;

} // namespace matute::protocol
