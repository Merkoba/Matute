// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/vt_terminal.h"

#include "version.h"
#include "common/logging.h"

#include <ghostty/vt.h>

#include <QElapsedTimer>
#include <QHash>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace matute::daemon {

namespace {

// libghostty strings are byte pointers + length; QByteArrayView accepts
// uint8_t pointers directly, so no cast is needed here.
QString toQString(GhosttyString text)
{
    if (text.ptr == nullptr || text.len == 0) {
        return {};
    }

    return QString::fromUtf8(QByteArrayView(text.ptr, static_cast<qsizetype>(text.len)));
}

// Function pointers are passed to ghostty_terminal_set() as `const void*`.
// Converting a function pointer to an object pointer needs reinterpret_cast;
// libghostty-vt documents this as the way callbacks are installed.
template <typename Fn>
const void* callbackPointer(Fn function)
{
    return reinterpret_cast<const void*>(function); // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

// What libghostty-vt calls is Guarded<&callback>::call. Callbacks run under
// Zig frames, which an exception must never unwind through (that ends in
// std::terminate, every shell gone with no word in the log). One thrown by
// the code a callback reaches (Pane, Session, Server) is logged, and the
// event it was about is dropped: a value-returning callback answers its
// type's empty value (no size report, no XTVERSION).
template <auto Callback>
struct Guarded;

template <typename Result, typename... Args, Result (*Callback)(Args...)>
struct Guarded<Callback> {
    static Result call(Args... args) noexcept
    {
        try {
            return Callback(args...);
        } catch (...) {
            matute::logUnexpectedException("a terminal callback");
        }

        if constexpr (!std::is_void_v<Result>) {
            return Result{};
        }
    }
};

// W3C KeyboardEvent.code names indexed by GhosttyKey value (the enum is
// sequential; generated from key/event.h). Index 0 is GHOSTTY_KEY_UNIDENTIFIED.
constexpr std::array<std::string_view, 176> kKeyCodeNames = {
    "", "Backquote", "Backslash", "BracketLeft", "BracketRight", "Comma",
    "Digit0", "Digit1", "Digit2", "Digit3", "Digit4", "Digit5",
    "Digit6", "Digit7", "Digit8", "Digit9", "Equal", "IntlBackslash",
    "IntlRo", "IntlYen", "KeyA", "KeyB", "KeyC", "KeyD",
    "KeyE", "KeyF", "KeyG", "KeyH", "KeyI", "KeyJ",
    "KeyK", "KeyL", "KeyM", "KeyN", "KeyO", "KeyP",
    "KeyQ", "KeyR", "KeyS", "KeyT", "KeyU", "KeyV",
    "KeyW", "KeyX", "KeyY", "KeyZ", "Minus", "Period",
    "Quote", "Semicolon", "Slash", "AltLeft", "AltRight", "Backspace",
    "CapsLock", "ContextMenu", "ControlLeft", "ControlRight", "Enter", "MetaLeft",
    "MetaRight", "ShiftLeft", "ShiftRight", "Space", "Tab", "Convert",
    "KanaMode", "NonConvert", "Delete", "End", "Help", "Home",
    "Insert", "PageDown", "PageUp", "ArrowDown", "ArrowLeft", "ArrowRight",
    "ArrowUp", "NumLock", "Numpad0", "Numpad1", "Numpad2", "Numpad3",
    "Numpad4", "Numpad5", "Numpad6", "Numpad7", "Numpad8", "Numpad9",
    "NumpadAdd", "NumpadBackspace", "NumpadClear", "NumpadClearEntry", "NumpadComma", "NumpadDecimal",
    "NumpadDivide", "NumpadEnter", "NumpadEqual", "NumpadMemoryAdd", "NumpadMemoryClear", "NumpadMemoryRecall",
    "NumpadMemoryStore", "NumpadMemorySubtract", "NumpadMultiply", "NumpadParenLeft", "NumpadParenRight", "NumpadSubtract",
    "NumpadSeparator", "NumpadUp", "NumpadDown", "NumpadRight", "NumpadLeft", "NumpadBegin",
    "NumpadHome", "NumpadEnd", "NumpadInsert", "NumpadDelete", "NumpadPageUp", "NumpadPageDown",
    "Escape", "F1", "F2", "F3", "F4", "F5",
    "F6", "F7", "F8", "F9", "F10", "F11",
    "F12", "F13", "F14", "F15", "F16", "F17",
    "F18", "F19", "F20", "F21", "F22", "F23",
    "F24", "F25", "Fn", "FnLock", "PrintScreen", "ScrollLock",
    "Pause", "BrowserBack", "BrowserFavorites", "BrowserForward", "BrowserHome", "BrowserRefresh",
    "BrowserSearch", "BrowserStop", "Eject", "LaunchApp1", "LaunchApp2", "LaunchMail",
    "MediaPlayPause", "MediaSelect", "MediaStop", "MediaTrackNext", "MediaTrackPrevious", "Power",
    "Sleep", "AudioVolumeDown", "AudioVolumeMute", "AudioVolumeUp", "WakeUp", "Copy",
    "Cut", "Paste",
};

static_assert(kKeyCodeNames.size() == static_cast<std::size_t>(GHOSTTY_KEY_PASTE) + 1);

GhosttyKey keyFromCode(const QString& code)
{
    // Built on first use; the daemon is single-threaded.
    static const QHash<QString, GhosttyKey> keys = [] {
        QHash<QString, GhosttyKey> map;

        for (std::size_t i = 1; i < kKeyCodeNames.size(); ++i) {
            map.insert(QString::fromLatin1(kKeyCodeNames.at(i)), static_cast<GhosttyKey>(i));
        }

        return map;
    }();

    return keys.value(code, GHOSTTY_KEY_UNIDENTIFIED);
}

GhosttyString toGhosttyString(const QByteArray& bytes)
{
    return GhosttyString{
        reinterpret_cast<const uint8_t*>(bytes.constData()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
        static_cast<size_t>(bytes.size()),
    };
}

// Runs an encoder into a stack buffer, retrying with the size it asks for
// when the sequence doesn't fit. Empty on failure or when nothing is encoded.
template <typename Encode>
QByteArray encodeToBytes(Encode encode)
{
    constexpr std::size_t kMaxSequence = std::size_t{64} * 1024;
    std::array<uint8_t, 128> buffer{};
    size_t written = 0;
    GhosttyResult result = encode(buffer.data(), buffer.size(), &written);

    if (result == GHOSTTY_SUCCESS) {
        return QByteArray(QByteArrayView(buffer.data(), static_cast<qsizetype>(written)));
    }

    if (result != GHOSTTY_OUT_OF_SPACE || written == 0 || written > kMaxSequence) {
        return {};
    }

    std::vector<uint8_t> large(written);
    result = encode(large.data(), large.size(), &written);

    if (result != GHOSTTY_SUCCESS) {
        return {};
    }

    return QByteArray(QByteArrayView(large.data(), static_cast<qsizetype>(written)));
}

using Palette = std::array<GhosttyColorRgb, 256>;

// A cell keeps at most this many codepoints of its grapheme cluster.
constexpr std::size_t kMaxGraphemeCodepoints = 16;

protocol::Rgb toRgb(GhosttyColorRgb color)
{
    return protocol::Rgb{color.r, color.g, color.b};
}

GhosttyColorRgb toGhostty(protocol::Rgb color)
{
    return GhosttyColorRgb{color.r, color.g, color.b};
}

std::uint32_t clampToU32(std::size_t value)
{
    return static_cast<std::uint32_t>(std::min<std::size_t>(value, std::numeric_limits<std::uint32_t>::max()));
}

std::optional<protocol::Rgb> resolveColor(const GhosttyStyleColor& color, const Palette& palette)
{
    switch (color.tag) {
    case GHOSTTY_STYLE_COLOR_PALETTE:
        return toRgb(palette.at(color.value.palette));
    case GHOSTTY_STYLE_COLOR_RGB:
        return toRgb(color.value.rgb);
    default:
        return std::nullopt;
    }
}

// The protocol style of one cell: its SGR style (nullptr for the default)
// plus a background stored in the cell itself (e.g. erased with a colored
// background, which leaves no text).
protocol::Style cellStyle(GhosttyCell cell, const GhosttyStyle* style, const Palette& palette)
{
    protocol::Style out;

    if (style != nullptr) {
        out.fg = resolveColor(style->fg_color, palette);
        out.bg = resolveColor(style->bg_color, palette);
        out.underlineColor = resolveColor(style->underline_color, palette);
        out.flags = static_cast<std::uint16_t>(style->flags & protocol::styleflag::kAllFlags);
    }

    GhosttyCellContentTag tag = GHOSTTY_CELL_CONTENT_CODEPOINT;
    ghostty_cell_get(cell, GHOSTTY_CELL_DATA_CONTENT_TAG, &tag);

    if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_PALETTE) {
        GhosttyColorPaletteIndex index = 0;

        if (ghostty_cell_get(cell, GHOSTTY_CELL_DATA_COLOR_PALETTE, &index) == GHOSTTY_SUCCESS) {
            out.bg = toRgb(palette.at(index));
        }
    } else if (tag == GHOSTTY_CELL_CONTENT_BG_COLOR_RGB) {
        GhosttyColorRgb rgb{};

        if (ghostty_cell_get(cell, GHOSTTY_CELL_DATA_COLOR_RGB, &rgb) == GHOSTTY_SUCCESS) {
            out.bg = toRgb(rgb);
        }
    }

    return out;
}

// Appends codepoints as UTF-16. Values that aren't scalar values become U+FFFD.
void appendCodepoints(QString& out, std::span<const std::uint32_t> codepoints)
{
    for (const std::uint32_t codepoint : codepoints) {
        const bool valid = codepoint <= 0x10FFFF && (codepoint < 0xD800 || codepoint > 0xDFFF);
        out.append(QChar::fromUcs4(valid ? static_cast<char32_t>(codepoint) : U'�'));
    }
}

// The render state fills iterator handles through a `void*` out parameter.
template <typename Handle>
void* handleOut(Handle& handle)
{
    return static_cast<void*>(&handle);
}

// A row a client numbered before `now - clientDropped` more rows went off the
// top of the scrollback, in today's numbering. Nullopt if the row itself
// went, or if the client's counter is ahead (the counter only grows: that
// is another numbering).
std::optional<std::uint32_t> currentRow(std::uint32_t row, std::uint64_t now, std::uint64_t clientDropped)
{
    if (clientDropped > now || row < now - clientDropped) {
        return std::nullopt;
    }

    return static_cast<std::uint32_t>(row - (now - clientDropped));
}

GhosttyCellWide cellWide(GhosttyCell cell)
{
    GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
    ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
    return wide;
}

// Deduplicates the styles of one message into its style table.
class StyleTable {
public:
    explicit StyleTable(std::vector<protocol::Style>& styles)
        : m_styles(styles)
    {
    }

    std::uint16_t indexOf(const protocol::Style& style)
    {
        // Neighboring cells usually share a style.
        if (m_last && *m_last == style) {
            return m_lastIndex;
        }

        const Key key = keyOf(style);
        auto found = m_index.find(key);

        if (found == m_index.end()) {
            // The index is a u16. A screen with more distinct styles than that
            // (only possible on huge grids) reuses the last entry.
            if (m_styles.size() > std::numeric_limits<std::uint16_t>::max()) {
                return static_cast<std::uint16_t>(m_styles.size() - 1);
            }

            m_styles.push_back(style);
            found = m_index.emplace(key, static_cast<std::uint16_t>(m_styles.size() - 1)).first;
        }

        m_last = style;
        m_lastIndex = found->second;
        return m_lastIndex;
    }

private:
    using Key = std::pair<std::uint64_t, std::uint64_t>;

    struct KeyHash {
        std::size_t operator()(const Key& key) const noexcept
        {
            return std::hash<std::uint64_t>{}((key.first * 0x9E3779B97F4A7C15ULL) ^ key.second);
        }
    };

    // Packs a color into 25 bits: a presence bit and 24 bits of RGB.
    static std::uint64_t packColor(const std::optional<protocol::Rgb>& color)
    {
        if (!color) {
            return 0;
        }

        return (std::uint64_t{1} << 24U) | (std::uint64_t{color->r} << 16U) | (std::uint64_t{color->g} << 8U) | color->b;
    }

    static Key keyOf(const protocol::Style& style)
    {
        return Key{
            packColor(style.fg) | (packColor(style.bg) << 25U),
            packColor(style.underlineColor) | (std::uint64_t{style.flags} << 25U),
        };
    }

    std::vector<protocol::Style>& m_styles;
    std::unordered_map<Key, std::uint16_t, KeyHash> m_index;
    std::optional<protocol::Style> m_last;
    std::uint16_t m_lastIndex = 0;
};

// Turns one row's cells, fed left to right, into runs. Blank cells in the
// default style are left out (the client draws uncovered cells blank), except
// between two cells of a default-style run, where they stay as spaces so the
// run isn't split.
class RowBuilder {
public:
    explicit RowBuilder(protocol::Line& line)
        : m_line(line)
    {
    }

    void add(std::uint16_t x, QStringView text, std::uint8_t width, std::uint16_t style, bool defaultStyle)
    {
        const bool blank = text.isEmpty() || text == u" ";

        if (blank && defaultStyle && width == 1) {
            ++m_blanks;
            return;
        }

        const bool continues = m_open && m_run.style == style && m_run.width == width;

        if (continues && m_blanks > 0 && defaultStyle && width == 1 && m_run.x + m_run.columns() + m_blanks == x) {
            for (int i = 0; i < m_blanks; ++i) {
                m_run.appendCell(u" ");
            }
        }

        m_blanks = 0;

        if (continues && m_run.x + m_run.columns() == x) {
            m_run.appendCell(text);
            return;
        }

        finish();
        m_open = true;
        m_run.x = x;
        m_run.style = style;
        m_run.width = width;
        m_run.appendCell(text);
    }

    // Emits the open run; trailing blanks are dropped.
    void finish()
    {
        if (m_open) {
            m_line.runs.push_back(std::exchange(m_run, protocol::Run{}));
            m_open = false;
        }

        m_blanks = 0;
    }

private:
    protocol::Line& m_line;

    // The run being built, valid while m_open. (Not a std::optional: GCC
    // reports false maybe-uninitialized warnings for optional<Run>.)
    protocol::Run m_run;
    bool m_open = false;

    int m_blanks = 0;
};
} // namespace

struct VtTerminal::Impl {
    VtCallbacks callbacks;
    GhosttyTerminal terminal = nullptr;
    GhosttyFormatter formatter = nullptr;
    QByteArray xtversion = QByteArrayLiteral("matute " MATUTE_VERSION);

