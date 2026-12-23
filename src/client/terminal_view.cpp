// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/terminal_view.h"

#include "client/daemon_client.h"
#include "client/drop_text.h"
#include "client/find_bar.h"
#include "client/key_map.h"
#include "client/theme.h"
#include "common/logging.h"

#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPointer>
#include <QPushButton>
#include <QTextDocument>
#include <QTimer>
#include <QToolTip>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace matute::client {

namespace method = protocol::method;

namespace {

// Scrollback rows fetched per pane.read_rows request (the grid-ref path costs
// about 0.06 ms per row, docs/protocol.md §5.3).
constexpr int kHistoryPage = 200;

// One wheel notch in QWheelEvent::angleDelta units.
constexpr int kWheelStep = 120;

// The scrollbar: the strip on the right edge that takes the mouse (and that
// "always" keeps free of text), the thumb's width there and its distance
// from the edges, and the least height it shrinks to.
constexpr int kScrollbarWidth = 12;
constexpr int kScrollbarThumbWidth = 8;
constexpr int kScrollbarMargin = 2;
constexpr qreal kScrollbarMinThumb = 24.0;

// The overlay scrollbar away from the pointer: its width, the hold before it
// fades and its resting opacity while scrolled up.
constexpr int kScrollIndicatorWidth = 4;
constexpr int kScrollIndicatorHoldMs = 800;
constexpr qreal kScrollRestingOpacity = 0.55;

// How strong the thumb's color is, and under the pointer or dragged.
constexpr float kScrollbarThumbOpacity = 0.45F;
constexpr float kScrollbarActiveOpacity = 0.70F;

// Find: how long after a key the search runs, and how often it runs again
// while the pane keeps printing under an open find bar.
constexpr int kSearchTypingMs = 120;
constexpr int kSearchRefreshMs = 400;

// Find bar distance from the pane's top and right edges.
constexpr int kFindBarMargin = 8;

// How long a note (showNote) stays, and the marked command's row: the width
// of its bar and how strong its wash is.
constexpr int kNoteMs = 1800;
constexpr int kCommandMarkWidth = 3;
constexpr float kCommandMarkOpacity = 0.14F;

// Opacity of the highlight on every match and on the current one.
constexpr float kMatchOpacity = 0.30F;
constexpr float kCurrentMatchOpacity = 0.60F;

// The schemes a program's link (OSC 8) may open. Anything else (custom
// handlers, javascript:, ...) is ignored: the text shown doesn't say where a
// link goes, so only the plain, expected kinds are followed.
bool isOpenableLink(const QUrl& url)
{
    const QString scheme = url.scheme().toLower();

    if (scheme == QLatin1String("file")) {
        // A file on this machine; one that names another host isn't here.
        return url.host().isEmpty() || url.host() == QLatin1String("localhost");
    }

    return url.isValid() && (scheme == QLatin1String("http") || scheme == QLatin1String("https") || scheme == QLatin1String("mailto"));
}

protocol::MouseButton toButton(Qt::MouseButton button)
{
    switch (button) {
    case Qt::LeftButton:
        return protocol::MouseButton::Left;
    case Qt::MiddleButton:
        return protocol::MouseButton::Middle;
    case Qt::RightButton:
        return protocol::MouseButton::Right;
    default:
        return protocol::MouseButton::None;
    }
}

// The button a drag report names: the first one held, left before middle before right.
protocol::MouseButton heldButton(Qt::MouseButtons buttons)
{
    for (const Qt::MouseButton button : {Qt::LeftButton, Qt::MiddleButton, Qt::RightButton}) {
        if (buttons.testFlag(button)) {
            return toButton(button);
        }
    }

    return protocol::MouseButton::None;
}

} // namespace

TerminalView::TerminalView(DaemonClient& daemon, QWidget* parent)
    : QWidget(parent)
    , m_daemon(daemon)
    , m_renderer(theme::terminalFont())
    , m_resizeTimer(new QTimer(this))
    , m_blinkTimer(new QTimer(this))
    , m_scrollIndicator(new QVariantAnimation(this))
    , m_scrollHold(new QTimer(this))
    , m_searchTimer(new QTimer(this))
    , m_noteTimer(new QTimer(this))
{
    m_noteTimer->setSingleShot(true);
    m_noteTimer->setInterval(kNoteMs);

    connect(m_noteTimer, &QTimer::timeout, this, [this] {
        if (m_note != nullptr) {
            m_note->hide();
        }
    });

    readScrollbarMode();
    setAttribute(Qt::WA_OpaquePaintEvent, theme::terminalBackgroundAlpha() >= 1.0);
    setAttribute(Qt::WA_InputMethodEnabled);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAcceptDrops(true);
    setMinimumSize(80, 40);
    m_resizeTimer->setSingleShot(true);
    m_resizeTimer->setInterval(0);
    m_blinkTimer->setInterval(theme::kCursorBlinkMs);
    m_scrollIndicator->setDuration(theme::kFadeMs * 2);
    m_scrollIndicator->setStartValue(0.0);
    m_scrollIndicator->setEndValue(0.0);
    m_scrollHold->setSingleShot(true);
    m_scrollHold->setInterval(kScrollIndicatorHoldMs);

    connect(m_resizeTimer, &QTimer::timeout, this, [this] {
        sendResize(false);
    });

    m_searchTimer->setSingleShot(true);

    // Shared by typing (short delay, m_searchJump set) and by new output
    // under an open bar (longer delay, the current match is kept).
    connect(m_searchTimer, &QTimer::timeout, this, [this] {
        runSearch(std::exchange(m_searchJump, false));
    });

    connect(m_blinkTimer, &QTimer::timeout, this, [this] {
        m_blinkOn = !m_blinkOn;
        update();
    });

    connect(m_scrollIndicator, &QVariantAnimation::valueChanged, this, [this] {
        update();
    });

    connect(m_scrollHold, &QTimer::timeout, this, [this] {
        // Under the pointer it stays; leaving starts the hold again.
        if (m_scrollbarHovered || m_scrollbarGrab) {
            return;
        }

        m_scrollIndicator->stop();
        m_scrollIndicator->setStartValue(m_scrollIndicator->currentValue());
        m_scrollIndicator->setEndValue(m_model.following() ? 0.0 : kScrollRestingOpacity);
        m_scrollIndicator->setDuration(theme::kFadeMs * 2);
        m_scrollIndicator->start();
    });
}

TerminalView::~TerminalView() = default;

void TerminalView::setPane(protocol::PaneId pane)
{
    if (pane == m_pane) {
        return;
    }

    m_pane = pane;
    m_model.reset();
    m_sentGrid = QSize();
    m_selecting = false;
    m_reportedButtons = Qt::NoButton;
    m_gesturing = false;
    m_fetching = false;
    m_fetchAgain = false;
    m_pressedUrl.reset();
    m_scrollbarGrab.reset();
    m_scrollbarHovered = false;
    clearHoveredUrl();
    closeFind();
    m_scrollHold->stop();
    m_scrollIndicator->stop();
    m_scrollIndicator->setStartValue(0.0);
    m_scrollIndicator->setEndValue(0.0);
    markAllDirty();
    updateJumpButton();

    if (pane != 0) {
        scheduleResize();
    }
}

void TerminalView::applyUpdate(const protocol::ScreenUpdate& screen)
{
    if (screen.pane != m_pane) {
        return;
    }

    const bool wasFollowing = m_model.following();
    const ModelDamage damage = m_model.apply(screen);

    // If the update returned us to live output (e.g. alt-screen switch or
    // reflow), fade out any resting scroll indicator so it doesn't stick.
    if (!wasFollowing && m_model.following()) {
        hideScrollIndicator();
    }

    updateJumpButton();

    // The pointer may rest on the overlay scrollbar while the screen under it
    // changes to one it doesn't serve (a full-screen program started, the
    // history was cleared): it lets go rather than stay shown until the
    // pointer moves.
    if (m_scrollbarHovered && !m_scrollbarGrab && m_scrollbarMode == ScrollbarMode::Overlay && (m_model.historyRows() == 0 || m_model.modes().altScreen)) {
        setScrollbarHovered(false);
    }

    if (m_hoveredUrl && underMouse()) {
        // A program's link was reported for the text as it was: the cells
        // may hold something else now, so it is asked for again rather
        // than left for a click to open.
        if (m_hoveredIsLink) {
            dropHoveredLink();
            m_linkCell.reset();
        }

        updateHoveredUrl(mapFromGlobal(QCursor::pos()), QGuiApplication::keyboardModifiers());
    }

    if (damage.all || m_dirtyRows.size() != m_model.rows() || !m_model.following()) {
        // Scrolled back, the viewport rows sit elsewhere on screen: redraw all.
        markAllDirty();
    } else {
        for (std::size_t y = 0; y < damage.rows.size(); ++y) {
            if (damage.rows[y]) {
                m_dirtyRows[y] = true;
            }
        }
    }

    // Scrolled back, refill rows the update made unknown (cache cleared, or a
    // page dropped as stale because the scrollback was renumbered meanwhile).
    if (!m_model.following()) {
        fetchHistory();
    }

    // The matches under an open find bar go stale with new output: search
    // again soon (not on every update while the pane keeps printing).
    if (findBar() != nullptr && !m_findBar->text().isEmpty() && !m_searchTimer->isActive()) {
        m_searchTimer->start(kSearchRefreshMs);
    }

    // New output restarts the blink with the cursor visible.
    m_blinkOn = true;
    updateBlink();
    update();
}

