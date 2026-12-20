// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/screen.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace matute::daemon {

// Viewport rows that changed since a client last received them. Accumulates
// across render snapshots so a backpressured client later gets the union
// (docs/architecture.md §2.5).
struct ScreenDamage {
    // Every row (and the colors) must be resent.
    bool full = false;

    // One flag per viewport row.
    std::vector<bool> rows;

    [[nodiscard]] bool empty() const;
    void clear();

    // Adds other's rows to these. A different row count (the pane was
    // resized in between) leaves a full resend.
    void merge(const ScreenDamage& other);
};

// OSC 7501 program status, reduced to what Matute uses.
struct ProgramStatusReport {
    enum class State {
        Idle,
        Working,
        Done,
        Blocked,
        Error,
        Clear,
    };

    // What a blocked program waits for, when it says.
    enum class Kind {
        None,
        Permission,
        Question,
        Auth,
    };

    State state = State::Idle;
    Kind kind = Kind::None;

    // Empty for the root record (the program itself).
    QString id;
    QString app;
    QString message;
};

// Effects the terminal reports while processing output. Every callback runs
// synchronously inside write(); they must only record state and never call
// back into the terminal.
struct VtCallbacks {
    // Replies to queries (DSR, DA, DECRQM, ...) and encoded input, for the PTY.
    std::function<void(QByteArrayView)> writeToPty;
    std::function<void()> titleChanged;
    std::function<void()> pwdChanged;
    std::function<void()> bell;
    std::function<void(QString title, QString body)> desktopNotification;
    std::function<void(bool primary, QString text)> clipboardWrite;
    std::function<void(const ProgramStatusReport&)> programStatus;

    // OSC 133 prompt start: a new shell prompt is being drawn.
    std::function<void()> promptStart;

    // Synchronized output (mode 2026) started (true) or ended (false).
    std::function<void(bool)> renderHold;

    // Full reset (RIS): title and pwd were cleared.
    std::function<void()> fullReset;
};

// Saved terminal text reduced to what is safe to show again: printable
// text, tabs, line ends and SGR (color and style) sequences. Every other
// control character and escape sequence is dropped, so a history file can
// never set modes, change the title, write the clipboard or make the
// terminal answer a query into the new shell. Bytes that aren't UTF-8 come
// out as U+FFFD.
QByteArray sanitizeHistory(QByteArrayView bytes);

enum class PasteSource {
    Clipboard,
    Primary,
};

// Longest text commandText() returns (UTF-16 code units): a command's output
// can be the whole scrollback, and the reply has to fit a frame.
inline constexpr qsizetype kMaxCommandText = qsizetype{4} * 1024 * 1024;

// Longest text plainText() and selectionText() return (UTF-8 bytes); past
// it they stop and return std::nullopt. A whole scrollback can be hundreds
// of MiB, and the reply has to fit a frame.
inline constexpr qsizetype kMaxFormattedText = qsizetype{12} * 1024 * 1024;

// Longest search() goes on (milliseconds of the daemon's one loop) before it
// returns what it found so far, newest first.
inline constexpr int kSearchBudgetMs = 150;

// Largest clipboard write (decoded bytes) a program can hand to
// VtCallbacks::clipboardWrite; a larger one is refused. It also bounds what
// the library buffers for one OSC 5522 write (64 MiB by default, per pane).
inline constexpr std::size_t kMaxClipboardBytes = std::size_t{4} * 1024 * 1024;

// The single wrapper around libghostty-vt. Nothing else in Matute includes
// <ghostty/vt.h>. Not copyable or movable: the library holds a pointer to it.
class VtTerminal {
public:
    // Until a GUI sends its settings (same as config::Settings::scrollbackLines).
    static constexpr std::size_t kDefaultScrollbackLines = 10000;

    // Most scrollback one terminal keeps, whatever its line limit: the
    // memory a line takes grows with the width, so a million lines (the
    // largest setting) of a wide pane would take several GiB. libghostty
    // keeps it in pages of about 400 KB; 1M lines at 80 columns stay below.
    static constexpr std::size_t kMaxScrollbackBytes = std::size_t{1024} * 1024 * 1024;

