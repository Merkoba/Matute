// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/tab_peek.h"

#include "client/controls.h"
#include "client/daemon_client.h"
#include "client/terminal_area.h"
#include "client/terminal_view.h"
#include "client/theme.h"
#include "protocol/messages.h"

#include <QEvent>
#include <QFontMetricsF>
#include <QJsonArray>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSize>
#include <QTimer>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

namespace matute::client {

namespace {

// Room around the card for its shadow; the arrow lies in the left one.
constexpr int kMargin = theme::kShadowRadius + theme::kShadowOffset;

// How far the arrow sticks out of the card, and its half height.
constexpr qreal kArrow = 11;

// The card's left edge from the terminal area's: the arrow's tip ends a
// couple of pixels short of the sidebar.
constexpr int kGap = 13;

// Kept free between the card and the terminal area's other edges.
constexpr int kEdge = 12;

constexpr int kHeaderHeight = 32;
constexpr int kHeaderPadding = 14;

// The screen inside the card, inset from its edges.
constexpr int kInset = 8;
constexpr qreal kScreenRadius = 6;

constexpr int kMinWidth = 320;

// The card's size in terminal cells for tabs.peek-size, columns by rows
// (less when the window is smaller).
QSize cardCells()
{
    const QString& size = theme::settings().tabPeekSize;

    if (size == QLatin1String("small")) {
        return {70, 12};
    }

    if (size == QLatin1String("large")) {
        return {140, 30};
    }

    return {100, 20};
}

// A row with nothing to see: no text, no background, nothing inverted.
bool blankRow(const Row* row)
{
    if (row == nullptr) {
        return true;
    }

    return std::ranges::all_of(row->runs, [](const StyledRun& styled) {
        const bool spaces = std::ranges::all_of(styled.run.text, [](QChar c) {
            return c.isSpace();
        });

        return spaces && !styled.style.bg && !styled.style.has(protocol::styleflag::kInverse);
    });
}

} // namespace

TabPeek::TabPeek(
    DaemonClient& daemon,
    TerminalArea& area,
    TabList& tabs,
    const protocol::Layout& layout,
    const std::map<protocol::PaneId, PaneInfo>& panes,
    QWidget* window
)
    : QWidget(window)
    , m_daemon(daemon)
    , m_area(area)
    , m_tabs(tabs)
    , m_renderer(theme::terminalFont())
    , m_openTimer(new QTimer(this))
    , m_closeTimer(new QTimer(this))
    , m_fade(new QVariantAnimation(this))
    , m_layout(layout)
    , m_panes(panes)
{
    hide();
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::PointingHandCursor);
    m_openTimer->setSingleShot(true);
    m_openTimer->setInterval(kOpenDelayMs);
    m_closeTimer->setSingleShot(true);
    m_closeTimer->setInterval(kCloseDelayMs);
    m_fade->setDuration(theme::kFadeMs);
    m_fade->setEasingCurve(QEasingCurve::OutCubic);
    m_fade->setStartValue(0.0);
    m_fade->setEndValue(1.0);
    connect(m_openTimer, &QTimer::timeout, this, &TabPeek::open);

    // The pointer went to neither the card nor another row.
    connect(m_closeTimer, &QTimer::timeout, this, [this] {
        if (m_row == 0 && !underMouse()) {
            dismiss();
        }
    });

    connect(m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_opacity = value.toReal();
        update();
    });

    // Every update reaches the pane's view first (TerminalArea is connected
    // before this), so the model is current here.
    connect(&m_daemon, &DaemonClient::screenUpdate, this, [this](const protocol::ScreenUpdate& update) {
        if (isVisible() && update.pane == m_pane) {
            refresh();
        }
    });

    window->installEventFilter(this);
    m_tabs.installEventFilter(this);
}

TabPeek::~TabPeek() = default;

void TabPeek::hoverChanged(protocol::TabId row, protocol::TabId target)
{
    m_row = row;
    m_target = target;

    // Off: no timers either (a card still open closes on settings changes).
    if (!theme::settings().tabPeek) {
        return;
    }

    if (row == 0) {
        m_openTimer->stop();

        if (isVisible()) {
            m_closeTimer->start();
        }

        return;
    }

    m_closeTimer->stop();

    // Once a card is open the next row's opens at once, like tooltips do.
    if (isVisible()) {
        open();
    } else {
        m_openTimer->start();
    }
}

void TabPeek::layoutChanged()
{
    paneInfoChanged();
}

void TabPeek::paneInfoChanged()
{
    if (isVisible()) {
        open();

        // The header (tab name, the agent's message) may say something else.
        update();
    }
}

