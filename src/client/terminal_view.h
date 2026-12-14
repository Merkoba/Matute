// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/key_bindings.h"
#include "client/screen_model.h"
#include "client/terminal_renderer.h"
#include "client/url_detect.h"
#include "protocol/messages.h"

#include <QClipboard>
#include <QElapsedTimer>
#include <QImage>
#include <QUrl>
#include <QWidget>

#include <optional>
#include <vector>

class QTimer;
class QVariantAnimation;

namespace matute::client {

class DaemonClient;

// Shows one pane: applies its screen updates to a ScreenModel, repaints the
// changed rows into a backing image at device resolution and blits it, draws
// the cursor and IME preedit on top, and tells the daemon its grid size
// (pane.resize) when the widget or the font metrics change. Keys go through
// the app bindings first, then to the daemon as pane.input.key; IME commits
// as pane.input.text; focus changes as pane.input.focus. The mouse goes to
// the program while it tracks the mouse (unless Shift is held); otherwise it
// selects (drag, double-click word, triple-click line, Alt for a rectangle),
// middle-click pastes the primary selection and the wheel scrolls history,
// fetched on demand with pane.read_rows. Dropped files paste their paths.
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

    // Runs a view-local action (Copy, Paste, Scroll*) or forwards it.
    void runAction(Action action);

    [[nodiscard]] const ScreenModel& model() const { return m_model; }
    [[nodiscard]] const CellMetrics& metrics() const { return m_renderer.metrics(); }

    // The grid last sent with pane.resize (empty until the first one).
    [[nodiscard]] QSize sentGrid() const { return m_sentGrid; }

Q_SIGNALS:
    // A bound key for a window-level action (new tab, splits, ...); the
    // view handles only Copy and Paste itself.
    void actionRequested(matute::client::Action action);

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
    void paintScrollIndicator(QPainter& painter) const;
    void paintAttention(QPainter& painter) const;

    void markAllDirty();

    // Cursor blinking runs only while focused and the program asks for it.
    void updateBlink();

    // Updates the Ctrl-hovered URL underline and cursor shape.
    void updateHoveredUrl(QPointF position, Qt::KeyboardModifiers modifiers);
    void clearHoveredUrl();

    // Shows the scrollback indicator, then fades to resting opacity (or 0 at
    // bottom); hideScrollIndicator fades it out immediately when back at live.
    void pokeScrollIndicator();
    void hideScrollIndicator();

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

    // Copies the selection's text (from the daemon) to the requested clipboards.
    void copySelection(bool clipboard, bool primary);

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

    // A read_rows request is in flight; another one follows if needed.
    bool m_fetching = false;
    bool m_fetchAgain = false;

    // The fetch in flight was sent before refetchHistory(): its rows are dropped.
    bool m_fetchStale = false;

    // Ctrl-hovered URL (underlined with pointing-hand cursor) and a pending
    // Ctrl+left press on a URL waiting for release.
    std::optional<DetectedUrl> m_hoveredUrl;
    std::optional<QString> m_pressedUrl;
    QPointF m_pressedUrlPosition;

    // Thin overlay scrollback thumb on the right edge.
    QVariantAnimation* m_scrollIndicator;
    QTimer* m_scrollHold;

    // The grid size and cell size last sent with pane.resize.
    QSize m_sentGrid;
    QSize m_sentCell;
};

} // namespace matute::client