void TerminalView::resendSize()
{
    sendResize(true);
}

void TerminalView::applySettings()
{
    m_renderer = TerminalRenderer(theme::terminalFont());
    m_renderer.setDevicePixelRatio(devicePixelRatio());
    readScrollbarMode();

    // A translucent background (animation behind) needs what's below painted first.
    setAttribute(Qt::WA_OpaquePaintEvent, theme::terminalBackgroundAlpha() >= 1.0);
    markAllDirty();
    updateBlink();
    scheduleResize();
    placeFindBar();
    placeJumpButton();
    updateJumpButton();
    update();
}

void TerminalView::readScrollbarMode()
{
    const QString& mode = theme::settings().scrollbar;

    if (mode == QLatin1String("always")) {
        m_scrollbarMode = ScrollbarMode::Always;
    } else if (mode == QLatin1String("off")) {
        m_scrollbarMode = ScrollbarMode::Off;
    } else {
        m_scrollbarMode = ScrollbarMode::Overlay;
    }

    // A grab or a hover of the bar as it was doesn't carry over; the overlay
    // it kept shown fades as after a scroll.
    if (m_scrollbarHovered || m_scrollbarGrab) {
        m_scrollbarGrab.reset();
        m_scrollbarHovered = false;
        m_scrollHold->start();
    }
}

int TerminalView::scrollbarGutter() const
{
    return m_scrollbarMode == ScrollbarMode::Always ? kScrollbarWidth : 0;
}

QSize TerminalView::fitGrid() const
{
    return m_renderer.metrics().gridSize(size() - QSize(scrollbarGutter(), 0));
}

void TerminalView::refetchHistory()
{
    m_model.clearHistory();
    fetchHistory();
    repaintAll();
}

void TerminalView::scheduleResize()
{
    m_resizeTimer->start();
}

void TerminalView::sendResize(bool force)
{
    // A view in a hidden tab has a stale size (QStackedLayout only lays out
    // the current page; a page never shown is at the minimum size), so it
    // would shrink the pane's PTY to a few cells. showEvent sends the real
    // grid once the tab is shown.
    if (m_pane == 0 || !isVisible()) {
        return;
    }

    const CellMetrics& metrics = m_renderer.metrics();
    const QSize grid = fitGrid();
    const QSize cell(metrics.cellWidth, metrics.cellHeight);

    if (!force && grid == m_sentGrid && cell == m_sentCell) {
        return;
    }

    m_sentGrid = grid;
    m_sentCell = cell;

    const QJsonObject params{
        {QStringLiteral("pane"), static_cast<qint64>(m_pane)},
        {QStringLiteral("cols"), grid.width()},
        {QStringLiteral("rows"), grid.height()},
        {QStringLiteral("cell_width"), cell.width()},
        {QStringLiteral("cell_height"), cell.height()},
    };

    qCDebug(lcUi) << "pane" << m_pane << "resize to" << grid;
    m_daemon.request(method::kPaneResize, params);
}

void TerminalView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);

    // Sizes aren't sent while hidden: settle the grid (and cell size, after a
    // font change) now, even when showing didn't resize the view.
    scheduleResize();
}

void TerminalView::resizeEvent(QResizeEvent* /*event*/)
{
    markAllDirty();
    scheduleResize();
    placeFindBar();
    placeJumpButton();
}

bool TerminalView::event(QEvent* event)
{
    // Every key belongs to the terminal or to our own binding table, so no
    // Qt shortcut may take one first.
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept();
        return true;
    }

    // Moving to a screen with another scale: new cell metrics, maybe a new grid.
    if (event->type() == QEvent::DevicePixelRatioChange) {
        if (m_renderer.setDevicePixelRatio(devicePixelRatio())) {
            markAllDirty();
            scheduleResize();
        }
    }

    return QWidget::event(event);
}

void TerminalView::focusInEvent(QFocusEvent* event)
{
    m_blinkOn = true;
    updateBlink();
    sendFocus(true);
    update();
    QWidget::focusInEvent(event);

    // Only clicks move the daemon's focus from here; keyboard focus follows
    // the daemon's layout and must not echo back.
    if (event->reason() == Qt::MouseFocusReason && m_pane != 0) {
        Q_EMIT clickedToFocus(m_pane);
    }
}

void TerminalView::setDimmed(bool dimmed)
{
    if (dimmed != m_dimmed) {
        m_dimmed = dimmed;
        update();
    }
}

void TerminalView::setAttention(bool attention)
{
    if (attention != m_attention) {
        m_attention = attention;
        update(0, 0, width(), theme::kAttentionLineWidth);
    }
}

void TerminalView::focusOutEvent(QFocusEvent* event)
{
    m_pressedUrl.reset();
    clearHoveredUrl();
    updateBlink();
    sendFocus(false);
    update();
    QWidget::focusOutEvent(event);
}

void TerminalView::leaveEvent(QEvent* event)
{
    clearHoveredUrl();
    setScrollbarHovered(false);
    QWidget::leaveEvent(event);
}

bool TerminalView::focusNextPrevChild(bool /*next*/)
{
    return false;
}

void TerminalView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Alt) {
        clearHoveredUrl();
    } else if (event->key() == Qt::Key_Control && underMouse()) {
        updateHoveredUrl(mapFromGlobal(QCursor::pos()), event->modifiers() | Qt::ControlModifier);
    }

    if (const auto action = actionForKey(*event)) {
        runAction(*action);
        return;
    }

    // A held shortcut runs its command once, not again on every repeat.
    if (const auto shortcut = customShortcutForKey(*event)) {
        if (!event->isAutoRepeat()) {
            Q_EMIT customShortcutRequested(*shortcut);
        }

        return;
    }

    // A key the find bar's field had no use for arrives here, as its parent:
    // app bindings (above) still work from the field, but what is typed
    // there is never terminal input.
    if (findBar() != nullptr && m_findBar->field()->hasFocus()) {
        return;
    }

    sendKey(*event, event->isAutoRepeat() ? protocol::KeyAction::Repeat : protocol::KeyAction::Press);

    // A lone modifier (Ctrl before Ctrl+Shift+C) keeps the scrolled-back view,
    // so a selection in history can be copied.
    if (!isModifierKey(event->key())) {
        returnToBottom();
    }
}

void TerminalView::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Control) {
        clearHoveredUrl();
    }

    // Auto-repeat arrives as repeated presses; bound keys never reach the terminal.
    if (event->isAutoRepeat() || isBoundKey(*event) || (findBar() != nullptr && m_findBar->field()->hasFocus())) {
        return;
    }

    sendKey(*event, protocol::KeyAction::Release);
}

void TerminalView::sendKey(const QKeyEvent& event, protocol::KeyAction action)
{
    if (m_pane == 0) {
        return;
    }

    protocol::KeyInput key = translateKey(event, action);

    if (key.code.isEmpty() && key.text.isEmpty()) {
        qCDebug(lcUi) << "unmapped key" << event.key() << "scan code" << event.nativeScanCode();
        return;
    }

    key.pane = m_pane;
    m_daemon.notify(method::kPaneInputKey, key.toJson());

    // Typing shows the cursor steadily.
    m_blinkOn = true;
}

void TerminalView::sendFocus(bool focused)
{
    if (m_pane != 0) {
        m_daemon.notify(method::kPaneInputFocus, protocol::FocusInput{m_pane, focused}.toJson());
    }
}

void TerminalView::inputMethodEvent(QInputMethodEvent* event)
{
    if (!event->commitString().isEmpty() && m_pane != 0) {
        m_daemon.notify(method::kPaneInputText, protocol::TextInput{m_pane, event->commitString()}.toJson(false));
        returnToBottom();
    }

    m_preedit = event->preeditString();
    update();
    event->accept();
}

QVariant TerminalView::inputMethodQuery(Qt::InputMethodQuery query) const
{
    switch (query) {
    case Qt::ImEnabled:
        return true;
    case Qt::ImCursorRectangle: {
        // Candidate windows open next to the terminal cursor.
        const protocol::Cursor& cursor = m_model.cursor();
        return m_renderer.metrics().cellRect(cursor.x, cursor.y).toAlignedRect();
    }
    case Qt::ImFont:
        return theme::terminalFont();
    case Qt::ImHints:
        return static_cast<int>(Qt::ImhNoPredictiveText | Qt::ImhNoAutoUppercase | Qt::ImhMultiLine);
    case Qt::ImSurroundingText:
    case Qt::ImCurrentSelection:
        return QString();
    case Qt::ImCursorPosition:
    case Qt::ImAnchorPosition:
        return 0;
    default:
        return QWidget::inputMethodQuery(query);
    }
}

