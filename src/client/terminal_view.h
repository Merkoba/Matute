// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/key_bindings.h"
#include "client/mouse_gestures.h"
#include "client/screen_model.h"
#include "client/terminal_renderer.h"
#include "client/url_detect.h"
#include "protocol/messages.h"

#include <QClipboard>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonObject>
#include <QUrl>
#include <QWidget>

#include <optional>
#include <vector>

class QLabel;
class QPushButton;
class QTimer;
class QVariantAnimation;

namespace matute::client {

class DaemonClient;
class FindBar;

// Shows one pane: applies its screen updates to a ScreenModel, repaints the
// changed rows into a backing image at device resolution and blits it, draws
// the cursor and IME preedit on top, and tells the daemon its grid size
// (pane.resize) when the widget or the font metrics change. Keys go through
// the app bindings first, then to the daemon as pane.input.key; IME commits
// as pane.input.text; focus changes as pane.input.focus. The mouse goes to
// the program while it tracks the mouse (unless Shift is held); otherwise it
// selects (drag, double-click word, triple-click line, Alt for a rectangle),
// middle-click pastes the primary selection and the wheel scrolls history,
// fetched on demand with pane.read_rows. With a middle-button gesture bound
// ("middle up"), a middle drag runs it instead and a still click pastes on
// release. Dropped files paste their paths.
// Action::Find opens a find bar over the pane: the daemon searches
// (pane.search), the view highlights the matches and scrolls to them.
// Ctrl+hover underlines a link: a URL in the text, or one a program attached
// to the text with OSC 8 (asked from the daemon, pane.hyperlink).
// The scrollbar on the right edge (terminal.scrollbar) is painted here too:
// dragging its thumb scrolls, a press above or below it jumps there. As an
// overlay it lies over the last cells and fades away at the live output;
// "always" keeps a strip for it next to the grid.
class TerminalView : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TerminalView)

public:
    explicit TerminalView(DaemonClient& daemon, QWidget* parent = nullptr);
    ~TerminalView() override;

    // The pane to show (0: none). Clears the screen until its first update.
    void setPane(protocol::PaneId pane);
    [[nodiscard]] protocol::PaneId pane() const { return m_pane; }

    // Applies an update for this view's pane (others are ignored).
    void applyUpdate(const protocol::ScreenUpdate& screen);

    // Sends the current grid size even if unchanged (after (re)attaching).
    void resendSize();

    // The settings changed (theme::settings()): new font metrics and
    // padding (maybe a new grid size), colors and blinking; repaints all.
    void applySettings();

    // The daemon has new terminal colors (a theme change, already sent):
    // cached scrollback rows carry the old ones, so they are dropped and the
    // rows in view fetched again. The viewport arrives by itself.
    void refetchHistory();

    // Unfocused panes of a split tab are dimmed (the panes.unfocused-dim setting).
    void setDimmed(bool dimmed);
    [[nodiscard]] bool dimmed() const { return m_dimmed; }

    // A 2px attention line along the top edge (needs_input pane in a split),
    // inside the padding so it never covers text.
    void setAttention(bool attention);
    [[nodiscard]] bool attention() const { return m_attention; }

    // Runs a view-local action (Copy, Paste, Scroll*, Find) or forwards it.
    void runAction(Action action);

    // Shows the find bar with the keyboard focus in its field (again: just
    // focuses it), and takes it away again, with the highlights.
    void openFind();

    // Types a shell command into the pane as if from the keyboard (a custom
    // button's "run"), then presses Enter unless pressEnter is false: the
    // command then waits at the prompt. Several lines are entered one after
    // the other, Enter between them either way.
    void runCommand(const QString& command, bool pressEnter = true);
    void closeFind();

    // Shows a search result as if the daemon had answered the find bar's
    // text with it (screenshots and tests, which have no daemon).
    void showSearchResult(protocol::SearchResult result);

    // The find bar while it is open, else null.
    [[nodiscard]] FindBar* findBar() const;

    // The prompt row of the command Previous / Next Command marked (tests).
    [[nodiscard]] std::optional<std::uint32_t> markedCommand() const { return markedCommandRow(); }

    // The text of the note showing now (empty: none; tests).
    [[nodiscard]] QString noteText() const;

    // The Bottom button while it shows (scrolled back), else null (tests).
    [[nodiscard]] QPushButton* jumpButton() const;

    // The matches of the find bar's text (oldest first) and the one the bar
    // is on, if any.
    [[nodiscard]] const std::vector<protocol::SearchMatch>& matches() const { return m_matches; }
    [[nodiscard]] std::optional<std::size_t> currentMatch() const { return m_currentMatch; }

    [[nodiscard]] const ScreenModel& model() const { return m_model; }
    [[nodiscard]] const CellMetrics& metrics() const { return m_renderer.metrics(); }

    // The grid last sent with pane.resize (empty until the first one).
    [[nodiscard]] QSize sentGrid() const { return m_sentGrid; }

    // The grid that fits the view now: its size without the scrollbar's
    // strip (terminal.scrollbar = "always").
    [[nodiscard]] QSize fitGrid() const;

    // The scrollbar's thumb in widget coordinates; nullopt when there is no
    // history to scroll through or the scrollbar is off.
    [[nodiscard]] std::optional<QRectF> scrollbarThumb() const;