    // Render snapshot and the reusable iterators that read it.
    GhosttyRenderState renderState = nullptr;
    GhosttyRenderStateRowIterator rowIterator = nullptr;
    GhosttyRenderStateRowCells rowCells = nullptr;

    // Scratch buffer for one cell's text.
    QString cellText;

    // Input encoders and the reusable events they encode.
    GhosttyKeyEncoder keyEncoder = nullptr;
    GhosttyKeyEvent keyEvent = nullptr;
    GhosttyMouseEncoder mouseEncoder = nullptr;
    GhosttyMouseEvent mouseEvent = nullptr;

    // Follows the top row of the primary screen's active area to count the
    // rows dropped off the top of the scrollback (see updateHistoryDropped()).
    GhosttyTrackedGridRef historyAnchor = nullptr;
    std::uint32_t anchorY = 0;
    std::uint64_t historyDropped = 0;

    // Cell size in device pixels from the last resize (0 = unknown, e.g. a
    // pane sized by matutectl); answers size reports.
    std::uint32_t cellWidth = 0;
    std::uint32_t cellHeight = 0;

    // Set while a resize with an unknown cell size runs, to drop the mode 2048
    // report libghostty would send with zero pixel sizes.
    bool dropPtyWrites = false;

    // The command line the shell reported for the command it ran last (OSC
    // 133 C with a cmdline); empty when it sent none.
    QString lastCommandLine;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;

    ~Impl()
    {
        ghostty_tracked_grid_ref_free(historyAnchor);
        ghostty_mouse_event_free(mouseEvent);
        ghostty_mouse_encoder_free(mouseEncoder);
        ghostty_key_event_free(keyEvent);
        ghostty_key_encoder_free(keyEncoder);
        ghostty_render_state_row_cells_free(rowCells);
        ghostty_render_state_row_iterator_free(rowIterator);
        ghostty_render_state_free(renderState);
        ghostty_formatter_free(formatter);
        ghostty_terminal_free(terminal);
    }

    // The userdata pointer we registered is always an Impl.
    static Impl& from(void* userdata)
    {
        return *static_cast<Impl*>(userdata);
    }

    static void onWritePty(GhosttyTerminal /*terminal*/, void* userdata, const uint8_t* data, size_t len)
    {
        Impl& self = from(userdata);

        if (!self.dropPtyWrites && self.callbacks.writeToPty && data != nullptr && len > 0) {
            self.callbacks.writeToPty(QByteArrayView(data, static_cast<qsizetype>(len)));
        }
    }

    // The events that only say something happened (bell, title, pwd): runs
    // the VtCallbacks member `Callback`, if set.
    template <auto Callback>
    static void onEvent(GhosttyTerminal /*terminal*/, void* userdata)
    {
        Impl& self = from(userdata);

        if (self.callbacks.*Callback) {
            (self.callbacks.*Callback)();
        }
    }

    // XTWINOPS size queries (CSI 14/16/18/19 t) and the in-band size report
    // sent when a program enables mode 2048. Programs that read SGR-Pixels
    // mouse reports (Textual) need the cell size from these to map pointer
    // positions to cells. Suppressed while the cell size is unknown, since a
    // zero pixel size would make them divide by zero.
    static bool onSize(GhosttyTerminal /*terminal*/, void* userdata, GhosttySizeReportSize* outSize)
    {
        const Impl& self = from(userdata);

        if (outSize == nullptr || self.cellWidth == 0 || self.cellHeight == 0) {
            return false;
        }

        outSize->rows = self.get<std::uint16_t>(GHOSTTY_TERMINAL_DATA_ROWS, 0);
        outSize->columns = self.get<std::uint16_t>(GHOSTTY_TERMINAL_DATA_COLS, 0);
        outSize->cell_width = self.cellWidth;
        outSize->cell_height = self.cellHeight;
        return outSize->rows > 0 && outSize->columns > 0;
    }