void TerminalView::runAction(Action action)
{
    switch (action) {
    case Action::Copy:
        copySelection(true, false);
        break;
    case Action::Paste:
        pasteText(QGuiApplication::clipboard()->text(QClipboard::Clipboard), false);
        break;
    // A page keeps one row of the previous one in view.
    case Action::ScrollPageUp:
        scrollView(-std::max(1, m_model.rows() - 1));
        break;
    case Action::ScrollPageDown:
        scrollView(std::max(1, m_model.rows() - 1));
        break;
    case Action::ScrollToTop:
        scrollView(-static_cast<int>(std::min<std::uint32_t>(m_model.historyRows(), std::numeric_limits<int>::max())));
        break;
    case Action::ScrollToBottom:
        returnToBottom();
        break;
    case Action::PreviousCommand:
        jumpToPrompt(true);
        break;
    case Action::NextCommand:
        jumpToPrompt(false);
        break;
    case Action::CopyCommand:
        copyCommandText(false);
        break;
    case Action::CopyCommandOutput:
        copyCommandText(true);
        break;
    case Action::Find:
        openFind();
        break;
    default:
        Q_EMIT actionRequested(action);
        break;
    }
}

void TerminalView::pasteText(const QString& text, bool primary)
{
    if (m_pane == 0 || text.isEmpty()) {
        return;
    }

    QString pasted = text;

    // The daemon drops larger pastes; send what fits.
    if (pasted.size() > protocol::kMaxPasteText) {
        qCWarning(lcUi) << "paste truncated from" << pasted.size() << "to" << protocol::kMaxPasteText << "characters";
        pasted.truncate(protocol::kMaxPasteText);

        // Not half of a surrogate pair (it would arrive as U+FFFD).
        if (pasted.back().isHighSurrogate()) {
            pasted.chop(1);
        }
    }

    m_daemon.notify(method::kPaneInputPaste, protocol::TextInput{m_pane, pasted, primary}.toJson(true));
    returnToBottom();
}

void TerminalView::runCommand(const QString& command, bool pressEnter)
{
    if (m_pane == 0 || command.size() > protocol::kMaxInputText) {
        return;
    }

    QStringList lines;

    for (const QString& line : command.split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty()) {
            lines.append(line);
        }
    }

    // Each line as typed text, not a paste (a bracketed paste would show as
    // one block), and Enter as the key it is: the daemon drops control
    // characters from text, and the key is encoded for whatever keyboard
    // mode the program in the pane asked for.
    for (qsizetype i = 0; i < lines.size(); ++i) {
        m_daemon.notify(method::kPaneInputText, protocol::TextInput{m_pane, lines.at(i)}.toJson(false));

        if (!pressEnter && i + 1 == lines.size()) {
            break;
        }

        for (const protocol::KeyAction action : {protocol::KeyAction::Press, protocol::KeyAction::Release}) {
            protocol::KeyInput key;
            key.pane = m_pane;
            key.action = action;
            key.code = QStringLiteral("Enter");
            m_daemon.notify(method::kPaneInputKey, key.toJson());
        }
    }

    returnToBottom();
}

bool TerminalView::acceptDrop(QDropEvent& event) const
{
    const QMimeData* mime = event.mimeData();

    // Always a copy: accepting a move would let the source delete what was
    // dragged (text dragged out of an editor, say).
    if (m_pane == 0 || mime == nullptr || !event.possibleActions().testFlag(Qt::CopyAction) || (!mime->hasUrls() && !mime->hasText())) {
        event.ignore();
        return false;
    }

    event.setDropAction(Qt::CopyAction);
    event.accept();
    return true;
}

void TerminalView::dragEnterEvent(QDragEnterEvent* event)
{
    acceptDrop(*event);
}

void TerminalView::dragMoveEvent(QDragMoveEvent* event)
{
    acceptDrop(*event);
}

void TerminalView::dropEvent(QDropEvent* event)
{
    if (!acceptDrop(*event)) {
        return;
    }

    const QString text = dropPasteText(*event->mimeData());

    if (text.isEmpty()) {
        event->ignore();
        return;
    }

    // The pane dropped onto becomes the focused one, ready for Enter.
    setFocus(Qt::MouseFocusReason);

    pasteText(text, false);
}

void TerminalView::returnToBottom()
{
    // Back at the live output, the last command is the one that counts.
    if (m_markedCommand) {
        m_markedCommand.reset();
        repaintAll();
    }

    if (!m_model.following()) {
        m_model.scrollToBottom();
        hideScrollIndicator();
        updateJumpButton();
        repaintAll();
    }
}

void TerminalView::repaintAll()
{
    markAllDirty();
    update();
}

TerminalView::PointerCell TerminalView::pointerCell(QPointF position) const
{
    const CellMetrics& metrics = m_renderer.metrics();
    const QPointF device((position.x() * metrics.dpr) - metrics.padding, (position.y() * metrics.dpr) - metrics.padding);
    const int cols = std::max<int>(m_model.cols(), 1);
    const int rows = std::max<int>(m_model.rows(), 1);
    const int column = std::clamp(static_cast<int>(std::floor(device.x() / metrics.cellWidth)), 0, cols - 1);
    const int row = std::clamp(static_cast<int>(std::floor(device.y() / metrics.cellHeight)), 0, rows - 1);
    return PointerCell{protocol::ScreenPoint{static_cast<std::uint16_t>(column), m_model.viewTop() + static_cast<std::uint32_t>(row)}, device};
}

std::optional<protocol::ScreenPoint> TerminalView::gridCellAt(QPointF position) const
{
    if (!m_model.ready() || m_model.cols() == 0 || m_model.rows() == 0) {
        return std::nullopt;
    }

    const CellMetrics& metrics = m_renderer.metrics();
    const QPointF device((position.x() * metrics.dpr) - metrics.padding, (position.y() * metrics.dpr) - metrics.padding);
    const int column = static_cast<int>(std::floor(device.x() / metrics.cellWidth));
    const int row = static_cast<int>(std::floor(device.y() / metrics.cellHeight));

    if (column < 0 || column >= int{m_model.cols()} || row < 0 || row >= int{m_model.rows()}) {
        return std::nullopt;
    }

    return protocol::ScreenPoint{static_cast<std::uint16_t>(column), m_model.viewTop() + static_cast<std::uint32_t>(row)};
}

bool TerminalView::reportsMouse(Qt::KeyboardModifiers modifiers) const
{
    return m_model.modes().mouseTracking && !modifiers.testFlag(Qt::ShiftModifier);
}

void TerminalView::sendMouse(protocol::MouseAction action, protocol::MouseButton button, const QMouseEvent& event)
{
    if (m_pane == 0) {
        return;
    }

    const PointerCell pointer = pointerCell(event.position());
    protocol::MouseInput mouse;
    mouse.pane = m_pane;
    mouse.action = action;
    mouse.button = button;
    mouse.mods = modifierBits(event.modifiers());
    mouse.x = pointer.device.x();
    mouse.y = pointer.device.y();
    mouse.buttonsDown = event.buttons() != Qt::NoButton;
    m_daemon.notify(method::kPaneInputMouse, mouse.toJson());
}

void TerminalView::mousePressEvent(QMouseEvent* event)
{
    setFocus(Qt::MouseFocusReason);
    m_buttonsDown |= event->button();

    // While the scrollbar is dragged the other buttons do nothing: a menu or
    // a paste in the middle of a drag would take the release away.
    if (m_scrollbarGrab && event->button() != Qt::LeftButton) {
        return;
    }

    if (event->button() == Qt::LeftButton) {
        // A new press starts over: a grab whose release never arrived is gone.
        m_scrollbarGrab.reset();

        // The scrollbar comes before the text and the program under it.
        if (overScrollbar(event->position(), event->modifiers())) {
            beginScrollbarDrag(event->position().y());
            return;
        }

        // Ctrl+click on a URL opens it on release without selecting or forwarding
        // the press to a mouse-tracking app.
        if (event->modifiers().testFlag(Qt::ControlModifier) && !event->modifiers().testFlag(Qt::AltModifier)) {
            if (const auto cell = gridCellAt(event->position())) {
                // A program's link under the pointer (already underlined) wins
                // over whatever URL its text happens to contain.
                const bool onLink = m_hoveredIsLink && m_hoveredUrl && m_linkCell == cell;

                if (const auto url = onLink ? m_hoveredUrl : urlAtCell(m_model, *cell)) {
                    m_pressedUrl = url->url;
                    m_pressedUrlPosition = event->position();
                    return;
                }
            }
        }
    }

    if (reportsMouse(event->modifiers())) {
        // A Shift selection made over a mouse-tracking program goes away on a
        // plain click like any other, even though the click is the program's:
        // otherwise it stays next to whatever the program selects itself.
        if (event->button() == Qt::LeftButton && m_model.hasSelection()) {
            m_selecting = false;
            m_model.clearSelection();
            update();
        }

        m_reportedButtons |= event->button();
        sendMouse(protocol::MouseAction::Press, toButton(event->button()), *event);
        return;
    }

    // With a gesture bound, a middle press waits for the release to tell a
    // gesture from a click (which still pastes then).
    if (event->button() == Qt::MiddleButton && hasGestureBindings()) {
        m_gesturing = true;
        m_gesture.start(event->position());
        return;
    }

    if (event->button() == Qt::LeftButton) {
        handleSelectionPress(*event);
    } else if (event->button() == Qt::MiddleButton && QGuiApplication::clipboard()->supportsSelection()) {
        pasteText(QGuiApplication::clipboard()->text(QClipboard::Selection), true);
    } else if (event->button() == Qt::RightButton && m_pane != 0) {
        Q_EMIT contextMenuRequested(m_pane, event->globalPosition().toPoint());
    }
}