Q_SIGNALS:
    // A bound key for a window-level action (new tab, splits, ...); the
    // view handles only Copy and Paste itself.
    void actionRequested(matute::client::Action action);

    // A bound key of a custom shortcut ([keybindings] custom), by index.
    void customShortcutRequested(int index);

    // The user clicked into this view (keyboard focus by mouse).
    void clickedToFocus(matute::protocol::PaneId pane);

    // Ctrl+click on a URL in the terminal.
    void urlActivated(const QUrl& url);

    // Right-click (or Shift+Right-click over a mouse app) on this pane.
    void contextMenuRequested(matute::protocol::PaneId pane, QPoint globalPosition);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool event(QEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    [[nodiscard]] QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

    // Tab and Backtab are terminal input, never focus navigation.
    bool focusNextPrevChild(bool next) override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

    // Dropped files paste their shell-quoted paths (dropPasteText), other
    // drops their text, like a paste from the clipboard.
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    // Schedules a pane.resize for the next event-loop turn (one per turn).
    void scheduleResize();
    void sendResize(bool force);

    // Re-creates the backing image for the current size and pixel ratio.
    void ensureImage();

    // Paints the rows marked dirty into the backing image.
    void renderDirtyRows();
    void paintHoveredUrl(QPainter& painter) const;
    void paintMatches(QPainter& painter) const;
    void paintScrollIndicator(QPainter& painter) const;
    void paintAttention(QPainter& painter) const;

    void markAllDirty();

    // Cursor blinking runs only while focused and the program asks for it.
    void updateBlink();

    // Updates the Ctrl-hovered URL underline and cursor shape.
    void updateHoveredUrl(QPointF position, Qt::KeyboardModifiers modifiers);
    void clearHoveredUrl();

    // Forgets a hovered program link (underline, tooltip, cursor); a URL
    // found in the text stays.
    void dropHoveredLink();

    // Asks the daemon for the OSC 8 link on a cell; if the pointer is still
    // there when it answers, that link becomes the hovered one.
    void requestHyperlink(protocol::ScreenPoint cell);

    // Sends the find bar's text to the daemon (pane.search). `jump`: the
    // text changed, so go to the match nearest the bottom of the view; else
    // the screen changed under the same text and the current match is kept.
    void runSearch(bool jump);
    void applySearchResult(protocol::SearchResult result, bool jump);

    // Moves to the match before (up) or after the current one, wrapping.
    void stepMatch(bool backward);

    // Makes `index` the current match and scrolls it into view if needed.
    void showMatch(std::size_t index, bool scroll);
    void updateFindCount();

    // A match row in the model's current row numbering (the matches may
    // have been numbered before rows were dropped); nullopt once dropped.
    [[nodiscard]] std::optional<std::uint32_t> matchRow(std::uint32_t row) const;

    // Keeps the find bar in the top right corner.
    void placeFindBar();

    // Shows the Bottom button while the view is scrolled back in history
    // (terminal.jump-to-bottom), hides it otherwise; placeJumpButton keeps
    // it in the bottom right corner, clear of the scrollbar.
    void updateJumpButton();
    void placeJumpButton();

    // Shows the scrollback indicator, then fades to resting opacity (or 0 at
    // bottom); hideScrollIndicator fades it out immediately when back at live.
    // Neither fades it while the pointer is on the scrollbar.
    void pokeScrollIndicator();
    void hideScrollIndicator();

    // Reads terminal.scrollbar into m_scrollbarMode.
    void readScrollbarMode();

    // Width of the strip kept free for the scrollbar right of the grid
    // (0 unless terminal.scrollbar = "always").
    [[nodiscard]] int scrollbarGutter() const;

    // A point on the scrollbar, where a left press scrolls instead of
    // selecting or going to the program. The overlay takes it only while
    // there is history to scroll, not on the alternate screen (full-screen
    // programs keep their last column) and not with Shift held.
    [[nodiscard]] bool overScrollbar(QPointF position, Qt::KeyboardModifiers modifiers) const;

    // The pointer came onto or left the scrollbar: the overlay shows up wide
    // and stays, or goes back to fading.
    void setScrollbarHovered(bool hovered);

    // A left press on the scrollbar at height y: grabs the thumb where it was
    // pressed, or brings its middle there first (a press on the track).
    void beginScrollbarDrag(qreal y);

    // Scrolls so the grabbed thumb follows the pointer at height y.
    void dragScrollbar(qreal y);

    // The drag is over (the button's release, or a move that shows the
    // release went elsewhere): the bar stays hovered if the pointer is still
    // on it, else the overlay goes back to fading.
    void endScrollbarDrag(QPointF position, Qt::KeyboardModifiers modifiers);

    void sendKey(const QKeyEvent& event, protocol::KeyAction action);
    void sendFocus(bool focused);
    void pasteText(const QString& text, bool primary);

    // Accepts a drag or drop as a copy when there is a pane and the data has
    // URLs or text; ignores it otherwise. Returns whether it was accepted.
    bool acceptDrop(QDropEvent& event) const;

    // Typing returns a scrolled-back view to the live output.
    void returnToBottom();

    // Grid position under a point: the absolute cell (clamped to the grid)
    // and the device-pixel offset from the grid origin for mouse reports.
    struct PointerCell {
        protocol::ScreenPoint cell;
        QPointF device;
    };

    [[nodiscard]] PointerCell pointerCell(QPointF position) const;

    // Absolute grid cell strictly inside the text area (nullopt in padding).
    [[nodiscard]] std::optional<protocol::ScreenPoint> gridCellAt(QPointF position) const;

    // The program gets the mouse (tracking on, Shift not held).
    [[nodiscard]] bool reportsMouse(Qt::KeyboardModifiers modifiers) const;

    void sendMouse(protocol::MouseAction action, protocol::MouseButton button, const QMouseEvent& event);
    void handleSelectionPress(const QMouseEvent& event);

    // Scrolls the view through history and fetches rows it doesn't have.
    void scrollView(int rows);
    void fetchHistory();

    // Scrollback rows in view, or just above it, that aren't cached.
    [[nodiscard]] std::vector<std::uint32_t> missingNearView() const;

    // Copies the selection's text (from the daemon) to the requested clipboards.
    void copySelection(bool clipboard, bool primary);

    // Action::PreviousCommand / NextCommand: marks the command before or
    // after the marked one (the last command run when none is marked yet)
    // and scrolls its prompt into view if it isn't. The daemon finds it
    // (pane.prompt_row, the shell's OSC 133 marks). Past the last command
    // the mark goes away and the view returns to the bottom; with no
    // earlier command a note says so.
    void jumpToPrompt(bool backward);

    // Action::CopyCommand / CopyCommandOutput: copies what was typed for the
    // marked command, or what it printed (`output`), to the clipboard, from
    // the daemon (pane.command_text); the last command run when none is
    // marked. A note says what was copied, or that there was nothing.
    void copyCommandText(bool output);

    // The params shared by jumpToPrompt and copyCommandText: the pane, and
    // the marked command if there is one. Nullopt where the pane has no
    // shell commands to go to (no pane yet, or a full-screen program, which
    // a note then says).
    [[nodiscard]] std::optional<QJsonObject> commandParams();

    // The marked command's prompt row in the model's current numbering
    // (nullopt: none marked, or its row was dropped from the scrollback).
    [[nodiscard]] std::optional<std::uint32_t> markedCommandRow() const;

    // The accent bar and wash on the marked command's prompt row.
    void paintCommandMark(QPainter& painter) const;

    // Shows a short message in the pane's top right corner for a moment
    // (what a command action did, or why it did nothing).
    void showNote(const QString& text);

    // The middle button went up after a gesture press: paste for a still
    // click, else run what the gesture is bound to.
    void finishGesture();

    // Rows marked dirty when the selection or the scroll position changes.
    void repaintAll();

    DaemonClient& m_daemon;
    protocol::PaneId m_pane = 0;
    ScreenModel m_model;
    TerminalRenderer m_renderer;
    QImage m_image;
    std::vector<bool> m_dirtyRows;
    bool m_allDirty = true;
    QTimer* m_resizeTimer;
    QTimer* m_blinkTimer;
    bool m_blinkOn = true;

    bool m_dimmed = false;
    bool m_attention = false;

    // IME composition in progress, drawn at the cursor and never sent.
    QString m_preedit;

    // Click counting for word/line selection.
    int m_clicks = 0;
    QElapsedTimer m_lastClick;
    protocol::ScreenPoint m_lastClickCell;
    bool m_selecting = false;

    // The left button is down (a press arrived without its release yet).
    bool m_leftDown = false;

    // Wheel deltas below one step (touchpads), in eighths of a degree.
    QPoint m_wheelRemainder;

    // Mouse buttons the program saw pressed (to report releases and drags).
    Qt::MouseButtons m_reportedButtons;

    // A middle press that may be a gesture, and its path so far.
    bool m_gesturing = false;
    GestureTracker m_gesture;

    // A read_rows request is in flight; another one follows if needed.
    bool m_fetching = false;
    bool m_fetchAgain = false;

    // Ctrl-hovered URL (underlined with pointing-hand cursor) and a pending
    // Ctrl+left press on a URL waiting for release.
    std::optional<DetectedUrl> m_hoveredUrl;

    // m_hoveredUrl is a program's OSC 8 link, not a URL found in the text;
    // and the cell the daemon was last asked about (one request per cell).
    bool m_hoveredIsLink = false;
    std::optional<protocol::ScreenPoint> m_linkCell;
    std::optional<QString> m_pressedUrl;
    QPointF m_pressedUrlPosition;

    // The overlay scrollbar's opacity (0 at the live output, resting while
    // scrolled back, 1 while scrolling or under the pointer) and the hold
    // before it fades.
    QVariantAnimation* m_scrollIndicator;
    QTimer* m_scrollHold;

    // terminal.scrollbar, read when the settings are applied.
    enum class ScrollbarMode {
        Off,
        Overlay,
        Always,
    };

    ScrollbarMode m_scrollbarMode = ScrollbarMode::Overlay;

    // The pointer is on the scrollbar; and while its thumb is dragged, how
    // far below the thumb's top the pointer holds it.
    bool m_scrollbarHovered = false;
    std::optional<qreal> m_scrollbarGrab;

    // Find: the bar (created on first use, hidden while closed), the matches
    // of its text with the history_dropped they were numbered with, and the
    // one it is on. m_searchSerial drops the replies of superseded searches.
    FindBar* m_findBar = nullptr;
    QTimer* m_searchTimer;
    std::vector<protocol::SearchMatch> m_matches;
    std::uint32_t m_matchTotal = 0;
    std::uint64_t m_matchesDropped = 0;
    std::optional<std::size_t> m_currentMatch;
    std::uint64_t m_searchSerial = 0;

    // The search the timer is waiting to run follows a change of the text.
    bool m_searchJump = false;

    // The command Previous / Next Command is on: its prompt's row, with the
    // history_dropped it was numbered with. Typing or returning to the
    // bottom drops it.
    std::optional<std::uint32_t> m_markedCommand;
    std::uint64_t m_markedDropped = 0;

    // showNote's label (created on first use) and the timer that hides it.
    QLabel* m_note = nullptr;
    QTimer* m_noteTimer;

    // updateJumpButton's button, created the first time it shows.
    QPushButton* m_jumpButton = nullptr;

    // The grid size and cell size last sent with pane.resize.
    QSize m_sentGrid;
    QSize m_sentCell;
};

} // namespace matute::client