    static GhosttyString onXtversion(GhosttyTerminal /*terminal*/, void* userdata)
    {
        const Impl& self = from(userdata);

        return GhosttyString{
            reinterpret_cast<const uint8_t*>(self.xtversion.constData()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
            static_cast<size_t>(self.xtversion.size()),
        };
    }

    static void onDesktopNotification(
        GhosttyTerminal /*terminal*/,
        void* userdata,
        const GhosttyTerminalDesktopNotification* notification
    )
    {
        Impl& self = from(userdata);

        if (self.callbacks.desktopNotification && notification != nullptr) {
            self.callbacks.desktopNotification(toQString(notification->title), toQString(notification->body));
        }
    }

    // OSC 52 (and similar) writes: forward the first text representation.
    // One past kMaxClipboardBytes is refused before it is copied: OSC 52
    // carries up to 6 MiB, and the text would go on to the GUI in one frame.
    static void onClipboardWrite(GhosttyTerminal /*terminal*/, void* userdata, const GhosttyClipboardWrite* write)
    {
        Impl& self = from(userdata);
        GhosttyClipboardWriteReply reply = GHOSTTY_INIT_SIZED(GhosttyClipboardWriteReply);
        reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_UNSUPPORTED;

        if (write == nullptr) {
            return;
        }

        if (self.callbacks.clipboardWrite && write->contents_len > 0 && write->contents != nullptr) {
            const auto contents = std::span(write->contents, write->contents_len);

            for (const GhosttyClipboardContent& content : contents) {
                if (content.data.len > kMaxClipboardBytes) {
                    reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_DENIED;
                    continue;
                }

                if (toQString(content.mime).startsWith(QLatin1String("text/"))) {
                    const bool primary = write->location != GHOSTTY_CLIPBOARD_LOCATION_STANDARD;
                    self.callbacks.clipboardWrite(primary, toQString(content.data));
                    reply.result = GHOSTTY_CLIPBOARD_WRITE_RESULT_SUCCESS;
                    break;
                }
            }
        }

        if (write->reply != nullptr) {
            write->reply(write, &reply);
        }
    }

    static void onProgramStatus(GhosttyTerminal /*terminal*/, void* userdata, const GhosttyTerminalProgramStatus* report)
    {
        Impl& self = from(userdata);

        if (!self.callbacks.programStatus || report == nullptr) {
            return;
        }

        ProgramStatusReport out;

        switch (report->state) {
        case GHOSTTY_PROGRAM_STATUS_STATE_IDLE:
            out.state = ProgramStatusReport::State::Idle;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_WORKING:
            out.state = ProgramStatusReport::State::Working;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_DONE:
            out.state = ProgramStatusReport::State::Done;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_BLOCKED:
            out.state = ProgramStatusReport::State::Blocked;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_ERROR:
            out.state = ProgramStatusReport::State::Error;
            break;
        case GHOSTTY_PROGRAM_STATUS_STATE_CLEAR:
            out.state = ProgramStatusReport::State::Clear;
            break;
        default:
            return;
        }

        switch (report->kind) {
        case GHOSTTY_PROGRAM_STATUS_KIND_PERMISSION:
            out.kind = ProgramStatusReport::Kind::Permission;
            break;
        case GHOSTTY_PROGRAM_STATUS_KIND_QUESTION:
            out.kind = ProgramStatusReport::Kind::Question;
            break;
        case GHOSTTY_PROGRAM_STATUS_KIND_AUTH:
            out.kind = ProgramStatusReport::Kind::Auth;
            break;
        default:
            break;
        }

        out.id = toQString(report->id);
        out.app = toQString(report->app);
        out.message = toQString(report->message);
        self.callbacks.programStatus(out);
    }

    static void onSemanticPrompt(GhosttyTerminal /*terminal*/, void* userdata, const GhosttyTerminalSemanticPrompt* event)
    {
        Impl& self = from(userdata);

        if (event == nullptr) {
            return;
        }

        // Kept for commandText(): shells that don't mark the typed input on
        // the screen may still say what they are about to run.
        if (event->kind == GHOSTTY_SEMANTIC_PROMPT_OUTPUT_START) {
            self.lastCommandLine = toQString(event->command);
        }

        if (self.callbacks.promptStart && event->kind == GHOSTTY_SEMANTIC_PROMPT_PROMPT_START && event->prompt_kind == GHOSTTY_SEMANTIC_PROMPT_PROMPT_PRIMARY) {
            self.callbacks.promptStart();
        }
    }

    static void onRenderHold(GhosttyTerminal /*terminal*/, void* userdata, bool held)
    {
        Impl& self = from(userdata);

        if (self.callbacks.renderHold) {
            self.callbacks.renderHold(held);
        }
    }

    static void onReset(GhosttyTerminal /*terminal*/, void* userdata)
    {
        Impl& self = from(userdata);

        if (self.callbacks.fullReset) {
            self.callbacks.fullReset();
        }
    }

    // Paste reader: hands the one text representation (a QByteArray) to the writer.
    static bool onReadPaste(void* userdata, GhosttyString /*mime*/, GhosttyWriter writer)
    {
        const auto* bytes = static_cast<const QByteArray*>(userdata);

        return writer.write(
            writer.userdata,
            reinterpret_cast<const uint8_t*>(bytes->constData()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
            static_cast<size_t>(bytes->size())
        );
    }

    // What format() does with output past its limit.
    enum class Overflow {
        // Stops the formatter: no text at all.
        Fail,

        // Keeps the end, as much as the limit holds.
        KeepEnd,
    };

    // Where the formatter's output goes, up to a limit.
    struct FormatSink {
        QByteArray out;
        qsizetype limit = 0;
        Overflow overflow = Overflow::Fail;
        bool over = false;
    };

    static bool onWriter(void* userdata, const uint8_t* data, size_t len)
    {
        auto& sink = *static_cast<FormatSink*>(userdata);
        sink.out.append(QByteArrayView(data, static_cast<qsizetype>(len)));

        if (sink.out.size() <= sink.limit) {
            return true;
        }

        sink.over = true;

        // False stops the formatter (the library takes it as a failed write).
        if (sink.overflow == Overflow::Fail) {
            return false;
        }

        // Only the end is kept: the front goes once it is as long as that,
        // so the buffer stays within twice the limit at little cost.
        if (sink.out.size() - sink.limit > sink.limit) {
            sink.out.remove(0, sink.out.size() - sink.limit);
        }

        return true;
    }

    // Runs the formatter into a byte array of at most maxBytes; std::nullopt
    // when the text is longer and `overflow` says to fail. A whole scrollback
    // can be hundreds of MiB: the limit stops it while it is produced.
    [[nodiscard]] std::optional<QByteArray> format(
        qsizetype maxBytes = std::numeric_limits<qsizetype>::max(),
        Overflow overflow = Overflow::Fail
    ) const
    {
        FormatSink sink{.out = {}, .limit = maxBytes, .overflow = overflow};
        GhosttyWriter writer{};
        writer.write = &Impl::onWriter;
        writer.userdata = &sink;
        const GhosttyResult result = ghostty_formatter_format(formatter, writer);

        if (sink.over && overflow == Overflow::Fail) {
            return std::nullopt;
        }

        if (result != GHOSTTY_SUCCESS) {
            qCWarning(lcDaemon) << "formatter failed";
        }

        if (sink.over) {
            sink.out.remove(0, sink.out.size() - maxBytes);

            // Not from the middle of a UTF-8 sequence: skip continuation bytes.
            qsizetype start = 0;

            while (start < sink.out.size() && (static_cast<std::uint8_t>(sink.out.at(start)) & 0xC0U) == 0x80U) {
                ++start;
            }

            sink.out.remove(0, start);
        }

        return std::move(sink.out);
    }

    // Formats the given selection (nullptr: everything) as plain text. Soft
    // wraps are joined, except in a rectangle, where every row is its own
    // line. maxBytes and overflow as in format().
    [[nodiscard]] std::optional<QString> formatSelection(
        const GhosttySelection* selection,
        qsizetype maxBytes = std::numeric_limits<qsizetype>::max(),
        Overflow overflow = Overflow::Fail
    ) const
    {
        const bool unwrap = selection == nullptr || !selection->rectangle;
        const bool restoreUnwrap = true;
        ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);
        ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_SELECTION, selection);
        const std::optional<QByteArray> bytes = format(maxBytes, overflow);
        ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_SELECTION, nullptr);
        ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_UNWRAP, &restoreUnwrap);