void TerminalView::mouseDoubleClickEvent(QMouseEvent* event)
{
    // Platforms deliver the second press as well, then this event; presses
    // are counted (and reported) there. A double-click without a press of
    // its button in progress (synthesized events) counts as the press
    // itself. Any button: a middle double-click must not paste a third time
    // or report a press the program never sees released.
    if (!m_buttonsDown.testFlag(event->button())) {
        mousePressEvent(event);
    }

    event->accept();
}

void TerminalView::handleSelectionPress(const QMouseEvent& event)
{
    const protocol::ScreenPoint cell = pointerCell(event.position()).cell;
    const bool sameSpot = m_lastClick.isValid() && m_lastClick.elapsed() < QApplication::doubleClickInterval() && cell == m_lastClickCell;
    m_clicks = sameSpot ? (m_clicks % 3) + 1 : 1;
    m_lastClick.start();
    m_lastClickCell = cell;

    SelectionMode mode = SelectionMode::Character;

    if (m_clicks == 2) {
        mode = SelectionMode::Word;
    } else if (m_clicks == 3) {
        mode = SelectionMode::Line;
    }

    m_model.startSelection(cell, mode, event.modifiers().testFlag(Qt::AltModifier));
    m_selecting = true;
    update();
}

void TerminalView::mouseMoveEvent(QMouseEvent* event)
{
    // A gesture's path. Without the button its release never arrived (the
    // window lost the pointer): the gesture is dropped.
    if (m_gesturing) {
        if (event->buttons().testFlag(Qt::MiddleButton)) {
            m_gesture.move(event->position());
            return;
        }

        m_gesturing = false;
    }

    if (m_scrollbarGrab && event->buttons().testFlag(Qt::LeftButton)) {
        dragScrollbar(event->position().y());
        return;
    }

    // A grab without the button: its release never arrived (the window lost
    // the pointer in the middle of the drag). Moves must not go on scrolling.
    if (m_scrollbarGrab) {
        endScrollbarDrag(event->position(), event->modifiers());
    }

    // Only a free pointer hovers the scrollbar: a selection dragged over it
    // goes on.
    setScrollbarHovered(event->buttons() == Qt::NoButton && overScrollbar(event->position(), event->modifiers()));

    if (m_scrollbarHovered) {
        clearHoveredUrl();
        return;
    }

    updateHoveredUrl(event->position(), event->modifiers());

    if (m_pressedUrl) {
        return;
    }

    if (reportsMouse(event->modifiers())) {
        const protocol::MouseMotion motion = m_model.modes().mouseMotion;
        const bool dragging = event->buttons() != Qt::NoButton;

        if (motion == protocol::MouseMotion::Any || (motion == protocol::MouseMotion::Drag && dragging)) {
            sendMouse(protocol::MouseAction::Motion, heldButton(event->buttons()), *event);
        }

        return;
    }

    if (!m_selecting || !event->buttons().testFlag(Qt::LeftButton)) {
        return;
    }

    // Dragging past the top or bottom edge scrolls (one row per move event).
    if (event->position().y() < 0) {
        scrollView(-1);
    } else if (event->position().y() > height()) {
        scrollView(1);
    }

    m_model.extendSelection(pointerCell(event->position()).cell);
    update();
}

void TerminalView::mouseReleaseEvent(QMouseEvent* event)
{
    m_buttonsDown &= ~event->button();

    if (event->button() == Qt::LeftButton) {
        if (m_scrollbarGrab) {
            endScrollbarDrag(event->position(), event->modifiers());
            return;
        }

        if (m_pressedUrl) {
            const QString url = *m_pressedUrl;
            m_pressedUrl.reset();

            if ((event->position() - m_pressedUrlPosition).manhattanLength() < QApplication::startDragDistance()) {
                Q_EMIT urlActivated(QUrl(url));
            }

            return;
        }
    }

    if (event->button() == Qt::MiddleButton && m_gesturing) {
        m_gesture.move(event->position());
        finishGesture();
        return;
    }

    // Report releases of buttons the program saw pressed, even if Shift is
    // now held or tracking just ended.
    if (m_reportedButtons.testFlag(event->button())) {
        m_reportedButtons &= ~event->button();
        sendMouse(protocol::MouseAction::Release, toButton(event->button()), *event);
        return;
    }

    if (event->button() != Qt::LeftButton || !m_selecting) {
        return;
    }

    m_selecting = false;
    const auto range = m_model.selectionRange();

    // A plain click (no drag) clears the selection.
    if (m_clicks == 1 && range && range->first == range->second) {
        m_model.clearSelection();
        update();
        return;
    }

    const bool copyPrimary = QGuiApplication::clipboard()->supportsSelection();
    const bool copyClipboard = theme::settings().copyOnSelect;

    if (copyPrimary || copyClipboard) {
        copySelection(copyClipboard, copyPrimary);
    }
}

void TerminalView::finishGesture()
{
    m_gesturing = false;

    if (!m_gesture.hasMoved()) {
        if (QGuiApplication::clipboard()->supportsSelection()) {
            pasteText(QGuiApplication::clipboard()->text(QClipboard::Selection), true);
        }

        return;
    }

    // A drag that is no gesture (a turn, a zigzag) does nothing.
    const auto gesture = m_gesture.gesture();

    if (!gesture) {
        return;
    }

    if (const auto action = actionForGesture(*gesture)) {
        runAction(*action);
    } else if (const auto shortcut = customShortcutForGesture(*gesture)) {
        Q_EMIT customShortcutRequested(*shortcut);
    }
}

void TerminalView::wheelEvent(QWheelEvent* event)
{
    // Whole notches only; touchpads deliver fractions that add up.
    m_wheelRemainder += event->angleDelta();
    const int vertical = m_wheelRemainder.y() / kWheelStep;
    const int horizontal = m_wheelRemainder.x() / kWheelStep;
    m_wheelRemainder -= QPoint(horizontal * kWheelStep, vertical * kWheelStep);

    if (vertical == 0 && horizontal == 0) {
        return;
    }

    if (reportsMouse(event->modifiers())) {
        const PointerCell pointer = pointerCell(event->position());
        protocol::MouseInput mouse;
        mouse.pane = m_pane;
        mouse.mods = modifierBits(event->modifiers());
        mouse.x = pointer.device.x();
        mouse.y = pointer.device.y();

        const auto send = [this, &mouse](int steps, protocol::MouseButton positive, protocol::MouseButton negative) {
            mouse.button = steps > 0 ? positive : negative;

            for (int i = 0; i < std::abs(steps); ++i) {
                m_daemon.notify(method::kPaneInputMouse, mouse.toJson());
            }
        };

        send(vertical, protocol::MouseButton::WheelUp, protocol::MouseButton::WheelDown);
        send(horizontal, protocol::MouseButton::WheelLeft, protocol::MouseButton::WheelRight);
        return;
    }

    const int lines = vertical * QApplication::wheelScrollLines();

    // Alternate screen with alternate scroll (1007): the wheel becomes arrows.
    if (m_model.modes().altScreen && m_model.modes().altScroll) {
        protocol::KeyInput arrow;
        arrow.pane = m_pane;
        arrow.code = lines > 0 ? QStringLiteral("ArrowUp") : QStringLiteral("ArrowDown");

        for (int i = 0; i < std::abs(lines); ++i) {
            m_daemon.notify(method::kPaneInputKey, arrow.toJson());
        }

        return;
    }

    // Wheel up (positive) goes back in history.
    scrollView(-lines);
}

void TerminalView::scrollView(int rows)
{
    if (m_model.scrollBy(rows)) {
        clearHoveredUrl();
        pokeScrollIndicator();
        updateJumpButton();
        fetchHistory();
        repaintAll();
    }
}