void TabPeek::showFor(protocol::TabId row, protocol::TabId target)
{
    m_row = row;
    m_target = target;
    open();

    // Screenshots and tests look at it at once.
    m_fade->stop();
    m_opacity = 1;
}

void TabPeek::dismiss()
{
    m_openTimer->stop();
    m_closeTimer->stop();
    m_fade->stop();
    hide();
    m_pane = 0;
    watch(0);
}

void TabPeek::open()
{
    // The tab you are on needs no peek.
    if (!theme::settings().tabPeek || m_row == 0 || m_target == m_layout.activeTab) {
        dismiss();
        return;
    }

    const protocol::PaneId pane = pickPane();

    if (pane == 0 || m_area.viewFor(pane) == nullptr) {
        dismiss();
        return;
    }

    if (!isVisible()) {
        // The font may have changed since the last card (settings, zoom).
        m_renderer = TerminalRenderer(theme::terminalFont());
        m_opacity = 0;
        m_fade->start();
        show();
        raise();
    }

    m_pane = pane;
    m_screenDirty = true;
    watch(pane);
    refresh();
}

protocol::PaneId TabPeek::pickPane() const
{
    const auto tab = std::ranges::find(m_layout.tabs, m_target, &protocol::TabLayout::id);

    if (tab == m_layout.tabs.end()) {
        return 0;
    }

    // The pane the row's ring is about, so the card shows what it means.
    const protocol::PaneId urgent = mostUrgentPane(*tab, m_panes);

    if (urgent != 0) {
        const protocol::AgentState state = m_panes.at(urgent).agentState;

        if (state == protocol::AgentState::NeedsInput || state == protocol::AgentState::Done || state == protocol::AgentState::Working) {
            return urgent;
        }
    }

    if (tab->focusedPane != 0 && protocol::containsPane(tab->root, tab->focusedPane)) {
        return tab->focusedPane;
    }

    const std::vector<protocol::PaneId> panes = protocol::panesInOrder(tab->root);
    return panes.empty() ? 0 : panes.front();
}

void TabPeek::watch(protocol::PaneId pane)
{
    if (pane == m_watched) {
        return;
    }

    m_watched = pane;

    if (m_daemon.state() != DaemonClient::State::Attached) {
        return;
    }

    // A daemon from before the peek refuses this; the card then shows the
    // screen as it was when the tab was last on screen.
    const QJsonArray panes = pane != 0 ? QJsonArray{static_cast<qint64>(pane)} : QJsonArray();
    m_daemon.request(protocol::method::kSessionWatch, {{QStringLiteral("panes"), panes}});
}

const ScreenModel* TabPeek::model() const
{
    const TerminalView* view = m_pane != 0 ? m_area.viewFor(m_pane) : nullptr;
    return view != nullptr ? &view->model() : nullptr;
}

TabPeek::Content TabPeek::measure(int rows) const
{
    const ScreenModel* screen = model();

    if (screen == nullptr || !screen->ready() || screen->rows() == 0) {
        return {};
    }

    // The live screen, wherever the view itself is scrolled to.
    const std::uint32_t top = screen->historyRows();
    const protocol::Cursor& cursor = screen->cursor();
    int last = -1;

    for (int y = screen->rows() - 1; y >= 0; --y) {
        if (!blankRow(screen->rowAt(top + static_cast<std::uint32_t>(y)))) {
            last = y;
            break;
        }
    }

    if (cursor.visible && cursor.inViewport) {
        last = std::max(last, int{cursor.y});
    }

    // The rows up to the last one that shows something; a screen with
    // fewer than that from its top, the rest left blank below.
    Content content;
    content.count = std::min(rows, int{screen->rows()});
    content.first = std::max(0, last + 1 - content.count);
    return content;
}