        return bytes.transform([](const QByteArray& text) {
            return QString::fromUtf8(text);
        });
    }

    [[nodiscard]] bool gridRef(GhosttyPointTag tag, std::uint16_t x, std::uint32_t y, GhosttyGridRef& out) const
    {
        GhosttyPoint point{};
        point.tag = tag;
        point.value.coordinate = GhosttyPointCoordinate{x, y};
        return ghostty_terminal_grid_ref(terminal, point, &out) == GHOSTTY_SUCCESS;
    }

    // The ref of cell (0, y) on the screen, for cellRef() to step along the
    // row. A lookup by screen row walks the scrollback's page list from the
    // top; one per cell over a long scrollback holds the daemon's loop for
    // seconds, this takes two per row. The library resolves (x, y) as the
    // row's ref with x set to the column, so cellRef() does the same, once
    // the row's last column was found on that same row (a page an unfinished
    // reflow left narrower has no such cells). std::nullopt otherwise: then
    // cellRef() looks each cell up.
    [[nodiscard]] std::optional<GhosttyGridRef> rowRef(std::uint32_t y, std::uint16_t width) const
    {
        GhosttyGridRef first{};
        GhosttyGridRef last{};

        if (width == 0 || !gridRef(GHOSTTY_POINT_TAG_SCREEN, 0, y, first) || !gridRef(GHOSTTY_POINT_TAG_SCREEN, width - 1, y, last)) {
            return std::nullopt;
        }

        if (first.node != last.node || first.y != last.y || first.x != 0 || last.x != width - 1) {
            return std::nullopt;
        }

        return first;
    }

    // Cell x (below the width rowRef() was given) of screen row y.
    [[nodiscard]] bool cellRef(const std::optional<GhosttyGridRef>& row, std::uint16_t x, std::uint32_t y, GhosttyGridRef& out) const
    {
        if (!row) {
            return gridRef(GHOSTTY_POINT_TAG_SCREEN, x, y, out);
        }

        out = *row;
        out.x = x;
        return true;
    }

    template <typename T>
    T renderGet(GhosttyRenderStateData data, T fallback) const
    {
        T value = fallback;

        if (ghostty_render_state_get(renderState, data, &value) != GHOSTTY_SUCCESS) {
            return fallback;
        }

        return value;
    }

    [[nodiscard]] protocol::Modes modes() const
    {
        protocol::Modes out;
        out.mouseTracking = get<bool>(GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, false);

        if (modeEnabled(GHOSTTY_MODE_MOUSE_EVENT_ANY)) {
            out.mouseMotion = protocol::MouseMotion::Any;
        } else if (modeEnabled(GHOSTTY_MODE_MOUSE_EVENT_BUTTON)) {
            out.mouseMotion = protocol::MouseMotion::Drag;
        }

        const auto screen = get<GhosttyTerminalScreen>(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY);
        out.altScreen = screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
        out.focusReporting = modeEnabled(GHOSTTY_MODE_FOCUS_EVENT);
        out.bracketedPaste = modeEnabled(GHOSTTY_MODE_BRACKETED_PASTE);
        out.altScroll = modeEnabled(GHOSTTY_MODE_MOUSE_ALTERNATE_SCROLL);
        return out;
    }

    // Cursor of the latest snapshot, clamped to the grid.
    [[nodiscard]] protocol::Cursor cursor(std::uint16_t cols, std::uint16_t rows) const
    {
        GhosttyRenderStateCursor state = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
        protocol::Cursor out;

        if (ghostty_render_state_get(renderState, GHOSTTY_RENDER_STATE_DATA_CURSOR, &state) != GHOSTTY_SUCCESS) {
            out.inViewport = false;
            return out;
        }

        out.visible = state.visible;
        out.blink = state.blinking;

        switch (state.visual_style) {
        case GHOSTTY_CURSOR_STYLE_BAR:
            out.style = protocol::CursorStyle::Bar;
            break;
        case GHOSTTY_CURSOR_STYLE_UNDERLINE:
            out.style = protocol::CursorStyle::Underline;
            break;
        case GHOSTTY_CURSOR_STYLE_BLOCK_HOLLOW:
            out.style = protocol::CursorStyle::BlockHollow;
            break;
        default:
            out.style = protocol::CursorStyle::Block;
            break;
        }

        out.inViewport = state.viewport_has_value && cols > 0 && rows > 0;

        if (!out.inViewport) {
            return out;
        }

        std::uint16_t x = std::min<std::uint16_t>(state.viewport_x, cols - 1);
        const std::uint16_t y = std::min<std::uint16_t>(state.viewport_y, rows - 1);

        // On the right half of a wide character: report its first cell.
        if (state.wide_tail && x > 0) {
            --x;
        }

        GhosttyGridRef ref{};
        GhosttyCell cell = 0;

        if (gridRef(GHOSTTY_POINT_TAG_VIEWPORT, x, y, ref) && ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS) {
            out.wide = cellWide(cell) == GHOSTTY_CELL_WIDE_WIDE;
        }

        out.x = x;
        out.y = y;
        return out;
    }

    // Reads the snapshot row the row iterator is on.
    void readSnapshotRow(protocol::Line& line, std::uint16_t cols, const Palette& palette, StyleTable& styles)
    {
        GhosttyRow row = 0;

        if (ghostty_render_state_row_get(rowIterator, GHOSTTY_RENDER_STATE_ROW_DATA_RAW, &row) == GHOSTTY_SUCCESS) {
            bool wrapped = false;
            ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wrapped);
            line.wrapped = wrapped;
        }

        if (ghostty_render_state_row_get(rowIterator, GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, handleOut(rowCells)) != GHOSTTY_SUCCESS) {
            return;
        }

        RowBuilder builder(line);
        std::array<std::uint32_t, kMaxGraphemeCodepoints> codepoints{};
        std::uint16_t x = 0;

        while (x < cols && ghostty_render_state_row_cells_next(rowCells)) {
            const std::uint16_t column = x++;
            GhosttyCell cell = 0;
            ghostty_render_state_row_cells_get(rowCells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &cell);
            const GhosttyCellWide wide = cellWide(cell);

            // The right half of a wide character is covered by its first cell.
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL) {
                continue;
            }

            // OUT_OF_SPACE still fills the buffer with the first codepoints.
            GhosttyCodepointBuffer graphemes{codepoints.data(), codepoints.size(), 0};
            const GhosttyResult read = ghostty_render_state_row_cells_get(rowCells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &graphemes);
            const std::size_t length = read == GHOSTTY_SUCCESS || read == GHOSTTY_OUT_OF_SPACE ? std::min(graphemes.len, codepoints.size()) : 0;
            bool styled = false;
            ghostty_render_state_row_cells_get(rowCells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_HAS_STYLING, &styled);
            GhosttyStyle style{};
            const bool hasStyle = styled && ghostty_render_state_row_cells_get(rowCells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &style) == GHOSTTY_SUCCESS;
            const protocol::Style resolved = cellStyle(cell, hasStyle ? &style : nullptr, palette);
            const std::uint8_t width = wide == GHOSTTY_CELL_WIDE_WIDE && column + 1 < cols ? 2 : 1;
            cellText.resize(0);
            appendCodepoints(cellText, std::span(codepoints).first(length));
            builder.add(column, cellText, width, styles.indexOf(resolved), resolved == protocol::Style{});
        }

        builder.finish();
    }

    bool setOption(GhosttyTerminalOption option, const void* value) const
    {
        const GhosttyResult result = ghostty_terminal_set(terminal, option, value);

        if (result != GHOSTTY_SUCCESS) {
            qCWarning(lcDaemon) << "ghostty_terminal_set failed for option" << static_cast<int>(option) << "result" << static_cast<int>(result);
            return false;
        }

        return true;
    }

    template <typename T>
    T get(GhosttyTerminalData data, T fallback) const
    {
        T value = fallback;

        if (ghostty_terminal_get(terminal, data, &value) != GHOSTTY_SUCCESS) {
            return fallback;
        }

        return value;
    }

    // Brings historyDropped up to date. The anchor sits on the top row of the
    // active area; when the scrollback is full, old rows are pruned and the
    // anchor's screen row number falls by as many (clearing the scrollback
    // counts the same way). An anchor that was pruned itself (more output
    // than the whole buffer since the last call) means an unknown number:
    // count at least every row there was, so clients drop all of their
    // cached history.
    //
    // Not the bottom row: a tracked ref keeps its row alive, and a blank
    // bottom row that can't be trimmed makes a shrinking resize push the
    // screen's text into the scrollback instead.
    std::uint64_t updateHistoryDropped()
    {
        // The alternate screen has no scrollback; the anchor stays on the primary.
        const auto screen = get<GhosttyTerminalScreen>(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY);
        const auto total = clampToU32(get<std::size_t>(GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, 0));

        if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY || total == 0) {
            return historyDropped;
        }

        if (historyAnchor != nullptr) {
            GhosttyPointCoordinate now{};

            if (ghostty_tracked_grid_ref_point(historyAnchor, GHOSTTY_POINT_TAG_SCREEN, &now) == GHOSTTY_SUCCESS) {
                historyDropped += anchorY > now.y ? anchorY - now.y : 0;
                anchorY = now.y;
            } else {
                historyDropped += std::max<std::uint64_t>(std::uint64_t{anchorY} + 1, total);
                anchorY = 0;
            }
        }

        // Re-anchor on the active area's top row. On failure the old anchor
        // (and anchorY, its current row) stay valid for the next call.
        const auto history = std::min(clampToU32(get<std::size_t>(GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, 0)), total - 1);
        GhosttyPoint top{};
        top.tag = GHOSTTY_POINT_TAG_SCREEN;
        top.value.coordinate = GhosttyPointCoordinate{0, history};

        const GhosttyResult anchored = historyAnchor == nullptr ? ghostty_terminal_grid_ref_track(terminal, top, &historyAnchor)
                                                                : ghostty_tracked_grid_ref_set(historyAnchor, terminal, top);

        if (anchored == GHOSTTY_SUCCESS) {
            anchorY = history;
        }

        return historyDropped;
    }

    // The OSC 133 mark of a screen row: a prompt's first line, a line it
    // continues on, or none (also outside the screen).
    [[nodiscard]] GhosttyRowSemanticPrompt promptMark(std::uint32_t y) const
    {
        GhosttyGridRef ref{};
        GhosttyRow row = 0;
        GhosttyRowSemanticPrompt mark = GHOSTTY_ROW_SEMANTIC_NONE;

        if (!gridRef(GHOSTTY_POINT_TAG_SCREEN, 0, y, ref) || ghostty_grid_ref_row(&ref, &row) != GHOSTTY_SUCCESS
            || ghostty_row_get(row, GHOSTTY_ROW_DATA_SEMANTIC_PROMPT, &mark) != GHOSTTY_SUCCESS) {
            return GHOSTTY_ROW_SEMANTIC_NONE;
        }

        return mark;
    }

    // True if a soft wrap continues screen row y on the next row.
    [[nodiscard]] bool rowWraps(std::uint32_t y) const
    {
        GhosttyGridRef ref{};
        GhosttyRow row = 0;
        bool wraps = false;

        return gridRef(GHOSTTY_POINT_TAG_SCREEN, 0, y, ref) && ghostty_grid_ref_row(&ref, &row) == GHOSTTY_SUCCESS
            && ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wraps) == GHOSTTY_SUCCESS && wraps;
    }

    // True for a cell the shell marked as typed input (OSC 133 B).
    [[nodiscard]] static bool isInputCell(const GhosttyGridRef& ref)
    {
        GhosttyCell cell = 0;
        GhosttyCellSemanticContent content = GHOSTTY_CELL_SEMANTIC_OUTPUT;

        return ghostty_grid_ref_cell(&ref, &cell) == GHOSTTY_SUCCESS
            && ghostty_cell_get(cell, GHOSTTY_CELL_DATA_SEMANTIC_CONTENT, &content) == GHOSTTY_SUCCESS && content == GHOSTTY_CELL_SEMANTIC_INPUT;
    }

    // The last row at or above y where a prompt starts. Every row read is a
    // lookup through the scrollback, and without OSC 133 marks no row ever
    // matches: past kSearchBudgetMs it gives up and says there is none.
    [[nodiscard]] std::optional<std::uint32_t> promptAtOrAbove(std::uint32_t y) const
    {
        QElapsedTimer clock;
        clock.start();

        for (std::uint32_t row = y;; --row) {
            if (promptMark(row) == GHOSTTY_ROW_SEMANTIC_PROMPT) {
                return row;
            }

            if (row == 0 || clock.elapsed() >= kSearchBudgetMs) {
                return std::nullopt;
            }
        }
    }

    // The first row below y (and above `total`) where a prompt starts; gives
    // up as promptAtOrAbove() does.
    [[nodiscard]] std::optional<std::uint32_t> promptBelow(std::uint32_t y, std::uint32_t total) const
    {
        QElapsedTimer clock;
        clock.start();

        for (std::uint32_t row = y + 1; row < total && clock.elapsed() < kSearchBudgetMs; ++row) {
            if (promptMark(row) == GHOSTTY_ROW_SEMANTIC_PROMPT) {
                return row;
            }
        }

        return std::nullopt;
    }

    // What was typed at the prompt starting on row `prompt`: the input cells
    // of that row and of the rows the prompt continues on (before `end`),
    // one line per row unless a soft wrap joins them.
    [[nodiscard]] QString typedCommand(std::uint32_t prompt, std::uint32_t end, std::uint16_t width) const
    {
        QString text;
        bool joined = true;

        for (std::uint32_t y = prompt; y < end && (y == prompt || promptMark(y) == GHOSTTY_ROW_SEMANTIC_PROMPT_CONTINUATION); ++y) {
            std::optional<std::uint16_t> first;
            std::uint16_t last = 0;
            const std::optional<GhosttyGridRef> row = rowRef(y, width);

            for (std::uint16_t x = 0; x < width; ++x) {
                GhosttyGridRef ref{};

                if (cellRef(row, x, y, ref) && isInputCell(ref)) {
                    first = first.value_or(x);
                    last = x;
                }
            }

            GhosttySelection selection{};
            const bool wraps = rowWraps(y);

            if (first && gridRef(GHOSTTY_POINT_TAG_SCREEN, *first, y, selection.start) && gridRef(GHOSTTY_POINT_TAG_SCREEN, last, y, selection.end)) {
                QString line = formatSelection(&selection).value_or(QString());

                // A right prompt (fish) is drawn after the input started, so
                // it counts as input too: text that ends at the row's edge
                // without wrapping, set off from the command by blanks.
                if (!wraps && last + 2 >= width) {
                    line.truncate(std::max<qsizetype>(line.lastIndexOf(QLatin1String("  ")), 0));
                }

                while (line.endsWith(QLatin1Char(' '))) {
                    line.chop(1);
                }

                text += (joined || text.isEmpty() ? QString() : QStringLiteral("\n")) + line;
            }

            joined = wraps;
        }

        return text;
    }

    // What the command of the prompt on row `prompt` printed: the library's
    // own output selection, asked for at the first cell before `end` that
    // counts as output (the blank end of the prompt's line will do).
    [[nodiscard]] QString commandOutput(std::uint32_t prompt, std::uint32_t end, std::uint16_t width) const
    {
        // The output starts right after the prompt's lines; a prompt with
        // more lines than this has none worth looking for.
        constexpr std::uint32_t kMaxPromptRows = 64;

        for (std::uint32_t y = prompt; y < end && y - prompt < kMaxPromptRows; ++y) {
            for (const std::uint16_t x : {static_cast<std::uint16_t>(width - 1), std::uint16_t{0}}) {
                GhosttyGridRef ref{};
                GhosttySelection selection{};

                // The end of a long output is kept: commandText() returns
                // kMaxCommandText UTF-16 units of it, at most 3 bytes each.
                if (gridRef(GHOSTTY_POINT_TAG_SCREEN, x, y, ref) && ghostty_terminal_select_output(terminal, &ref, &selection) == GHOSTTY_SUCCESS) {
                    return formatSelection(&selection, kMaxCommandText * 3, Overflow::KeepEnd).value_or(QString());
                }
            }
        }

        return {};
    }

    // The OSC 8 link target of a cell in screen coordinates; empty if it has
    // none (or lies outside the screen).
    [[nodiscard]] QByteArray hyperlinkUri(std::uint16_t x, std::uint32_t y) const
    {
        GhosttyGridRef ref{};
        return gridRef(GHOSTTY_POINT_TAG_SCREEN, x, y, ref) ? hyperlinkUri(ref) : QByteArray();
    }

    // The OSC 8 link target of a cell; empty if it has none.
    [[nodiscard]] static QByteArray hyperlinkUri(const GhosttyGridRef& ref)
    {
        // Far longer than any real link; one that is longer counts as none.
        constexpr std::size_t kMaxUriBytes = std::size_t{4} * 1024;

        GhosttyCell cell = 0;
        bool linked = false;

        if (ghostty_grid_ref_cell(&ref, &cell) != GHOSTTY_SUCCESS || ghostty_cell_get(cell, GHOSTTY_CELL_DATA_HAS_HYPERLINK, &linked) != GHOSTTY_SUCCESS
            || !linked) {
            return {};
        }

        std::array<uint8_t, kMaxUriBytes> buffer{};
        size_t length = 0;

        if (ghostty_grid_ref_hyperlink_uri(&ref, buffer.data(), buffer.size(), &length) != GHOSTTY_SUCCESS || length > buffer.size()) {
            return {};
        }

        return QByteArray(QByteArrayView(buffer.data(), static_cast<qsizetype>(length)));
    }

    [[nodiscard]] bool modeEnabled(GhosttyMode mode) const
    {
        GhosttyTerminalModeConfig config{};
        config.mode = mode;

        if (ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_MODE, &config) != GHOSTTY_SUCCESS) {
            return false;
        }

        return config.value;
    }
};