void TerminalView::pokeScrollIndicator()
{
    if (m_model.historyRows() == 0) {
        return;
    }

    m_scrollIndicator->stop();
    m_scrollIndicator->setStartValue(m_scrollIndicator->currentValue().isValid() ? m_scrollIndicator->currentValue() : QVariant(0.0));
    m_scrollIndicator->setEndValue(1.0);
    m_scrollIndicator->setDuration(theme::kFadeMs);
    m_scrollIndicator->start();
    m_scrollHold->start();
}

void TerminalView::hideScrollIndicator()
{
    if (m_scrollbarHovered || m_scrollbarGrab) {
        return;
    }

    m_scrollHold->stop();
    const qreal current = m_scrollIndicator->currentValue().toReal();

    if (current <= 0.0) {
        m_scrollIndicator->stop();
        return;
    }

    m_scrollIndicator->stop();
    m_scrollIndicator->setStartValue(current);
    m_scrollIndicator->setEndValue(0.0);
    m_scrollIndicator->setDuration(theme::kFadeMs);
    m_scrollIndicator->start();
}

std::optional<QRectF> TerminalView::scrollbarThumb() const
{
    const std::uint32_t history = m_model.historyRows();
    const qreal track = static_cast<qreal>(height()) - (2.0 * kScrollbarMargin);

    if (m_scrollbarMode == ScrollbarMode::Off || history == 0 || track <= 0) {
        return std::nullopt;
    }

    const qreal total = static_cast<qreal>(history) + m_model.rows();

    // Never smaller than the least height, but never more than the track
    // (std::clamp would need the track to be that tall).
    const qreal thumbHeight = std::min(std::max(track * (static_cast<qreal>(m_model.rows()) / total), kScrollbarMinThumb), track);

    // The overlay is thin until the pointer comes to it.
    const bool wide = m_scrollbarMode == ScrollbarMode::Always || m_scrollbarHovered || m_scrollbarGrab.has_value();
    const qreal thumbWidth = wide ? kScrollbarThumbWidth : kScrollIndicatorWidth;

    const qreal progress = static_cast<qreal>(m_model.viewTop()) / history;
    const qreal top = kScrollbarMargin + ((track - thumbHeight) * progress);
    return QRectF(width() - thumbWidth - kScrollbarMargin, top, thumbWidth, thumbHeight);
}

bool TerminalView::overScrollbar(QPointF position, Qt::KeyboardModifiers modifiers) const
{
    if (position.x() < width() - kScrollbarWidth) {
        return false;
    }

    switch (m_scrollbarMode) {
    case ScrollbarMode::Off:
        return false;
    case ScrollbarMode::Always:
        // Its own strip: nothing else is there to click.
        return true;
    case ScrollbarMode::Overlay:
        return m_model.historyRows() > 0 && !m_model.modes().altScreen && !modifiers.testFlag(Qt::ShiftModifier);
    }

    return false;
}

void TerminalView::setScrollbarHovered(bool hovered)
{
    if (hovered == m_scrollbarHovered) {
        return;
    }

    m_scrollbarHovered = hovered;

    if (hovered) {
        // Shown in full; the hold's timeout leaves it alone while hovered.
        pokeScrollIndicator();
    } else if (!m_scrollbarGrab) {
        m_scrollHold->start();
    }

    update();
}

void TerminalView::beginScrollbarDrag(qreal y)
{
    const auto thumb = scrollbarThumb();
    clearHoveredUrl();

    // Nothing to scroll (the "always" strip of a pane without history): the
    // press is still the scrollbar's until its release, so the moves in
    // between don't reach the program as a drag it never saw begin.
    if (!thumb) {
        m_scrollbarGrab = 0.0;
        return;
    }

    if (y >= thumb->top() && y <= thumb->bottom()) {
        m_scrollbarGrab = y - thumb->top();
    } else {
        // On the track: the thumb's middle jumps to the pointer and the drag
        // goes on from there.
        m_scrollbarGrab = thumb->height() / 2.0;
        dragScrollbar(y);
    }

    pokeScrollIndicator();
    update();
}

void TerminalView::dragScrollbar(qreal y)
{
    const auto thumb = scrollbarThumb();

    if (!thumb || !m_scrollbarGrab) {
        return;
    }

    // How far the thumb's top can travel; none when the thumb fills the track.
    const qreal travel = static_cast<qreal>(height()) - (2.0 * kScrollbarMargin) - thumb->height();

    if (travel <= 0) {
        return;
    }

    const qreal progress = std::clamp((y - *m_scrollbarGrab - kScrollbarMargin) / travel, 0.0, 1.0);
    const auto target = static_cast<std::int64_t>(std::llround(progress * m_model.historyRows()));
    scrollView(static_cast<int>(target - std::int64_t{m_model.viewTop()}));
}

void TerminalView::endScrollbarDrag(QPointF position, Qt::KeyboardModifiers modifiers)
{
    m_scrollbarGrab.reset();
    m_scrollbarHovered = overScrollbar(position, modifiers);

    // Let go away from the bar: the overlay fades as after a scroll.
    if (!m_scrollbarHovered) {
        m_scrollHold->start();
    }

    update();
}

void TerminalView::updateHoveredUrl(QPointF position, Qt::KeyboardModifiers modifiers)
{
    if (!modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::AltModifier) || m_selecting) {
        clearHoveredUrl();
        return;
    }

    const auto cell = gridCellAt(position);

    // Each cell is asked about once; the answer arrives later and replaces
    // a URL found in the text (requestHyperlink).
    if (cell != m_linkCell) {
        const bool sameLink = cell && m_hoveredIsLink && m_hoveredUrl && std::ranges::any_of(m_hoveredUrl->spans, [&cell](const DetectedUrl::Span& span) {
            return span.row == cell->y && int{cell->x} >= span.firstColumn && int{cell->x} <= span.lastColumn;
        });

        m_linkCell = cell;

        // Still on the link the daemon reported: nothing new to learn.
        if (sameLink) {
            return;
        }

        if (cell) {
            requestHyperlink(*cell);
        }
    } else if (m_hoveredIsLink) {
        return;
    }

    // Moved off a program's link.
    dropHoveredLink();

    const auto url = cell ? urlAtCell(m_model, *cell) : std::nullopt;

    if (url == m_hoveredUrl) {
        return;
    }

    m_hoveredUrl = url;
    m_hoveredIsLink = false;

    if (m_hoveredUrl) {
        setCursor(Qt::PointingHandCursor);
    } else {
        unsetCursor();
    }

    update();
}

void TerminalView::clearHoveredUrl()
{
    m_linkCell.reset();
    dropHoveredLink();

    if (!m_hoveredUrl) {
        return;
    }

    m_hoveredUrl.reset();
    unsetCursor();
    update();
}

void TerminalView::dropHoveredLink()
{
    if (!m_hoveredIsLink) {
        return;
    }

    QToolTip::hideText();
    m_hoveredUrl.reset();
    m_hoveredIsLink = false;
    unsetCursor();
    update();
}

void TerminalView::requestHyperlink(protocol::ScreenPoint cell)
{
    if (m_pane == 0) {
        return;
    }

    const protocol::PaneId pane = m_pane;
    const QPointer<TerminalView> self(this);
    const protocol::CellRequest request{pane, cell, m_model.historyDropped()};

    m_daemon.request(method::kPaneHyperlink, request.toJson(), [this, self, pane, cell](const DaemonClient::Reply& reply) {
        // The view is gone, shows another pane, or the pointer moved on.
        if (self.isNull() || pane != m_pane || m_linkCell != cell || !reply) {
            return;
        }

        auto link = protocol::Hyperlink::fromJson(reply->toObject());

        // Spans numbered differently from our rows (history dropped in
        // between) would underline the wrong text; the next move asks again.
        if (!link || link->uri.isEmpty() || link->historyDropped != m_model.historyDropped() || !isOpenableLink(QUrl(link->uri))) {
            return;
        }

        DetectedUrl hovered;
        hovered.url = link->uri;

        for (const protocol::Hyperlink::Span& span : link->spans) {
            hovered.spans.push_back(DetectedUrl::Span{span.row, span.firstColumn, span.lastColumn});
        }

        m_hoveredUrl = std::move(hovered);
        m_hoveredIsLink = true;
        setCursor(Qt::PointingHandCursor);

        // The text of such a link doesn't say where it leads; this does.
        // As plain text: a URI may hold markup, which would dress up the
        // address this is here to show.
        QToolTip::showText(QCursor::pos(), Qt::convertFromPlainText(link->uri, Qt::WhiteSpaceNormal), this);

        update();
    });
}

void TerminalView::openFind()
{
    if (m_pane == 0) {
        return;
    }

    if (m_findBar == nullptr) {
        m_findBar = new FindBar(this);

        connect(m_findBar, &FindBar::textChanged, this, [this] {
            // Highlights of the old text would be wrong at once; the new
            // ones follow shortly.
            m_matches.clear();
            m_matchTotal = 0;
            m_currentMatch.reset();
            m_searchSerial += 1;
            updateFindCount();
            update();
            m_searchJump = true;
            m_searchTimer->start(kSearchTypingMs);
        });

        connect(m_findBar, &FindBar::stepRequested, this, &TerminalView::stepMatch);
        connect(m_findBar, &FindBar::closeRequested, this, &TerminalView::closeFind);
    }

    placeFindBar();
    m_findBar->show();
    m_findBar->raise();
    m_findBar->focusField();

    // Opened again with its last text: the screen has changed since.
    if (!m_findBar->text().isEmpty() && m_matches.empty()) {
        runSearch(true);
    }
}

