// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/terminal_view.h"

#include "client/daemon_client.h"
#include "client/theme.h"
#include "common/logging.h"

#include <QPainter>
#include <QPaintEvent>
#include <QTimer>

#include <cmath>

namespace matute::client {

namespace method = protocol::method;

TerminalView::TerminalView(DaemonClient& daemon, QWidget* parent)
    : QWidget(parent)
    , m_daemon(daemon)
    , m_renderer(theme::terminalFont())
    , m_resizeTimer(new QTimer(this))
    , m_blinkTimer(new QTimer(this))
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(80, 40);
    m_resizeTimer->setSingleShot(true);
    m_resizeTimer->setInterval(0);
    m_blinkTimer->setInterval(theme::kCursorBlinkMs);

    connect(m_resizeTimer, &QTimer::timeout, this, [this] {
        sendResize(false);
    });

    connect(m_blinkTimer, &QTimer::timeout, this, [this] {
        m_blinkOn = !m_blinkOn;
        update();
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
    markAllDirty();

    if (pane != 0) {
        scheduleResize();
    }
}

void TerminalView::applyUpdate(const protocol::ScreenUpdate& screen)
{
    if (screen.pane != m_pane) {
        return;
    }

    const ModelDamage damage = m_model.apply(screen);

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

    // New output restarts the blink with the cursor visible.
    m_blinkOn = true;
    updateBlink();
    update();
}

void TerminalView::resendSize()
{
    sendResize(true);
}

void TerminalView::scheduleResize()
{
    m_resizeTimer->start();
}

void TerminalView::sendResize(bool force)
{
    if (m_pane == 0) {
        return;
    }

    const CellMetrics& metrics = m_renderer.metrics();
    const QSize grid = metrics.gridSize(size());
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

void TerminalView::resizeEvent(QResizeEvent* /*event*/)
{
    markAllDirty();
    scheduleResize();
}

bool TerminalView::event(QEvent* event)
{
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
    update();
    QWidget::focusInEvent(event);
}

void TerminalView::focusOutEvent(QFocusEvent* event)
{
    updateBlink();
    update();
    QWidget::focusOutEvent(event);
}

void TerminalView::updateBlink()
{
    const bool blink = hasFocus() && m_model.cursor().blink && m_model.cursor().visible;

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

    const QSize deviceSize(static_cast<int>(std::lround(width() * dpr)), static_cast<int>(std::lround(height() * dpr)));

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
        m_renderer.paintPadding(painter, size(), m_model.colors());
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
        painter.fillRect(rect(), theme::color(theme::kBgTerminal));
        return;
    }

    renderDirtyRows();
    QPainter painter(this);
    painter.drawImage(QPointF(0, 0), m_image);
    const protocol::Cursor& cursor = m_model.cursor();
    const bool showCursor = m_model.following() && cursor.visible && cursor.inViewport && cursor.y < m_model.rows();

    // The cursor is drawn over the blitted image, so blinking never touches rows.
    if (showCursor && (m_blinkOn || !hasFocus())) {
        m_renderer.paintCursor(painter, cursor.y, cursor, m_model.rowAt(m_model.historyRows() + cursor.y), hasFocus(), m_model.colors());
    }
}

} // namespace matute::client