VtTerminal::VtTerminal(VtCallbacks callbacks)
    : m_impl(std::make_unique<Impl>())
{
    m_impl->callbacks = std::move(callbacks);
}

VtTerminal::~VtTerminal() = default;

std::expected<std::unique_ptr<VtTerminal>, QString> VtTerminal::create(
    std::uint16_t cols,
    std::uint16_t rows,
    VtCallbacks callbacks,
    std::size_t scrollbackLines,
    std::size_t scrollbackBytes
)
{
    // make_unique can't reach the private constructor.
    std::unique_ptr<VtTerminal> vt(new VtTerminal(std::move(callbacks)));
    Impl& impl = *vt->m_impl;

    if (ghostty_terminal_new(nullptr, &impl.terminal, cols, rows) != GHOSTTY_SUCCESS) {
        return std::unexpected(QStringLiteral("ghostty_terminal_new failed"));
    }

    // Scrollback in lines, with a byte ceiling well above what the usual
    // settings use (the library's own default is only 10,000 bytes); the
    // first limit reached wins.
    const std::size_t maxLines = scrollbackLines;
    const std::size_t maxBytes = scrollbackBytes;

    // Images (Kitty graphics) are out of scope for v1; 0 disables the protocol.
    const std::uint64_t imageLimit = 0;

    const std::size_t clipboardLimit = kMaxClipboardBytes;
    const QByteArray terminfo = QByteArrayLiteral("xterm-256color");

    const GhosttyString terminfoName{
        reinterpret_cast<const uint8_t*>(terminfo.constData()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
        static_cast<size_t>(terminfo.size()),
    };

    const bool ok = impl.setOption(GHOSTTY_TERMINAL_OPT_USERDATA, &impl)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &maxLines)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES, &maxBytes)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_KITTY_IMAGE_STORAGE_LIMIT, &imageLimit)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_TERMINFO_NAME, &terminfoName)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_WRITE_PTY, callbackPointer(&Guarded<&Impl::onWritePty>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_BELL, callbackPointer(&Guarded<&Impl::onEvent<&VtCallbacks::bell>>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_TITLE_CHANGED, callbackPointer(&Guarded<&Impl::onEvent<&VtCallbacks::titleChanged>>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_PWD_CHANGED, callbackPointer(&Guarded<&Impl::onEvent<&VtCallbacks::pwdChanged>>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_XTVERSION, callbackPointer(&Guarded<&Impl::onXtversion>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SIZE, callbackPointer(&Guarded<&Impl::onSize>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_DESKTOP_NOTIFICATION, callbackPointer(&Guarded<&Impl::onDesktopNotification>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE, callbackPointer(&Guarded<&Impl::onClipboardWrite>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_CLIPBOARD_WRITE_MAX_BYTES, &clipboardLimit)
        && impl.setOption(GHOSTTY_TERMINAL_OPT_PROGRAM_STATUS, callbackPointer(&Guarded<&Impl::onProgramStatus>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_SEMANTIC_PROMPT, callbackPointer(&Guarded<&Impl::onSemanticPrompt>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_RENDER_HOLD, callbackPointer(&Guarded<&Impl::onRenderHold>::call))
        && impl.setOption(GHOSTTY_TERMINAL_OPT_RESET, callbackPointer(&Guarded<&Impl::onReset>::call));

    // OSC 52 reads are denied by never installing GHOSTTY_TERMINAL_OPT_CLIPBOARD_READ.

    if (!ok) {
        return std::unexpected(QStringLiteral("configuring the terminal failed"));
    }

    if (ghostty_formatter_terminal_new(nullptr, &impl.formatter, impl.terminal) != GHOSTTY_SUCCESS) {
        return std::unexpected(QStringLiteral("ghostty_formatter_terminal_new failed"));
    }

    const bool unwrap = true;
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);

    const bool rendering = ghostty_render_state_new(nullptr, &impl.renderState) == GHOSTTY_SUCCESS
        && ghostty_render_state_row_iterator_new(nullptr, &impl.rowIterator) == GHOSTTY_SUCCESS
        && ghostty_render_state_row_cells_new(nullptr, &impl.rowCells) == GHOSTTY_SUCCESS;

    if (!rendering) {
        return std::unexpected(QStringLiteral("creating the render state failed"));
    }

    const bool encoders = ghostty_key_encoder_new(nullptr, &impl.keyEncoder) == GHOSTTY_SUCCESS
        && ghostty_key_event_new(nullptr, &impl.keyEvent) == GHOSTTY_SUCCESS
        && ghostty_mouse_encoder_new(nullptr, &impl.mouseEncoder) == GHOSTTY_SUCCESS
        && ghostty_mouse_event_new(nullptr, &impl.mouseEvent) == GHOSTTY_SUCCESS;

    if (!encoders) {
        return std::unexpected(QStringLiteral("creating the input encoders failed"));
    }

    return vt;
}

void VtTerminal::write(QByteArrayView bytes)
{
    if (bytes.isEmpty()) {
        return;
    }

    ghostty_terminal_vt_write(
        m_impl->terminal,
        reinterpret_cast<const uint8_t*>(bytes.data()), // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast): char bytes as uint8_t
        static_cast<size_t>(bytes.size())
    );
}

bool VtTerminal::resize(std::uint16_t cols, std::uint16_t rows, std::uint32_t cellWidth, std::uint32_t cellHeight)
{
    if (cols == 0 || rows == 0) {
        return false;
    }

    // libghostty builds the mode 2048 report sent on resize from these
    // arguments, not from onSize, so with an unknown cell size (a pane sized
    // by matutectl) it would report zero pixels; a resize writes nothing else.
    const bool known = cellWidth != 0 && cellHeight != 0;
    m_impl->dropPtyWrites = !known;
    const bool resized = ghostty_terminal_resize(m_impl->terminal, cols, rows, cellWidth, cellHeight) == GHOSTTY_SUCCESS;
    m_impl->dropPtyWrites = false;

    // Kept only once applied, so a failed resize leaves size reports as they were.
    if (resized) {
        m_impl->cellWidth = cellWidth;
        m_impl->cellHeight = cellHeight;
    }

    return resized;
}

std::uint16_t VtTerminal::cols() const
{
    return m_impl->get<std::uint16_t>(GHOSTTY_TERMINAL_DATA_COLS, 0);
}

std::uint16_t VtTerminal::rows() const
{
    return m_impl->get<std::uint16_t>(GHOSTTY_TERMINAL_DATA_ROWS, 0);
}

QString VtTerminal::title() const
{
    return toQString(m_impl->get<GhosttyString>(GHOSTTY_TERMINAL_DATA_TITLE, GhosttyString{}));
}

QString VtTerminal::rawPwd() const
{
    return toQString(m_impl->get<GhosttyString>(GHOSTTY_TERMINAL_DATA_PWD, GhosttyString{}));
}

std::optional<QString> VtTerminal::plainText(bool includeScrollback) const
{
    if (includeScrollback) {
        return m_impl->formatSelection(nullptr, kMaxFormattedText);
    }

    // Select the viewport: top-left to bottom-right cell.
    const std::uint16_t width = cols();
    const std::uint16_t height = rows();
    GhosttyPoint topLeft{};
    topLeft.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    topLeft.value.coordinate = GhosttyPointCoordinate{0, 0};
    GhosttyPoint bottomRight{};
    bottomRight.tag = GHOSTTY_POINT_TAG_VIEWPORT;

    bottomRight.value.coordinate = GhosttyPointCoordinate{
        static_cast<std::uint16_t>(width - 1),
        static_cast<std::uint32_t>(height - 1),
    };

    GhosttySelection selection{};

    if (width == 0 || height == 0
        || ghostty_terminal_grid_ref(m_impl->terminal, topLeft, &selection.start) != GHOSTTY_SUCCESS
        || ghostty_terminal_grid_ref(m_impl->terminal, bottomRight, &selection.end) != GHOSTTY_SUCCESS) {
        return QString();
    }

    return m_impl->formatSelection(&selection, kMaxFormattedText);
}

QByteArray VtTerminal::encodeFocus(bool focused) const
{
    if (!m_impl->modeEnabled(GHOSTTY_MODE_FOCUS_EVENT)) {
        return {};
    }

    std::array<uint8_t, 16> buffer{};
    size_t written = 0;
    const GhosttyFocusEvent event = focused ? GHOSTTY_FOCUS_GAINED : GHOSTTY_FOCUS_LOST;

    if (ghostty_focus_encode(event, buffer.data(), buffer.size(), &written) != GHOSTTY_SUCCESS) {
        return {};
    }

    return QByteArray(QByteArrayView(buffer.data(), static_cast<qsizetype>(written)));
}

bool ScreenDamage::empty() const
{
    return !full && std::ranges::none_of(rows, [](bool row) {
        return row;
    });
}

void ScreenDamage::clear()
{
    full = false;
    std::ranges::fill(rows, false);
}

void ScreenDamage::merge(const ScreenDamage& other)
{
    if (rows.size() != other.rows.size()) {
        rows.assign(other.rows.size(), false);
        full = true;
    }

    full = full || other.full;

    for (std::size_t y = 0; y < rows.size(); ++y) {
        if (other.rows[y]) {
            rows[y] = true;
        }
    }
}

QByteArray VtTerminal::encodeKey(const protocol::KeyInput& key)
{
    Impl& impl = *m_impl;
    ghostty_key_encoder_set_from_terminal(impl.keyEncoder, impl.terminal);
    GhosttyKeyAction action = GHOSTTY_KEY_ACTION_PRESS;

    if (key.action == protocol::KeyAction::Repeat) {
        action = GHOSTTY_KEY_ACTION_REPEAT;
    } else if (key.action == protocol::KeyAction::Release) {
        action = GHOSTTY_KEY_ACTION_RELEASE;
    }

    // The event borrows the text, so it must outlive encoding; it is
    // detached again before returning.
    const QByteArray text = key.text.toUtf8();
    ghostty_key_event_set_action(impl.keyEvent, action);
    ghostty_key_event_set_key(impl.keyEvent, keyFromCode(key.code));
    ghostty_key_event_set_mods(impl.keyEvent, key.mods);
    ghostty_key_event_set_consumed_mods(impl.keyEvent, key.consumedMods);
    ghostty_key_event_set_composing(impl.keyEvent, key.composing);
    ghostty_key_event_set_utf8(impl.keyEvent, toGhosttyString(text));
    ghostty_key_event_set_unshifted_codepoint(impl.keyEvent, key.unshifted);

    QByteArray bytes = encodeToBytes([&impl](uint8_t* buffer, size_t length, size_t* written) {
        return ghostty_key_encoder_encode(impl.keyEncoder, impl.keyEvent, buffer, length, written);
    });

    ghostty_key_event_set_utf8(impl.keyEvent, GhosttyString{});
    return bytes;
}

QByteArray VtTerminal::encodeMouse(const protocol::MouseInput& mouse, std::uint32_t cellWidth, std::uint32_t cellHeight)
{
    Impl& impl = *m_impl;

    if (!impl.get<bool>(GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING, false)) {
        return {};
    }

    // The encoder needs a cell size; a pane sized without one (matutectl)
    // reports positions as if cells were one pixel.
    const std::uint32_t width = std::max<std::uint32_t>(cellWidth, 1);
    const std::uint32_t height = std::max<std::uint32_t>(cellHeight, 1);
    ghostty_mouse_encoder_set_from_terminal(impl.mouseEncoder, impl.terminal);
    GhosttyMouseEncoderSize size = GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
    size.screen_width = cols() * width;
    size.screen_height = rows() * height;
    size.cell_width = width;
    size.cell_height = height;

    // Motion within one cell is reported once (except in SGR-Pixels mode).
    const bool trackLastCell = true;

    const bool anyPressed = mouse.buttonsDown;
    ghostty_mouse_encoder_set(impl.mouseEncoder, GHOSTTY_MOUSE_ENCODER_OPT_SIZE, &size);
    ghostty_mouse_encoder_set(impl.mouseEncoder, GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL, &trackLastCell);
    ghostty_mouse_encoder_set(impl.mouseEncoder, GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &anyPressed);
    GhosttyMouseAction action = GHOSTTY_MOUSE_ACTION_PRESS;

    if (mouse.action == protocol::MouseAction::Release) {
        action = GHOSTTY_MOUSE_ACTION_RELEASE;
    } else if (mouse.action == protocol::MouseAction::Motion) {
        action = GHOSTTY_MOUSE_ACTION_MOTION;
    }

    // Wheel steps are presses of buttons 4-7 (xterm convention).
    std::optional<GhosttyMouseButton> button;

    switch (mouse.button) {
    case protocol::MouseButton::Left:
        button = GHOSTTY_MOUSE_BUTTON_LEFT;
        break;
    case protocol::MouseButton::Middle:
        button = GHOSTTY_MOUSE_BUTTON_MIDDLE;
        break;
    case protocol::MouseButton::Right:
        button = GHOSTTY_MOUSE_BUTTON_RIGHT;
        break;
    case protocol::MouseButton::WheelUp:
        button = GHOSTTY_MOUSE_BUTTON_FOUR;
        break;
    case protocol::MouseButton::WheelDown:
        button = GHOSTTY_MOUSE_BUTTON_FIVE;
        break;
    case protocol::MouseButton::WheelLeft:
        button = GHOSTTY_MOUSE_BUTTON_SIX;
        break;
    case protocol::MouseButton::WheelRight:
        button = GHOSTTY_MOUSE_BUTTON_SEVEN;
        break;
    case protocol::MouseButton::None:
        break;
    }

    ghostty_mouse_event_set_action(impl.mouseEvent, action);

    if (button) {
        ghostty_mouse_event_set_button(impl.mouseEvent, *button);
    } else {
        ghostty_mouse_event_clear_button(impl.mouseEvent);
    }

    ghostty_mouse_event_set_mods(impl.mouseEvent, mouse.mods);
    ghostty_mouse_event_set_position(impl.mouseEvent, GhosttyMousePosition{static_cast<float>(mouse.x), static_cast<float>(mouse.y)});

    return encodeToBytes([&impl](uint8_t* buffer, size_t length, size_t* written) {
        return ghostty_mouse_encoder_encode(impl.mouseEncoder, impl.mouseEvent, buffer, length, written);
    });
}

void VtTerminal::paste(const QString& text, PasteSource source)
{
    if (text.isEmpty()) {
        return;
    }

    // Both buffers are borrowed for the duration of ghostty_terminal_paste().
    QByteArray bytes = text.toUtf8();
    const QByteArray mimeType = QByteArrayLiteral("text/plain;charset=utf-8");
    const GhosttyString mime = toGhosttyString(mimeType);
    GhosttyPaste request = GHOSTTY_INIT_SIZED(GhosttyPaste);
    request.location = source == PasteSource::Primary ? GHOSTTY_CLIPBOARD_LOCATION_PRIMARY : GHOSTTY_CLIPBOARD_LOCATION_STANDARD;
    request.source = GHOSTTY_PASTE_SOURCE_CLIPBOARD;
    request.mimes = &mime;
    request.mimes_len = 1;
    request.reader = GhosttyMimeReader{&Impl::onReadPaste, static_cast<void*>(&bytes)};

    // No unsafe-paste confirmation in v1 (docs/architecture.md §8, item 7).
    request.allow_unsafe = true;

    if (const GhosttyResult result = ghostty_terminal_paste(m_impl->terminal, &request, nullptr); result != GHOSTTY_SUCCESS) {
        qCWarning(lcDaemon) << "paste failed, result" << static_cast<int>(result);
    }
}

void VtTerminal::setTheme(const protocol::TerminalTheme& theme)
{
    Impl& impl = *m_impl;

    // Start from the built-in palette so 16-255 keep the xterm cube and grays.
    Palette palette{};

    if (ghostty_terminal_get(impl.terminal, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE_DEFAULT, palette.data()) != GHOSTTY_SUCCESS) {
        qCWarning(lcDaemon) << "reading the default palette failed";
        return;
    }

    for (std::size_t i = 0; i < theme.palette.size(); ++i) {
        palette.at(i) = toGhostty(theme.palette.at(i));
    }

    const GhosttyColorRgb foreground = toGhostty(theme.foreground);
    const GhosttyColorRgb background = toGhostty(theme.background);
    const GhosttyColorRgb cursor = toGhostty(theme.cursor);
    impl.setOption(GHOSTTY_TERMINAL_OPT_COLOR_PALETTE, palette.data());
    impl.setOption(GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND, &foreground);
    impl.setOption(GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND, &background);
    impl.setOption(GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, &cursor);
}

void VtTerminal::setDefaultCursorStyle(protocol::CursorStyle style)
{
    GhosttyCursorStyle value = GHOSTTY_CURSOR_STYLE_BLOCK;

    if (style == protocol::CursorStyle::Bar) {
        value = GHOSTTY_CURSOR_STYLE_BAR;
    } else if (style == protocol::CursorStyle::Underline) {
        value = GHOSTTY_CURSOR_STYLE_UNDERLINE;
    }

    m_impl->setOption(GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_STYLE, &value);
}

void VtTerminal::collectDamage(ScreenDamage& damage)
{
    Impl& impl = *m_impl;

    if (ghostty_render_state_update(impl.renderState, impl.terminal) != GHOSTTY_SUCCESS) {
        qCWarning(lcDaemon) << "render state update failed";
        damage.full = true;
        return;
    }

    const auto rows = impl.renderGet<std::uint16_t>(GHOSTTY_RENDER_STATE_DATA_ROWS, 0);

    // A new size invalidates every row the client has.
    if (damage.rows.size() != rows) {
        damage.rows.assign(rows, false);
        damage.full = true;
    }

    const auto dirty = impl.renderGet<GhosttyRenderStateDirty>(GHOSTTY_RENDER_STATE_DATA_DIRTY, GHOSTTY_RENDER_STATE_DIRTY_FULL);

    if (dirty == GHOSTTY_RENDER_STATE_DIRTY_FULL) {
        damage.full = true;
    } else if (dirty == GHOSTTY_RENDER_STATE_DIRTY_PARTIAL
               && ghostty_render_state_get(impl.renderState, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, handleOut(impl.rowIterator)) == GHOSTTY_SUCCESS) {
        std::uint16_t y = 0;

        while (ghostty_render_state_row_iterator_next_dirty(impl.rowIterator, &y)) {
            if (y < rows) {
                damage.rows[y] = true;
            }
        }
    }

    ghostty_render_state_clean(impl.renderState);
}

void VtTerminal::buildUpdate(const ScreenDamage& damage, protocol::ScreenUpdate& update)
{
    Impl& impl = *m_impl;
    const auto cols = impl.renderGet<std::uint16_t>(GHOSTTY_RENDER_STATE_DATA_COLS, 0);
    const auto rows = impl.renderGet<std::uint16_t>(GHOSTTY_RENDER_STATE_DATA_ROWS, 0);
    GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    ghostty_render_state_get(impl.renderState, GHOSTTY_RENDER_STATE_DATA_COLORS, &colors);
    Palette palette{};
    std::ranges::copy(colors.palette, palette.begin());
    update.full = damage.full;
    update.cols = cols;
    update.rows = rows;
    update.historyRows = clampToU32(impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, 0));
    update.historyDropped = impl.updateHistoryDropped();
    update.cursor = impl.cursor(cols, rows);
    update.modes = impl.modes();

    update.colors = protocol::ScreenColors{
        toRgb(colors.foreground),
        toRgb(colors.background),
        colors.cursor_has_value ? std::optional(toRgb(colors.cursor)) : std::nullopt,
    };

    update.styles.clear();
    update.lines.clear();

    if (ghostty_render_state_get(impl.renderState, GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, handleOut(impl.rowIterator)) != GHOSTTY_SUCCESS) {
        return;
    }

    StyleTable styles(update.styles);
    std::uint16_t y = 0;

    while (y < rows && ghostty_render_state_row_iterator_next(impl.rowIterator)) {
        const std::uint16_t row = y++;
        const bool damaged = damage.full || (row < damage.rows.size() && damage.rows[row]);

        if (!damaged) {
            continue;
        }

        protocol::Line line;
        line.y = row;
        impl.readSnapshotRow(line, cols, palette, styles);

        // A full update clears the client's rows, so blank ones can be left out.
        if (damage.full && line.runs.empty() && !line.wrapped) {
            continue;
        }

        update.lines.push_back(std::move(line));
    }
}

protocol::RowsPage VtTerminal::readRows(std::uint32_t from, std::uint16_t count) const
{
    Impl& impl = *m_impl;
    protocol::RowsPage page;
    const auto total = impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, 0);
    page.totalRows = clampToU32(total);
    page.historyRows = clampToU32(impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS, 0));

    // Updates a counter, not the terminal: the page must carry the numbering
    // its rows were read with.
    page.historyDropped = impl.updateHistoryDropped();

    const std::uint16_t width = cols();
    Palette palette{};

    if (ghostty_terminal_get(impl.terminal, GHOSTTY_TERMINAL_DATA_COLOR_PALETTE, palette.data()) != GHOSTTY_SUCCESS) {
        return page;
    }

    StyleTable styles(page.styles);
    std::array<std::uint32_t, kMaxGraphemeCodepoints> codepoints{};
    QString text;
    const std::uint64_t end = std::min<std::uint64_t>(std::uint64_t{from} + count, total);

    for (std::uint64_t y = from; y < end; ++y) {
        protocol::Line line;
        line.y = static_cast<std::uint32_t>(y);
        RowBuilder builder(line);
        const std::optional<GhosttyGridRef> rowStart = impl.rowRef(line.y, width);

        for (std::uint16_t x = 0; x < width; ++x) {
            GhosttyGridRef ref{};

            if (!impl.cellRef(rowStart, x, line.y, ref)) {
                break;
            }

            if (x == 0) {
                GhosttyRow row = 0;
                bool wrapped = false;

                if (ghostty_grid_ref_row(&ref, &row) == GHOSTTY_SUCCESS && ghostty_row_get(row, GHOSTTY_ROW_DATA_WRAP, &wrapped) == GHOSTTY_SUCCESS) {
                    line.wrapped = wrapped;
                }
            }

            GhosttyCell cell = 0;

            if (ghostty_grid_ref_cell(&ref, &cell) != GHOSTTY_SUCCESS) {
                continue;
            }

            const GhosttyCellWide wide = cellWide(cell);

            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL) {
                continue;
            }

            // Unlike the render state, this leaves the buffer untouched when the
            // cluster doesn't fit; such cells (over 16 codepoints) are shown blank.
            std::size_t length = 0;

            if (ghostty_grid_ref_graphemes(&ref, codepoints.data(), codepoints.size(), &length) != GHOSTTY_SUCCESS) {
                length = 0;
            }

            bool styled = false;
            ghostty_cell_get(cell, GHOSTTY_CELL_DATA_HAS_STYLING, &styled);
            GhosttyStyle style{};
            const bool hasStyle = styled && ghostty_grid_ref_style(&ref, &style) == GHOSTTY_SUCCESS;
            const protocol::Style resolved = cellStyle(cell, hasStyle ? &style : nullptr, palette);
            const std::uint8_t cellWidth = wide == GHOSTTY_CELL_WIDE_WIDE && x + 1 < width ? 2 : 1;
            text.resize(0);
            appendCodepoints(text, std::span(codepoints).first(std::min(length, codepoints.size())));
            builder.add(x, text, cellWidth, styles.indexOf(resolved), resolved == protocol::Style{});
        }

        builder.finish();
        page.rows.push_back(std::move(line));
    }

    return page;
}

std::optional<QString> VtTerminal::selectionText(
    protocol::ScreenPoint start,
    protocol::ScreenPoint end,
    bool rectangle,
    std::optional<std::uint64_t> historyDropped
) const
{
    const std::uint16_t width = cols();

    if (width == 0) {
        return QString();
    }

    // A linear selection is read top to bottom whichever way it was dragged.
    if (!rectangle && (end.y < start.y || (end.y == start.y && end.x < start.x))) {
        std::swap(start, end);
    }

    // Rows dropped off the top of the scrollback since the client numbered
    // the selection moved every row up by as many.
    if (historyDropped) {
        const std::uint64_t now = m_impl->updateHistoryDropped();

        // The counter only grows: a larger one is a different numbering.
        if (*historyDropped > now) {
            return QString();
        }

        const std::uint64_t moved = now - *historyDropped;

        if (std::max(start.y, end.y) < moved) {
            return QString();
        }

        // Only the top of the selection can lie in dropped rows: it then
        // starts at the oldest row left (a linear one at its first column).
        const auto shift = [moved, rectangle](protocol::ScreenPoint& point) {
            if (point.y < moved) {
                point.y = 0;
                point.x = rectangle ? point.x : 0;
            } else {
                point.y = static_cast<std::uint32_t>(point.y - moved);
            }
        };

        shift(start);
        shift(end);
    }

    GhosttySelection selection{};
    selection.rectangle = rectangle;
    const bool resolved = m_impl->gridRef(GHOSTTY_POINT_TAG_SCREEN, std::min<std::uint16_t>(start.x, width - 1), start.y, selection.start)
        && m_impl->gridRef(GHOSTTY_POINT_TAG_SCREEN, std::min<std::uint16_t>(end.x, width - 1), end.y, selection.end);

    if (!resolved) {
        return QString();
    }

    return m_impl->formatSelection(&selection, kMaxFormattedText);
}

QByteArray sanitizeHistory(QByteArrayView bytes)
{
    constexpr char16_t kEscape = 0x1B;

    // Decoded first: invalid UTF-8 becomes U+FFFD here, so no stray byte
    // can reach the terminal as a C1 control (0x9B alone is a CSI to some
    // parsers), whatever is cut out around it.
    const QString text = QString::fromUtf8(bytes);
    QString out;
    out.reserve(text.size());
    qsizetype i = 0;

    // Skips a string sequence's payload up to its terminator (BEL or ESC \).
    const auto skipString = [&text, &i] {
        while (i < text.size()) {
            const char16_t c = text.at(i++).unicode();

            if (c == u'\a') {
                return;
            }

            if (c == kEscape && i < text.size() && text.at(i) == u'\\') {
                ++i;
                return;
            }
        }
    };

    while (i < text.size()) {
        const char16_t unit = text.at(i++).unicode();

        if (unit != kEscape) {
            // C0 controls but tab and the line ends, DEL, and the C1 controls.
            const bool control = (unit < 0x20 && unit != u'\r' && unit != u'\n' && unit != u'\t') || (unit >= 0x7F && unit <= 0x9F);

            if (!control) {
                out.append(QChar(unit));
            }

            continue;
        }

        if (i >= text.size()) {
            break;
        }

        const char16_t kind = text.at(i++).unicode();

        // OSC, DCS, SOS, PM, APC: strings, dropped whole.
        if (kind == u']' || kind == u'P' || kind == u'X' || kind == u'^' || kind == u'_') {
            skipString();
            continue;
        }

        // Any other two-character escape is dropped; only CSI goes on.
        if (kind != u'[') {
            continue;
        }

        // CSI: parameter characters, intermediates, one final character.
        const qsizetype start = i;
        bool plain = true;

        while (i < text.size() && text.at(i).unicode() >= 0x30 && text.at(i).unicode() <= 0x3F) {
            const char16_t c = text.at(i++).unicode();
            plain = plain && ((c >= u'0' && c <= u'9') || c == u';' || c == u':');
        }

        const qsizetype paramsEnd = i;

        while (i < text.size() && text.at(i).unicode() >= 0x20 && text.at(i).unicode() <= 0x2F) {
            ++i;
        }

        if (i >= text.size()) {
            break;
        }

        const char16_t final = text.at(i++).unicode();

        // SGR and nothing else: digits and separators, no intermediates.
        if (final == u'm' && plain && paramsEnd == i - 1) {
            out.append(QChar(kEscape));
            out.append(u'[');
            out.append(QStringView(text).sliced(start, i - start));
        }
    }

    return out.toUtf8();
}

namespace {

// Whether a line of saved history (sanitized, without its line end) is the
// bar restoreHistory() draws: one faint, reverse-video run of text that
// starts and ends with a space, and nothing else. Told by its style and not
// its words, so a reworded note is still found.
bool isRestoreNote(QByteArrayView line)
{
    bool faint = false;
    bool reverse = false;
    bool other = false;
    qsizetype i = 0;

    // Reads the SGR sequences at i (the only escapes sanitizeHistory keeps).
    const auto readStyles = [&] {
        while (line.sliced(i).startsWith("\x1b[")) {
            const qsizetype end = line.indexOf('m', i);

            if (end < 0) {
                return;
            }

            for (const QByteArray& param : line.sliced(i + 2, end - i - 2).toByteArray().split(';')) {
                if (param.isEmpty() || param == "0") {
                    faint = false;
                    reverse = false;
                    other = false;
                } else if (param == "2") {
                    faint = true;
                } else if (param == "7") {
                    reverse = true;
                } else {
                    other = true;
                }
            }

            i = end + 1;
        }
    };

    readStyles();

    if (!faint || !reverse || other) {
        return false;
    }

    const qsizetype escape = line.indexOf('\x1b', i);
    const QByteArrayView body = line.sliced(i, (escape < 0 ? line.size() : escape) - i);

    if (body.size() < 3 || !body.startsWith(' ') || !body.endsWith(' ')) {
        return false;
    }

    // Only styles (the reset) may follow the text.
    i += body.size();
    readStyles();

    return i == line.size();
}

// Saved history without the bars of earlier restores: a pane restored many
// times over would otherwise pile them up, one per restore.
QByteArray dropRestoreNotes(QByteArrayView text)
{
    QByteArray out;
    out.reserve(text.size());
    qsizetype start = 0;

    while (start < text.size()) {
        const qsizetype newline = text.indexOf('\n', start);
        const qsizetype end = newline < 0 ? text.size() : newline + 1;
        const QByteArrayView line = text.sliced(start, end - start);
        QByteArrayView content = line;
        start = end;

        if (content.endsWith('\n')) {
            content.chop(1);
        }

        if (content.endsWith('\r')) {
            content.chop(1);
        }

        if (!isRestoreNote(content)) {
            out.append(line);
        }
    }

    return out;
}

} // namespace

QByteArray VtTerminal::historyText(std::size_t maxRows) const
{
    const Impl& impl = *m_impl;
    const auto screen = impl.get<GhosttyTerminalScreen>(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY);
    const auto total = clampToU32(impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, 0));
    const std::uint16_t width = cols();

    if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY || total == 0 || width == 0 || maxRows == 0) {
        return {};
    }

    const std::uint32_t first = total > maxRows ? static_cast<std::uint32_t>(total - maxRows) : 0;
    GhosttySelection selection{};

    if (!impl.gridRef(GHOSTTY_POINT_TAG_SCREEN, 0, first, selection.start)
        || !impl.gridRef(GHOSTTY_POINT_TAG_SCREEN, static_cast<std::uint16_t>(width - 1), total - 1, selection.end)) {
        return {};
    }

    // Text and SGR only: none of the extras that restore terminal state
    // (palette, modes, cursor, ...), which a new shell must start without.
    const GhosttyFormatterFormat vt = GHOSTTY_FORMATTER_FORMAT_VT;
    const GhosttyFormatterFormat plain = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    const GhosttyFormatterExtras none = GHOSTTY_FORMATTER_EXTRAS_NONE;
    const GhosttyFormatterExtras usual = GHOSTTY_FORMATTER_EXTRAS_DEFAULT;
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_EMIT, &vt);
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_EXTRAS, &none);
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_SELECTION, &selection);
    QByteArray text = impl.format().value_or(QByteArray());
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_SELECTION, nullptr);
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_EXTRAS, &usual);
    ghostty_formatter_set(impl.formatter, GHOSTTY_FORMATTER_OPT_EMIT, &plain);
    return text;
}