void TerminalView::closeFind()
{
    if (m_findBar == nullptr || m_findBar->isHidden()) {
        return;
    }

    const bool hadFocus = m_findBar->field()->hasFocus();
    m_findBar->hide();
    m_searchTimer->stop();
    m_searchSerial += 1;
    m_matches.clear();
    m_matchTotal = 0;
    m_currentMatch.reset();
    update();

    if (hadFocus) {
        setFocus(Qt::OtherFocusReason);
    }
}

void TerminalView::showSearchResult(protocol::SearchResult result)
{
    m_searchTimer->stop();
    m_searchSerial += 1;
    applySearchResult(std::move(result), true);
}

FindBar* TerminalView::findBar() const
{
    return m_findBar != nullptr && !m_findBar->isHidden() ? m_findBar : nullptr;
}

void TerminalView::placeFindBar()
{
    if (m_findBar != nullptr) {
        m_findBar->move(std::max(kFindBarMargin, width() - scrollbarGutter() - m_findBar->width() - kFindBarMargin), kFindBarMargin);
    }
}

QPushButton* TerminalView::jumpButton() const
{
    return m_jumpButton != nullptr && !m_jumpButton->isHidden() ? m_jumpButton : nullptr;
}

void TerminalView::updateJumpButton()
{
    // Full-screen programs have no history of their own to be scrolled back in.
    const bool wanted = theme::settings().jumpToBottom && m_pane != 0 && m_model.ready() && !m_model.following() && !m_model.modes().altScreen;

    if (!wanted) {
        if (m_jumpButton != nullptr) {
            m_jumpButton->hide();
        }

        return;
    }

    if (m_jumpButton == nullptr) {
        m_jumpButton = new QPushButton(QStringLiteral("\u2193  Bottom"), this);

        m_jumpButton->setCursor(Qt::PointingHandCursor);
        m_jumpButton->setFont(theme::uiFont(theme::kUiSmallPx + 1));

        // Clicking it must not take the keyboard from the terminal.
        m_jumpButton->setFocusPolicy(Qt::NoFocus);

        m_jumpButton->setStyleSheet(
            QStringLiteral("QPushButton { %1 } QPushButton:hover { border-color: %2; }")
                .arg(theme::toolTipStyle(), theme::color(theme::kAccent).name())
        );

        connect(m_jumpButton, &QPushButton::clicked, this, [this] {
            setFocus(Qt::MouseFocusReason);
            returnToBottom();
        });
    }

    // Runs on every screen update: only placed as it appears (resizes and
    // settings changes place it again themselves).
    if (m_jumpButton->isHidden()) {
        placeJumpButton();
        m_jumpButton->show();
        m_jumpButton->raise();
    }
}

void TerminalView::placeJumpButton()
{
    if (m_jumpButton == nullptr) {
        return;
    }

    m_jumpButton->adjustSize();

    // Left of the scrollbar's strip, which takes presses while scrolled back.
    const int right = m_scrollbarMode == ScrollbarMode::Off ? 0 : kScrollbarWidth;
    const int x = std::max(kFindBarMargin, width() - right - m_jumpButton->width() - kFindBarMargin);
    const int y = std::max(kFindBarMargin, height() - m_jumpButton->height() - kFindBarMargin);
    m_jumpButton->move(x, y);
}

void TerminalView::runSearch(bool jump)
{
    if (findBar() == nullptr || m_pane == 0) {
        return;
    }

    const QString text = m_findBar->text();
    const std::uint64_t serial = ++m_searchSerial;

    if (text.isEmpty()) {
        applySearchResult({}, jump);
        return;
    }

    const QPointer<TerminalView> self(this);
    const QJsonObject params{{QStringLiteral("pane"), static_cast<qint64>(m_pane)}, {QStringLiteral("text"), text}};

    m_daemon.request(method::kPaneSearch, params, [this, self, serial, jump](const DaemonClient::Reply& reply) {
        // Superseded by a newer search (or the bar closed, or the view is gone).
        if (self.isNull() || serial != m_searchSerial) {
            return;
        }

        if (!reply) {
            // A daemon from before 1.8 is still running (it survives updates
            // as long as the protocol version stays): it can't search.
            if (m_findBar != nullptr && reply.error().code == static_cast<int>(protocol::ErrorCode::MethodNotFound)) {
                m_findBar->setProblem(QStringLiteral("Restart daemon"));
            }

            return;
        }

        auto result = protocol::SearchResult::fromJson(reply->toObject());

        if (!result) {
            qCWarning(lcUi) << "invalid search result:" << result.error();
            return;
        }

        applySearchResult(std::move(*result), jump);
    });
}

void TerminalView::applySearchResult(protocol::SearchResult result, bool jump)
{
    // The match the bar was on, to stay on it when the same text is searched
    // again after new output (in the new result's row numbering).
    std::optional<protocol::SearchMatch> previous;

    if (!jump && m_currentMatch && *m_currentMatch < m_matches.size()) {
        previous = m_matches.at(*m_currentMatch);
        const std::uint64_t moved = result.historyDropped > m_matchesDropped ? result.historyDropped - m_matchesDropped : 0;

        if (previous->start.y >= moved) {
            previous->start.y = static_cast<std::uint32_t>(previous->start.y - moved);
            previous->end.y = static_cast<std::uint32_t>(previous->end.y - moved);
        } else {
            previous.reset();
        }
    }

    m_matches = std::move(result.matches);
    m_matchTotal = result.total;
    m_matchesDropped = result.historyDropped;
    m_currentMatch.reset();

    if (m_matches.empty()) {
        updateFindCount();
        update();
        return;
    }

    if (previous) {
        const auto same = std::ranges::find(m_matches, *previous);

        if (same != m_matches.end()) {
            showMatch(static_cast<std::size_t>(same - m_matches.begin()), false);
            return;
        }
    }

    // The last match at or above the bottom of the view: what a search from
    // the prompt looks for first. With none there, the first one below.
    const std::uint64_t bottom = std::uint64_t{m_model.viewTop()} + static_cast<std::uint64_t>(std::max<int>(m_model.rows(), 1)) - 1;
    std::size_t index = 0;

    for (std::size_t i = 0; i < m_matches.size(); ++i) {
        const auto row = matchRow(m_matches.at(i).start.y);

        if (row && *row <= bottom) {
            index = i;
        }
    }

    showMatch(index, jump);
}

void TerminalView::stepMatch(bool backward)
{
    if (m_matches.empty()) {
        return;
    }

    const std::size_t count = m_matches.size();
    const std::size_t from = m_currentMatch.value_or(backward ? 0 : count - 1);
    showMatch(backward ? (from + count - 1) % count : (from + 1) % count, true);
}

void TerminalView::showMatch(std::size_t index, bool scroll)
{
    m_currentMatch = index;
    updateFindCount();
    const auto row = matchRow(m_matches.at(index).start.y);
    const std::uint32_t top = m_model.viewTop();
    const int rows = m_model.rows();

    // Out of view: put it in the middle, with its surroundings.
    if (scroll && row && (*row < top || *row >= top + static_cast<std::uint32_t>(rows))) {
        const qint64 target = static_cast<qint64>(*row) - (rows / 2);
        scrollView(static_cast<int>(std::clamp<qint64>(target - static_cast<qint64>(top), std::numeric_limits<int>::min(), std::numeric_limits<int>::max())));
    }

    update();
}

void TerminalView::updateFindCount()
{
    if (m_findBar != nullptr) {
        const int shown = static_cast<int>(m_matches.size());
        const int total = static_cast<int>(std::min<std::uint32_t>(m_matchTotal, std::numeric_limits<int>::max()));
        m_findBar->setCount(m_currentMatch ? static_cast<int>(*m_currentMatch) + 1 : 0, total, shown);
    }
}

std::optional<std::uint32_t> TerminalView::matchRow(std::uint32_t row) const
{
    const std::uint64_t now = m_model.historyDropped();

    // The model can also lag behind the result by an update still on its way.
    if (now >= m_matchesDropped) {
        const std::uint64_t moved = now - m_matchesDropped;
        return row >= moved ? std::optional(static_cast<std::uint32_t>(row - moved)) : std::nullopt;
    }

    const std::uint64_t ahead = std::uint64_t{row} + (m_matchesDropped - now);
    return ahead <= std::numeric_limits<std::uint32_t>::max() ? std::optional(static_cast<std::uint32_t>(ahead)) : std::nullopt;
}