    // scrollbackBytes is only lowered by tests.
    static std::expected<std::unique_ptr<VtTerminal>, QString> create(
        std::uint16_t cols,
        std::uint16_t rows,
        VtCallbacks callbacks,
        std::size_t scrollbackLines = kDefaultScrollbackLines,
        std::size_t scrollbackBytes = kMaxScrollbackBytes
    );

    ~VtTerminal();
    VtTerminal(const VtTerminal&) = delete;
    VtTerminal& operator=(const VtTerminal&) = delete;
    VtTerminal(VtTerminal&&) = delete;
    VtTerminal& operator=(VtTerminal&&) = delete;

    // Feeds PTY output through the parser.
    void write(QByteArrayView bytes);

    // Resizes the grid (reflows the primary screen). Cell sizes in pixels.
    bool resize(std::uint16_t cols, std::uint16_t rows, std::uint32_t cellWidth, std::uint32_t cellHeight);

    [[nodiscard]] std::uint16_t cols() const;
    [[nodiscard]] std::uint16_t rows() const;

    // Title from OSC 0/2, empty if unset.
    [[nodiscard]] QString title() const;

    // Raw pwd as reported by the shell (usually a file:// URI from OSC 7).
    [[nodiscard]] QString rawPwd() const;

    // Plain text of the viewport, or of the whole screen including scrollback,
    // trailing whitespace trimmed; std::nullopt past kMaxFormattedText.
    [[nodiscard]] std::optional<QString> plainText(bool includeScrollback) const;

    // Bytes for the PTY that encode a focus change, if the program enabled
    // focus reporting (mode 1004); empty otherwise.
    [[nodiscard]] QByteArray encodeFocus(bool focused) const;

    // Encodes a key event for the terminal's current keyboard modes (legacy,
    // xterm modifyOtherKeys, Kitty). Empty if the key produces no input.
    [[nodiscard]] QByteArray encodeKey(const protocol::KeyInput& key);

    // Encodes a mouse event for the program's tracking mode and format, with
    // the pane's cell size in device pixels. Empty when the event isn't
    // reported (tracking off, or motion the mode doesn't want).
    [[nodiscard]] QByteArray encodeMouse(const protocol::MouseInput& mouse, std::uint32_t cellWidth, std::uint32_t cellHeight);

    // Pastes text the way the program expects it (bracketed while mode 2004
    // is on). The bytes go out through VtCallbacks::writeToPty. Text that
    // could inject commands is allowed (no confirmation in v1).
    void paste(const QString& text, PasteSource source);

    // Default colors (OSC 4/10/11 can still override them per terminal).
    // Palette entries 16-255 keep the standard xterm cube and grays.
    void setTheme(const protocol::TerminalTheme& theme);

    // The cursor shape until a program picks its own (DECSCUSR), and again
    // when it resets it (CSI 0 q); the cursor.shape setting. A cursor still
    // at the default changes at once.
    void setDefaultCursorStyle(protocol::CursorStyle style);

    // Takes a new render snapshot of the terminal and adds the rows that
    // changed since the previous snapshot to damage.
    void collectDamage(ScreenDamage& damage);

    // Fills update from the latest snapshot (call collectDamage() first):
    // size, scrollback (and the rows dropped from it), cursor, modes, colors
    // and the damaged rows (every non-blank row when damage.full). pane and
    // seq are left to the caller.
    void buildUpdate(const ScreenDamage& damage, protocol::ScreenUpdate& update);

    // Rows [from, from + count) in absolute screen coordinates (0 = oldest
    // scrollback row); rows past the end are omitted. Slower than the
    // snapshot path; meant for on-demand scrollback pages. Also brings the
    // dropped-rows counter up to date (the page carries it).
    [[nodiscard]] protocol::RowsPage readRows(std::uint32_t from, std::uint16_t count) const;