void VtTerminal::restoreHistory(QByteArrayView text, const QString& note)
{
    // Only the note written below stays: the ones of earlier restores, saved
    // with the text, would stack up above it.
    const QByteArray safe = dropRestoreNotes(sanitizeHistory(text));

    if (safe.trimmed().isEmpty()) {
        return;
    }

    // Nothing in the text can make the terminal answer (sanitizeHistory),
    // but a reply must never reach the new shell as typed input.
    m_impl->dropPtyWrites = true;
    write(safe);

    // Reverse video and faint: a bar no program output looks like.
    write(QByteArrayLiteral("\r\n\x1b[0;2;7m ") + sanitizeHistory(note.toUtf8()) + QByteArrayLiteral(" \x1b[0m\r\n"));

    m_impl->dropPtyWrites = false;
}

VtTerminal::PromptRow VtTerminal::promptRow(std::optional<std::uint32_t> from, bool backward, std::optional<std::uint64_t> historyDropped) const
{
    const Impl& impl = *m_impl;
    PromptRow result;
    result.historyDropped = m_impl->updateHistoryDropped();
    const auto screen = impl.get<GhosttyTerminalScreen>(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY);
    const auto total = clampToU32(impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, 0));

    if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY || total == 0) {
        return result;
    }

    std::uint32_t start = total;

    // The client's row numbers may lag behind rows dropped since. A row
    // that was dropped itself stands for the oldest one left.
    if (from) {
        start = *from;

        if (historyDropped) {
            if (*historyDropped > result.historyDropped) {
                return result;
            }

            const std::uint64_t moved = result.historyDropped - *historyDropped;

            if (start < moved && backward) {
                return result;
            }

            start = start < moved ? 0 : static_cast<std::uint32_t>(start - moved);
        }
    }

    // A prompt waiting for input has no command yet.
    const bool atPrompt = impl.get<bool>(GHOSTTY_TERMINAL_DATA_CURSOR_AT_PROMPT, false);
    const std::optional<std::uint32_t> waiting = atPrompt ? impl.promptAtOrAbove(total - 1) : std::nullopt;

    if (backward) {
        result.row = start == 0 ? std::nullopt : impl.promptAtOrAbove(std::min(start, total) - 1);

        if (result.row && result.row == waiting) {
            result.row = *waiting == 0 ? std::nullopt : impl.promptAtOrAbove(*waiting - 1);
        }
    } else {
        result.row = impl.promptBelow(start, total);

        if (result.row == waiting) {
            result.row.reset();
        }
    }

    return result;
}