void TerminalView::fetchHistory()
{
    if (m_pane == 0 || m_model.following()) {
        return;
    }

    if (m_fetching) {
        m_fetchAgain = true;
        return;
    }

    const std::vector<std::uint32_t> missing = missingNearView();

    if (missing.empty()) {
        return;
    }

    const std::uint32_t first = missing.front();
    const auto count = static_cast<std::uint16_t>(std::min<std::uint32_t>(missing.back() - first + 1, kHistoryPage));
    m_fetching = true;
    const protocol::PaneId pane = m_pane;

    // The view can be deleted (its pane closed) before the reply arrives; the
    // DaemonClient outlives it and would otherwise call into a dead object.
    const QPointer<TerminalView> self(this);
    const std::uint64_t epoch = m_model.historyEpoch();

    m_daemon.request(method::kPaneReadRows, protocol::ReadRowsRequest{pane, first, count}.toJson(), [this, self, pane, epoch](const DaemonClient::Reply& reply) {
        // A reply for a previous pane: setPane() already reset the fetch
        // state, and a fetch for the new pane may be in flight.
        if (self.isNull() || pane != m_pane) {
            return;
        }

        m_fetching = false;

        // Rows read before the cache was thrown away (a reflow, a cleared
        // scrollback, new colors): they don't belong in it. Ask again.
        if (epoch != m_model.historyEpoch()) {
            m_fetchAgain = false;
            fetchHistory();
            return;
        }

        if (!reply) {
            return;
        }

        auto page = protocol::RowsPage::fromJson(reply->toObject(), m_model.cols());

        if (!page) {
            qCWarning(lcUi) << "invalid scrollback page:" << page.error();
            return;
        }

        // A view taller than one page needs more than one: go on while pages
        // fill rows. A page that filled none (numbered past what is still
        // scrollback here) would only be asked for again and again.
        const std::size_t missingBefore = missingNearView().size();
        m_model.storeHistory(*page);
        repaintAll();
        const bool progressed = missingNearView().size() < missingBefore;

        if (std::exchange(m_fetchAgain, false) || progressed) {
            fetchHistory();
        }
    });
}

std::vector<std::uint32_t> TerminalView::missingNearView() const
{
    // The visible rows plus some margin above, for the next scroll steps.
    const std::uint32_t top = m_model.viewTop();
    const std::uint32_t margin = kHistoryPage / 4;
    const std::uint32_t from = top > margin ? top - margin : 0;
    return m_model.missingHistory(from, m_model.rows() + margin);
}

void TerminalView::copySelection(bool clipboard, bool primary)
{
    const auto range = m_model.selectionRange();

    if (m_pane == 0 || !range || (!clipboard && !primary)) {
        return;
    }

    // The daemon has every row (also scrollback we never fetched) and joins
    // soft-wrapped lines. Our row numbers may lag behind rows it dropped
    // meanwhile; the counter lets it shift them back onto the same text.
    const protocol::SelectionRequest request{
        m_pane,
        range->first,
        range->second,
        m_model.selectionIsRectangle(),
        m_model.historyDropped(),
    };

    m_daemon.request(method::kPaneSelectionText, request.toJson(), [clipboard, primary](const DaemonClient::Reply& reply) {
        if (reply) {
            const QString text = reply->toObject().value(QLatin1String("text")).toString();

            if (!text.isEmpty()) {
                if (primary) {
                    QGuiApplication::clipboard()->setText(text, QClipboard::Selection);
                }

                if (clipboard) {
                    QGuiApplication::clipboard()->setText(text, QClipboard::Clipboard);
                }
            }
        }
    });
}

std::optional<std::uint32_t> TerminalView::markedCommandRow() const
{
    if (!m_markedCommand) {
        return std::nullopt;
    }

    // As matchRow: the model's numbering against the mark's.
    const std::uint64_t now = m_model.historyDropped();

    if (now >= m_markedDropped) {
        const std::uint64_t moved = now - m_markedDropped;
        return *m_markedCommand >= moved ? std::optional(static_cast<std::uint32_t>(*m_markedCommand - moved)) : std::nullopt;
    }

    const std::uint64_t ahead = std::uint64_t{*m_markedCommand} + (m_markedDropped - now);
    return ahead <= std::numeric_limits<std::uint32_t>::max() ? std::optional(static_cast<std::uint32_t>(ahead)) : std::nullopt;
}

void TerminalView::paintCommandMark(QPainter& painter) const
{
    const auto row = markedCommandRow();
    const std::uint32_t top = m_model.viewTop();

    if (!row || *row < top || *row >= top + static_cast<std::uint32_t>(m_model.rows())) {
        return;
    }

    // A wash over the prompt's row and a bar at its start, in the accent color.
    const QRectF area = m_renderer.metrics().cellRect(0, static_cast<int>(*row - top), m_model.cols());
    QColor wash = theme::color(theme::kAccent);
    wash.setAlphaF(kCommandMarkOpacity);
    painter.fillRect(QRectF(0, area.top(), width(), area.height()), wash);
    painter.fillRect(QRectF(0, area.top(), kCommandMarkWidth, area.height()), theme::color(theme::kAccent));
}

void TerminalView::showNote(const QString& text)
{
    if (m_note == nullptr) {
        m_note = new QLabel(this);
        m_note->setAttribute(Qt::WA_TransparentForMouseEvents);
        m_note->setFont(theme::uiFont(theme::kUiSmallPx + 1));
        m_note->setStyleSheet(QStringLiteral("QLabel { %1 }").arg(theme::toolTipStyle()));
    }

    // Below the find bar while that is open in the same corner.
    const int top = m_findBar != nullptr && m_findBar->isVisible() ? m_findBar->geometry().bottom() + kFindBarMargin : kFindBarMargin;
    m_note->setText(text);
    m_note->adjustSize();
    m_note->move(std::max(kFindBarMargin, width() - scrollbarGutter() - m_note->width() - kFindBarMargin), top);
    m_note->show();
    m_note->raise();
    m_noteTimer->start();
}

QString TerminalView::noteText() const
{
    return m_note != nullptr && m_note->isVisible() ? m_note->text() : QString();
}

std::optional<QJsonObject> TerminalView::commandParams()
{
    if (m_pane == 0) {
        return std::nullopt;
    }

    // A full-screen program (an editor, Claude Code) owns its screen: there
    // are no shell commands on it to go to.
    if (m_model.modes().altScreen) {
        showNote(QStringLiteral("Commands are the shell\u2019s: not available in a full-screen program"));
        return std::nullopt;
    }

    QJsonObject params{{QStringLiteral("pane"), static_cast<qint64>(m_pane)}};

    if (m_markedCommand) {
        params.insert(QStringLiteral("row"), static_cast<qint64>(*m_markedCommand));
        params.insert(QStringLiteral("history_dropped"), static_cast<qint64>(m_markedDropped));
    }

    return params;
}

void TerminalView::jumpToPrompt(bool backward)
{
    std::optional<QJsonObject> params = commandParams();

    // From the marked command; without one, from the end (the last command),
    // which nothing comes after.
    if (!params || (!m_markedCommand && !backward)) {
        return;
    }

    params->insert(QStringLiteral("direction"), backward ? QStringLiteral("previous") : QStringLiteral("next"));

    m_daemon.request(method::kPanePromptRow, *params, [this, alive = QPointer<TerminalView>(this), backward](const DaemonClient::Reply& reply) {
        if (alive.isNull()) {
            return;
        }

        if (!reply) {
            showNote(QStringLiteral("Commands need a newer daemon"));
            return;
        }

        const QJsonObject result = reply->toObject();
        const QJsonValue found = result.value(QLatin1String("row"));

        if (!found.isDouble()) {
            // Nothing further down: the newest output, no command marked.
            if (backward) {
                showNote(m_markedCommand ? QStringLiteral("No earlier command") : QStringLiteral("No commands here (the shell marks none)"));
            } else {
                returnToBottom();
            }

            return;
        }

        // On the live screen it is in view at the bottom; returnToBottom
        // drops the old mark, so the new one is set after it.
        const auto dropped = static_cast<std::uint64_t>(result.value(QLatin1String("history_dropped")).toInteger());
        const qint64 moved = static_cast<qint64>(m_model.historyDropped()) - static_cast<qint64>(dropped);
        const qint64 row = found.toInteger() - moved;
        const qint64 top = m_model.viewTop();

        if (std::cmp_greater_equal(row, m_model.historyRows())) {
            returnToBottom();
        } else if (row >= 0 && (row < top || row >= top + m_model.rows())) {
            // Out of view: its prompt becomes the top row.
            scrollView(static_cast<int>(std::clamp<qint64>(row - top, std::numeric_limits<int>::min(), std::numeric_limits<int>::max())));
        }

        m_markedCommand = static_cast<std::uint32_t>(found.toInteger());
        m_markedDropped = dropped;
        repaintAll();
    });
}