    // Text between two cells in absolute screen coordinates (both included),
    // soft wraps joined and trailing spaces trimmed. Empty if out of range.
    // With historyDropped (the counter the coordinates were numbered with),
    // they are first shifted by the rows dropped since; a selection that
    // starts in dropped rows is clipped to what is left, one entirely
    // dropped gives empty text. std::nullopt past kMaxFormattedText.
    [[nodiscard]] std::optional<QString> selectionText(
        protocol::ScreenPoint start,
        protocol::ScreenPoint end,
        bool rectangle,
        std::optional<std::uint64_t> historyDropped = std::nullopt
    ) const;

    // The last maxRows rows of the primary screen (scrollback, then what is
    // on screen) with their colors and styles, as text another terminal can
    // show again; soft-wrapped lines are joined. Empty while a full-screen
    // program has the alternate screen up: its picture isn't history.
    [[nodiscard]] QByteArray historyText(std::size_t maxRows) const;

    // Shows saved history (historyText() of an earlier pane) in this new
    // terminal, before its shell prints anything, followed by `note` on a
    // line of its own in reverse video, so it can't be taken for live
    // output. The text goes through sanitizeHistory() first, and the notes
    // of earlier restores it holds are left out, so only this one shows.
    void restoreHistory(QByteArrayView text, const QString& note);

    // The places `text` occurs on the active screen, scrollback included
    // (ASCII letters match in either case), in absolute screen coordinates:
    // the newest protocol::kMaxSearchMatches. It stops once it found more
    // than that (`total` then says only that there are more) or after
    // kSearchBudgetMs (the oldest rows of a huge scrollback go unsearched).
    [[nodiscard]] protocol::SearchResult search(const QString& text) const;

    // The link a program put on a cell with OSC 8, with the neighboring
    // cells (also on the rows a wrapped link continues on) that carry the
    // same one. An empty uri when the cell has none. historyDropped as in
    // selectionText().
    [[nodiscard]] protocol::Hyperlink hyperlinkAt(protocol::ScreenPoint cell, std::optional<std::uint64_t> historyDropped = std::nullopt) const;

    // A row where a shell prompt starts, as promptRow() found it.
    struct PromptRow {
        // In absolute screen coordinates; nullopt: there is none that way.
        std::optional<std::uint32_t> row;

        // The row numbering `row` was read with (as in ScreenUpdate).
        std::uint64_t historyDropped = 0;
    };

    // The prompt row of the nearest command above (`backward`) or below row
    // `from`, by the shell's OSC 133 marks; `from` itself doesn't count, and
    // without `from` the search starts past the last row (backward: the last
    // command run). The prompt the cursor waits at for input is not a
    // command yet and is never returned. historyDropped as in
    // selectionText(). None without such marks, or on the alternate screen.
    // Each way it reads rows for at most kSearchBudgetMs: a shell that marks
    // no prompts would make it read the whole scrollback.
    [[nodiscard]] PromptRow promptRow(std::optional<std::uint32_t> from, bool backward, std::optional<std::uint64_t> historyDropped = std::nullopt) const;

    // The two texts of a command the shell marked with OSC 133.
    enum class CommandPart {
        // What was typed at the prompt.
        Command,

        // What the command printed.
        Output,
    };

    // A part of a command: with `row`, of the command whose prompt is at or
    // above that row (historyDropped as in selectionText()); without, of the
    // last command run (the one before the prompt the cursor waits at).
    // Empty when the shell marks no prompts, the command has no such text, or
    // the alternate screen is up. At most kMaxCommandText long, the end kept.
    // Prompts are looked for as in promptRow(), with its time limit.
    [[nodiscard]] QString commandText(CommandPart part, std::optional<std::uint32_t> row = std::nullopt, std::optional<std::uint64_t> historyDropped = std::nullopt) const;

private:
    struct Impl;

    explicit VtTerminal(VtCallbacks callbacks);

    std::unique_ptr<Impl> m_impl;
};

} // namespace matute::daemon