QString VtTerminal::commandText(CommandPart part, std::optional<std::uint32_t> row, std::optional<std::uint64_t> historyDropped) const
{
    const Impl& impl = *m_impl;
    const std::uint64_t dropped = m_impl->updateHistoryDropped();
    const auto screen = impl.get<GhosttyTerminalScreen>(GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN, GHOSTTY_TERMINAL_SCREEN_PRIMARY);
    const auto total = clampToU32(impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, 0));
    const std::uint16_t width = cols();

    if (screen != GHOSTTY_TERMINAL_SCREEN_PRIMARY || total == 0 || width == 0) {
        return {};
    }

    std::optional<std::uint32_t> prompt;

    if (row) {
        const std::optional<std::uint32_t> from = historyDropped ? currentRow(*row, dropped, *historyDropped) : row;

        if (!from) {
            return {};
        }

        prompt = impl.promptAtOrAbove(std::min(*from, total - 1));
    } else {
        prompt = impl.promptAtOrAbove(total - 1);

        // A prompt waiting for input is the next command's: the last one run
        // is the one before it.
        if (prompt && impl.get<bool>(GHOSTTY_TERMINAL_DATA_CURSOR_AT_PROMPT, false)) {
            prompt = *prompt == 0 ? std::nullopt : impl.promptAtOrAbove(*prompt - 1);
        }
    }

    if (!prompt) {
        return {};
    }

    const std::uint32_t end = impl.promptBelow(*prompt, total).value_or(total);
    QString text;

    // What the shell said it ran is exact, but only known for the last
    // command; any other is read from the input cells on the screen.
    if (part == CommandPart::Output) {
        text = impl.commandOutput(*prompt, end, width);
    } else if (!row && !impl.lastCommandLine.isEmpty()) {
        text = impl.lastCommandLine;
    } else {
        text = impl.typedCommand(*prompt, end, width);
    }

    return text.size() > kMaxCommandText ? text.last(kMaxCommandText) : text;
}