void TerminalView::copyCommandText(bool output)
{
    // The marked command; without a mark, the last one run.
    std::optional<QJsonObject> params = commandParams();

    if (!params) {
        return;
    }

    params->insert(QStringLiteral("part"), output ? QStringLiteral("output") : QStringLiteral("command"));

    m_daemon.request(method::kPaneCommandText, *params, [this, alive = QPointer<TerminalView>(this), output](const DaemonClient::Reply& reply) {
        if (alive.isNull()) {
            return;
        }

        if (!reply) {
            showNote(QStringLiteral("Commands need a newer daemon"));
            return;
        }

        const QString text = reply->toObject().value(QLatin1String("text")).toString();

        if (text.isEmpty()) {
            showNote(output ? QStringLiteral("No command output to copy") : QStringLiteral("No command to copy"));
            return;
        }

        QGuiApplication::clipboard()->setText(text, QClipboard::Clipboard);
        const qsizetype lines = text.count(QLatin1Char('\n')) + 1;
        showNote(output ? QStringLiteral("Copied output (%1 %2)").arg(lines).arg(lines == 1 ? QStringLiteral("line") : QStringLiteral("lines")) : QStringLiteral("Copied command"));
    });
}

void TerminalView::updateBlink()
{
    const bool blink = theme::settings().cursorBlink && hasFocus() && m_model.cursor().blink && m_model.cursor().visible;

    if (blink && !m_blinkTimer->isActive()) {
        m_blinkTimer->start();
    } else if (!blink) {
        m_blinkTimer->stop();
        m_blinkOn = true;
    }
}

void TerminalView::markAllDirty()
{
    m_allDirty = true;
}

void TerminalView::ensureImage()
{
    const qreal dpr = devicePixelRatio();

    if (m_renderer.setDevicePixelRatio(dpr)) {
        m_allDirty = true;
        scheduleResize();
    }

    // Rounded up: at a fractional scale the widget can end partway into a
    // device pixel, and an image rounded down would leave that last row or
    // column unpainted (the animated background flashes through it while a
    // split is resized). The excess past the widget is clipped.
    const QSize deviceSize(static_cast<int>(std::ceil(width() * dpr)), static_cast<int>(std::ceil(height() * dpr)));

    if (m_image.size() != deviceSize || m_image.devicePixelRatio() != dpr) {
        m_image = QImage(deviceSize, QImage::Format_ARGB32_Premultiplied);
        m_image.setDevicePixelRatio(dpr);
        m_allDirty = true;
    }
}

void TerminalView::renderDirtyRows()
{
    const int rows = m_model.rows();
    QPainter painter(&m_image);

    if (m_allDirty) {
        // One logical pixel more than the widget, so the fill reaches the
        // image's rounded-up last device row and column (ensureImage).
        m_renderer.paintPadding(painter, size() + QSize(1, 1), m_model.colors());
        m_dirtyRows.assign(static_cast<std::size_t>(rows), true);
        m_allDirty = false;
    }

    const std::uint32_t top = m_model.viewTop();

    for (int y = 0; y < rows; ++y) {
        if (m_dirtyRows[static_cast<std::size_t>(y)]) {
            m_renderer.paintRow(painter, y, m_model.rowAt(top + static_cast<std::uint32_t>(y)), m_model.cols(), m_model.colors());
            m_dirtyRows[static_cast<std::size_t>(y)] = false;
        }
    }
}

void TerminalView::paintEvent(QPaintEvent* /*event*/)
{
    ensureImage();

    if (!m_model.ready()) {
        QPainter painter(this);
        QColor background = theme::color(theme::settings().background);
        background.setAlphaF(static_cast<float>(theme::terminalBackgroundAlpha()));
        painter.fillRect(rect(), background);

        if (m_dimmed) {
            painter.fillRect(rect(), QColor::fromRgbF(0, 0, 0, static_cast<float>(theme::settings().unfocusedDim)));
        }

        paintAttention(painter);
        return;
    }

    renderDirtyRows();
    QPainter painter(this);
    painter.drawImage(QPointF(0, 0), m_image);
    const protocol::Cursor& cursor = m_model.cursor();
    const bool showCursor = m_model.following() && cursor.visible && cursor.inViewport && cursor.y < m_model.rows();

    // The cursor is drawn over the blitted image, so blinking never touches rows.
    if (showCursor && (m_blinkOn || !hasFocus()) && m_preedit.isEmpty()) {
        m_renderer.paintCursor(painter, cursor.y, cursor, m_model.rowAt(m_model.historyRows() + cursor.y), hasFocus(), m_model.colors());
    }

    if (showCursor && !m_preedit.isEmpty()) {
        m_renderer.paintPreedit(painter, cursor, m_preedit, m_model.colors());
    }

    if (m_model.hasSelection()) {
        const std::uint32_t top = m_model.viewTop();

        for (int y = 0; y < int{m_model.rows()}; ++y) {
            if (const auto columns = m_model.selectedColumns(top + static_cast<std::uint32_t>(y))) {
                m_renderer.paintSelection(painter, y, columns->first, columns->second);
            }
        }
    }

    paintMatches(painter);
    paintCommandMark(painter);
    paintHoveredUrl(painter);

    // Over everything (one translucent fill, rows stay untouched).
    if (m_dimmed) {
        painter.fillRect(rect(), QColor::fromRgbF(0, 0, 0, static_cast<float>(theme::settings().unfocusedDim)));
    }

    paintScrollIndicator(painter);
    paintAttention(painter);
}

void TerminalView::paintHoveredUrl(QPainter& painter) const
{
    if (!m_hoveredUrl) {
        return;
    }

    const CellMetrics& metrics = m_renderer.metrics();
    const std::uint32_t top = m_model.viewTop();
    const std::uint32_t bottom = top + m_model.rows();
    const qreal thickness = metrics.lineWidth / metrics.dpr;
    const qreal underlineOffset = metrics.underline / metrics.dpr;
    const QColor color = theme::color(theme::kAccent);

    for (const DetectedUrl::Span& span : m_hoveredUrl->spans) {
        if (span.row < top || span.row >= bottom) {
            continue;
        }

        const int viewRow = static_cast<int>(span.row - top);
        const QRectF area = metrics.cellRect(span.firstColumn, viewRow, span.lastColumn - span.firstColumn + 1);
        painter.fillRect(QRectF(area.left(), area.top() + underlineOffset, area.width(), thickness), color);
    }
}

void TerminalView::paintMatches(QPainter& painter) const
{
    if (m_matches.empty()) {
        return;
    }

    const CellMetrics& metrics = m_renderer.metrics();
    const std::uint32_t top = m_model.viewTop();
    const std::uint32_t bottom = top + static_cast<std::uint32_t>(m_model.rows());
    const int lastColumn = m_model.cols() - 1;
    QColor fill = theme::color(theme::kStateAttention);

    for (std::size_t i = 0; i < m_matches.size(); ++i) {
        const protocol::SearchMatch& match = m_matches.at(i);
        const auto first = matchRow(match.start.y);
        const auto last = matchRow(match.end.y);

        if (!first || !last || *last < top || *first >= bottom) {
            continue;
        }

        const bool current = m_currentMatch == i;
        fill.setAlphaF(current ? kCurrentMatchOpacity : kMatchOpacity);

        // One rectangle per row: a match in a wrapped line runs to the end
        // of its first row and on from the start of the next.
        for (std::uint32_t row = std::max(*first, top); row <= *last && row < bottom; ++row) {
            const int from = row == *first ? match.start.x : 0;
            const int to = std::min(row == *last ? int{match.end.x} : lastColumn, lastColumn);

            if (to < from) {
                continue;
            }

            const QRectF area = metrics.cellRect(from, static_cast<int>(row - top), to - from + 1);
            painter.fillRect(area, fill);

            if (current) {
                const qreal line = metrics.lineWidth / metrics.dpr;
                painter.setPen(QPen(theme::color(theme::kStateAttention), line));
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(area.adjusted(line / 2, line / 2, -line / 2, -line / 2));
            }
        }
    }
}

void TerminalView::paintScrollIndicator(QPainter& painter) const
{
    // In its own strip the bar is always there; the overlay fades in and out.
    const qreal opacity = m_scrollbarMode == ScrollbarMode::Always ? 1.0 : m_scrollIndicator->currentValue().toReal();
    const auto thumb = scrollbarThumb();

    if (!thumb || opacity <= 0) {
        return;
    }

    const bool active = m_scrollbarHovered || m_scrollbarGrab.has_value();
    QColor color = theme::color(theme::kTextMuted);
    color.setAlphaF((active ? kScrollbarActiveOpacity : kScrollbarThumbOpacity) * static_cast<float>(opacity));
    const qreal radius = thumb->width() / 2.0;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(*thumb, radius, radius);
    painter.restore();
}

void TerminalView::paintAttention(QPainter& painter) const
{
    // Not dimmed: the pane wants the user even when it isn't focused.
    if (m_attention) {
        painter.fillRect(QRect(0, 0, width(), theme::kAttentionLineWidth), theme::color(theme::kStateAttention));
    }
}

} // namespace matute::client