void TabPeek::refresh()
{
    QWidget* window = parentWidget();
    const QRect row = m_tabs.rowRect(m_row);

    // The row scrolled out of the list or went away, or the sidebar did.
    if (m_pane == 0 || window == nullptr || row.isNull() || !m_tabs.isVisible()) {
        dismiss();
        return;
    }

    m_renderer.setDevicePixelRatio(devicePixelRatioF());
    const CellMetrics& metrics = m_renderer.metrics();
    const qreal cellWidth = metrics.cellWidth / metrics.dpr;
    const qreal cellHeight = metrics.cellHeight / metrics.dpr;
    const qreal padding = metrics.padding / metrics.dpr;
    const QRect area(m_area.mapTo(window, QPoint(0, 0)), m_area.size());
    const int rowCenter = m_tabs.mapTo(window, row.center()).y();
    const int left = area.left() + kGap;
    const int maxWidth = std::max(kMinWidth, area.right() - kEdge - left);
    const int maxHeight = std::max(kHeaderHeight * 2, area.height() - (2 * kEdge));

    // Every card has the same size (tabs.peek-size), or what of it fits in
    // the terminal area; a wider pane is cut on the right.
    const QSize cells = cardCells();
    const int rowsFit = std::max(1, static_cast<int>((maxHeight - kHeaderHeight - kInset - (2 * padding)) / cellHeight));
    const int rows = std::min(cells.height(), rowsFit);
    m_content = measure(rows);
    const int screenWidth = static_cast<int>(std::ceil((cells.width() * cellWidth) + (2 * padding)));
    const int screenHeight = static_cast<int>(std::ceil((rows * cellHeight) + (2 * padding)));
    const int width = std::clamp(screenWidth + (2 * kInset), kMinWidth, maxWidth);
    const int height = kHeaderHeight + screenHeight + kInset;

    // The arrow, as high on the card as its corner allows, sits level with
    // the row; for rows low in the list the card stops at the bottom of the
    // area and the arrow slides down its edge instead.
    const int wantedTop = rowCenter - theme::kRadiusCard - static_cast<int>(kArrow) - 4;
    const int top = std::max(area.top() + kEdge, std::min(wantedTop, area.bottom() - kEdge - height));

    const QRect geometry(left - kMargin, top - kMargin, width + (2 * kMargin), height + (2 * kMargin));

    // The arrow keeps pointing at the row, within the card's straight edge.
    const qreal lowest = kMargin + theme::kRadiusCard + kArrow;
    const qreal highest = kMargin + height - theme::kRadiusCard - kArrow;
    const qreal arrowY = std::clamp(static_cast<qreal>(rowCenter - (top - kMargin)), lowest, std::max(lowest, highest));
    m_screenDirty = true;

    // Most refreshes are new output: only the screen is painted again.
    if (geometry == this->geometry() && arrowY == m_arrowY && !m_outline.isEmpty()) {
        update(screenRect().toAlignedRect());
        return;
    }

    setGeometry(geometry);
    m_arrowY = arrowY;
    const QRectF card = cardRect();
    QPainterPath arrow;
    arrow.moveTo(card.left() + 1, m_arrowY - kArrow);
    arrow.lineTo(card.left() - kArrow, m_arrowY);
    arrow.lineTo(card.left() + 1, m_arrowY + kArrow);
    arrow.closeSubpath();
    m_outline = QPainterPath();
    m_outline.addRoundedRect(card, theme::kRadiusCard, theme::kRadiusCard);
    m_outline = m_outline.united(arrow);
    update();
}

QRectF TabPeek::cardRect() const
{
    return QRectF(rect()).adjusted(kMargin, kMargin, -kMargin, -kMargin);
}

QRectF TabPeek::screenRect() const
{
    const QRectF card = cardRect();
    return {card.left() + kInset, card.top() + kHeaderHeight, card.width() - (2 * kInset), card.height() - kHeaderHeight - kInset};
}

void TabPeek::renderScreen(QSize logicalSize)
{
    const ScreenModel* screen = model();
    const CellMetrics& metrics = m_renderer.metrics();
    const qreal dpr = metrics.dpr;
    const QSize pixels(static_cast<int>(std::lround(logicalSize.width() * dpr)), static_cast<int>(std::lround(logicalSize.height() * dpr)));
    m_screenDirty = false;

    if (m_screen.size() != pixels || m_screen.devicePixelRatio() != dpr) {
        m_screen = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
        m_screen.setDevicePixelRatio(dpr);
    }

    m_screen.fill(Qt::transparent);

    if (screen == nullptr || m_content.count == 0) {
        return;
    }

    // The rows are painted the way the pane's view paints them, shifted up
    // so the first shown row lands at the top.
    const protocol::ScreenColors& colors = screen->colors();
    QPainter rows(&m_screen);
    m_renderer.paintPadding(rows, logicalSize, colors);
    rows.translate(0, -(m_content.first * metrics.cellHeight) / dpr);
    const std::uint32_t top = screen->historyRows();

    for (int y = m_content.first; y < m_content.first + m_content.count; ++y) {
        m_renderer.paintRow(rows, y, screen->rowAt(top + static_cast<std::uint32_t>(y)), screen->cols(), colors);
    }

    const protocol::Cursor& cursor = screen->cursor();

    if (cursor.visible && cursor.inViewport && cursor.y >= m_content.first && cursor.y < m_content.first + m_content.count) {
        m_renderer.paintCursor(rows, cursor.y, cursor, screen->rowAt(top + cursor.y), false, colors);
    }
}