protocol::SearchResult VtTerminal::search(const QString& text) const
{
    const Impl& impl = *m_impl;
    protocol::SearchResult result;
    result.historyDropped = m_impl->updateHistoryDropped();
    const QByteArray needle = text.toUtf8();
    GhosttySearch search = nullptr;

    if (needle.isEmpty() || ghostty_search_new(nullptr, &search, impl.terminal) != GHOSTTY_SUCCESS) {
        return result;
    }

    // The client scrolls its own view; the terminal's viewport stays put.
    const GhosttySearchScroll scroll = GHOSTTY_SEARCH_SCROLL_NONE;

    const GhosttyString value = toGhosttyString(needle);
    std::vector<GhosttySelection> found;

    bool searched = ghostty_search_set(search, GHOSTTY_SEARCH_OPT_SELECT_SCROLL, &scroll) == GHOSTTY_SUCCESS
        && ghostty_search_set(search, GHOSTTY_SEARCH_OPT_NEEDLE, &value) == GHOSTTY_SUCCESS;

    // Step by step rather than ghostty_search_run(), which reads the whole
    // scrollback at once: a one-letter needle over a long one can take
    // seconds of this loop and millions of matches. The library finds the
    // newest matches first (the active area, then the scrollback upwards),
    // so stopping once there are more than the result carries keeps the
    // very ones it would keep; the time limit bounds a scrollback with few.
    QElapsedTimer clock;
    clock.start();

    while (searched && clock.elapsed() < kSearchBudgetMs) {
        GhosttySearchStatus status = GHOSTTY_SEARCH_STATUS_COMPLETE;
        std::size_t total = 0;

        if (ghostty_search_get(search, GHOSTTY_SEARCH_DATA_STATUS, &status) != GHOSTTY_SUCCESS) {
            searched = false;
            break;
        }

        if (status == GHOSTTY_SEARCH_STATUS_COMPLETE) {
            break;
        }

        const GhosttyResult step = status == GHOSTTY_SEARCH_STATUS_FEED_REQUIRED ? ghostty_search_feed(search) : ghostty_search_tick(search, nullptr);

        if (step != GHOSTTY_SUCCESS) {
            searched = false;
            break;
        }

        if (ghostty_search_get(search, GHOSTTY_SEARCH_DATA_TOTAL_MATCHES, &total) == GHOSTTY_SUCCESS && total > protocol::kMaxSearchMatches) {
            break;
        }
    }

    if (searched) {
        // First the count, then the matches themselves (newest first).
        GhosttySelectionBuffer buffer{nullptr, 0, 0};

        if (ghostty_search_get(search, GHOSTTY_SEARCH_DATA_MATCHES, &buffer) == GHOSTTY_OUT_OF_SPACE && buffer.len > 0) {
            found.resize(buffer.len);
            buffer = GhosttySelectionBuffer{found.data(), found.size(), 0};

            if (ghostty_search_get(search, GHOSTTY_SEARCH_DATA_MATCHES, &buffer) == GHOSTTY_SUCCESS) {
                found.resize(std::min(found.size(), buffer.len));
            } else {
                found.clear();
            }
        }
    }

    result.total = clampToU32(found.size());
    const std::size_t kept = std::min<std::size_t>(found.size(), protocol::kMaxSearchMatches);
    const std::uint16_t width = cols();

    for (const GhosttySelection& selection : std::span(found).first(kept)) {
        GhosttyPointCoordinate start{};
        GhosttyPointCoordinate end{};

        const bool placed = ghostty_terminal_point_from_grid_ref(impl.terminal, &selection.start, GHOSTTY_POINT_TAG_SCREEN, &start) == GHOSTTY_SUCCESS
            && ghostty_terminal_point_from_grid_ref(impl.terminal, &selection.end, GHOSTTY_POINT_TAG_SCREEN, &end) == GHOSTTY_SUCCESS;

        // Bounds the wire format checks again on the other side.
        if (!placed || width == 0 || start.x >= width || end.x >= width || end.y < start.y || (end.y == start.y && end.x < start.x)) {
            continue;
        }

        result.matches.push_back(protocol::SearchMatch{protocol::ScreenPoint{start.x, start.y}, protocol::ScreenPoint{end.x, end.y}});
    }

    // The grid refs above are only valid until the search is freed.
    ghostty_search_free(search);

    // Oldest first, whatever order the library gave them in.
    std::ranges::sort(result.matches, [](const protocol::SearchMatch& a, const protocol::SearchMatch& b) {
        return a.start.y != b.start.y ? a.start.y < b.start.y : a.start.x < b.start.x;
    });

    return result;
}

protocol::Hyperlink VtTerminal::hyperlinkAt(protocol::ScreenPoint cell, std::optional<std::uint64_t> historyDropped) const
{
    const Impl& impl = *m_impl;
    protocol::Hyperlink link;
    link.historyDropped = m_impl->updateHistoryDropped();
    const std::uint16_t width = cols();

    // The client's row numbers may lag behind rows dropped since.
    if (historyDropped) {
        const std::optional<std::uint32_t> row = currentRow(cell.y, link.historyDropped, *historyDropped);

        if (!row) {
            return link;
        }

        cell.y = *row;
    }

    if (width == 0 || cell.x >= width) {
        return link;
    }

    const QByteArray uri = impl.hyperlinkUri(cell.x, cell.y);

    if (uri.isEmpty()) {
        return link;
    }

    // The run of cells with this link around column x of a row.
    const auto spanAround = [&impl, &uri, width](std::uint16_t x, std::uint32_t y) {
        protocol::Hyperlink::Span span{y, x, x};
        const std::optional<GhosttyGridRef> row = impl.rowRef(y, width);

        const auto linked = [&](int column) {
            GhosttyGridRef ref{};
            return impl.cellRef(row, static_cast<std::uint16_t>(column), y, ref) && Impl::hyperlinkUri(ref) == uri;
        };

        while (span.firstColumn > 0 && linked(span.firstColumn - 1)) {
            --span.firstColumn;
        }

        while (span.lastColumn + 1 < width && linked(span.lastColumn + 1)) {
            ++span.lastColumn;
        }

        return span;
    };

    const protocol::Hyperlink::Span middle = spanAround(cell.x, cell.y);
    std::vector<protocol::Hyperlink::Span> above;
    const auto total = clampToU32(impl.get<std::size_t>(GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, 0));

    // A link that reaches the edge of its row may continue on the next one.
    for (protocol::Hyperlink::Span edge = middle; edge.firstColumn == 0 && edge.row > 0 && std::cmp_less(above.size(), protocol::kMaxHyperlinkRows / 2);) {
        if (impl.hyperlinkUri(width - 1, edge.row - 1) != uri) {
            break;
        }

        edge = spanAround(width - 1, edge.row - 1);
        above.push_back(edge);
    }

    link.spans.assign(above.rbegin(), above.rend());
    link.spans.push_back(middle);

    for (protocol::Hyperlink::Span edge = middle; edge.lastColumn + 1 == width && edge.row + 1 < total && std::cmp_less(link.spans.size(), protocol::kMaxHyperlinkRows);) {
        if (impl.hyperlinkUri(0, edge.row + 1) != uri) {
            break;
        }

        edge = spanAround(0, edge.row + 1);
        link.spans.push_back(edge);
    }

    link.uri = QString::fromUtf8(uri).left(protocol::kMaxHyperlinkUri);
    return link;
}

} // namespace matute::daemon