void TabPeek::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(m_opacity);
    const QRectF card = cardRect();
    paintShadow(painter, card, theme::kRadiusCard);

    // The card and its arrow as one outline, so the border runs around both.
    painter.setPen(QPen(theme::color(theme::kBorder), 1));
    painter.setBrush(theme::color(theme::kBgCard));
    painter.drawPath(m_outline);

    // Header: the tab's name, then what its pane is doing (the agent's
    // message, else the pane's title or directory).
    const auto tab = std::ranges::find(m_layout.tabs, m_target, &protocol::TabLayout::id);
    const QString name = tab != m_layout.tabs.end() && !tab->name.isEmpty() ? tab->name : QStringLiteral("Terminal");
    QString detail;

    if (const auto info = m_panes.find(m_pane); info != m_panes.end()) {
        detail = agentSummary(info->second);

        if (detail.isEmpty()) {
            detail = !info->second.title.isEmpty() ? info->second.title : displayDirectory(info->second.cwd);
        }
    }

    const QFont nameFont = theme::uiFont(theme::kUiTextPx, QFont::DemiBold);
    const QFont detailFont = theme::uiFont(theme::kUiTextPx);
    const QFontMetricsF nameMetrics(nameFont);
    const QFontMetricsF detailMetrics(detailFont);
    const qreal textWidth = card.width() - (2 * kHeaderPadding);
    const QString shownName = nameMetrics.elidedText(name, Qt::ElideRight, textWidth * 0.6);
    const qreal nameWidth = nameMetrics.horizontalAdvance(shownName);
    const QRectF header(card.left() + kHeaderPadding, card.top(), textWidth, kHeaderHeight);
    painter.setPen(theme::color(theme::kText));
    painter.setFont(nameFont);
    painter.drawText(header, Qt::AlignLeft | Qt::AlignVCenter, shownName);

    if (!detail.isEmpty()) {
        const qreal gap = 8;
        const QRectF rest = header.adjusted(nameWidth + gap, 0, 0, 0);
        painter.setPen(theme::color(theme::kTextMuted));
        painter.setFont(detailFont);
        painter.drawText(rest, Qt::AlignLeft | Qt::AlignVCenter, detailMetrics.elidedText(detail, Qt::ElideRight, rest.width()));
    }

    // The screen, on the pane's own (opaque) background.
    const QRectF screenArea = screenRect();
    const ScreenModel* screen = model();
    const protocol::ScreenColors colors = screen != nullptr ? screen->colors() : protocol::ScreenColors{};
    QPainterPath clip;
    clip.addRoundedRect(screenArea, kScreenRadius, kScreenRadius);
    painter.setClipPath(clip);
    painter.fillRect(screenArea, QColor(colors.background.r, colors.background.g, colors.background.b));

    if (screen == nullptr || m_content.count == 0) {
        painter.setPen(theme::color(theme::kTextMuted));
        painter.setFont(detailFont);
        painter.drawText(screenArea, Qt::AlignCenter, QStringLiteral("Waiting for the screen\u2026"));
        return;
    }

    if (m_screenDirty) {
        renderScreen(screenArea.size().toSize());
    }

    painter.drawImage(screenArea.topLeft(), m_screen);
}

void TabPeek::mousePressEvent(QMouseEvent* event)
{
    // Going there first: the pane is still watched when its tab becomes
    // the active one, so the daemon has no full screen to send again.
    if (event->button() == Qt::LeftButton && cardRect().adjusted(-kArrow, 0, 0, 0).contains(event->position())) {
        Q_EMIT paneRequested(m_pane);
    }

    dismiss();
}

void TabPeek::enterEvent(QEnterEvent* event)
{
    m_closeTimer->stop();
    QWidget::enterEvent(event);
}

void TabPeek::leaveEvent(QEvent* event)
{
    if (m_row == 0) {
        m_closeTimer->start();
    }

    QWidget::leaveEvent(event);
}

bool TabPeek::eventFilter(QObject* watched, QEvent* event)
{
    if (isVisible()) {
        const QEvent::Type type = event->type();

        // Scrolling the list moves the row from under the arrow, and a
        // window in the background shows no peek.
        if ((watched == &m_tabs && type == QEvent::Wheel) || (watched == parentWidget() && type == QEvent::WindowDeactivate)) {
            dismiss();
        } else if (watched == parentWidget() && type == QEvent::Resize) {
            refresh();
        }
    }

    return QWidget::eventFilter(watched, event);
}

} // namespace matute::client
