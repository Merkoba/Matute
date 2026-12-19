// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/pane_frame.h"

#include "client/controls.h"
#include "client/key_bindings.h"
#include "client/splitter.h"
#include "client/terminal_view.h"
#include "client/theme.h"

#include <QApplication>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QSplitterHandle>
#include <QStyleHints>
#include <QVBoxLayout>


namespace matute::client {

namespace {

constexpr int kCloseSize = 20;
constexpr int kTextInset = 10;
constexpr int kLabelGap = 8;

} // namespace

PaneHeader::PaneHeader(QWidget* parent)
    : QWidget(parent)
    , m_close(new IconButton(Icon::X, this))
{
    setFocusPolicy(Qt::NoFocus);
    setFixedHeight(theme::kPaneHeaderHeight);
    m_close->setFixedSize(kCloseSize, kCloseSize);
    refreshShortcut();
    connect(m_close, &QAbstractButton::clicked, this, &PaneHeader::closeClicked);
}

PaneHeader::~PaneHeader() = default;

void PaneHeader::refreshShortcut()
{
    m_close->setAction(QStringLiteral("Close Pane"), shortcutText(Action::ClosePane));
}

void PaneHeader::setLabels(const QString& title, const QString& cwd)
{
    if (title != m_title || cwd != m_cwd) {
        m_title = title;
        m_cwd = cwd;
        update();
    }
}

void PaneHeader::setFocused(bool focused)
{
    if (focused != m_focused) {
        m_focused = focused;
        update();
    }
}

QSize PaneHeader::sizeHint() const
{
    return {0, theme::kPaneHeaderHeight};
}

void PaneHeader::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgSidebar));
    painter.fillRect(QRect(0, height() - 1, width(), 1), theme::color(theme::kBorder));

    // Title first (elided on the right), then the directory in what is left
    // (elided on the left so its last segment stays visible).
    const qreal left = kTextInset;
    const qreal right = m_close->geometry().left() - kLabelGap;
    const QRectF line(left, 0, right - left, height() - 1);
    const QFont titleFont = theme::uiFont(theme::kUiSmallPx + 1, m_focused ? QFont::Medium : QFont::Normal);
    const QFont cwdFont = theme::uiFont(theme::kUiSmallPx);
    const QFontMetricsF titleMetrics(titleFont);
    const QFontMetricsF cwdMetrics(cwdFont);
    const QString title = titleMetrics.elidedText(m_title, Qt::ElideRight, line.width());
    painter.setFont(titleFont);
    painter.setPen(theme::color(m_focused ? theme::kText : theme::kTextMuted));
    painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, title);
    const qreal cwdLeft = left + titleMetrics.horizontalAdvance(title) + kLabelGap;

    if (!m_cwd.isEmpty() && cwdLeft < right) {
        const QRectF cwdArea(cwdLeft, 0, right - cwdLeft, height() - 1);
        painter.setFont(cwdFont);
        painter.setPen(theme::color(theme::kTextMuted));
        painter.drawText(cwdArea, Qt::AlignLeft | Qt::AlignVCenter, cwdMetrics.elidedText(m_cwd, Qt::ElideLeft, cwdArea.width()));
    }
}

void PaneHeader::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_press = event->globalPosition();
        Q_EMIT pressed();
    } else if (event->button() == Qt::RightButton) {
        if (m_dragging) {
            // A right press during a drag calls it off.
            cancelDrag();
        } else if (QSplitterHandle* handle = Splitter::handleAbove(parentWidget())) {
            // The bar stands in for the divider above it: its menu opens here.
            forwardMouseEvent(*handle, *event);
        }
    }

    QWidget::mousePressEvent(event);
}

void PaneHeader::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_press || !event->buttons().testFlag(Qt::LeftButton)) {
        QWidget::mouseMoveEvent(event);
        return;
    }

    // A plain click only focuses: the drag starts once the pointer has moved
    // past the drag distance.
    if (!m_dragging) {
        const QPointF moved = event->globalPosition() - *m_press;

        if (moved.manhattanLength() < QGuiApplication::styleHints()->startDragDistance()) {
            return;
        }

        // The terminal has the keyboard: Escape is caught on its way there.
        m_dragging = true;
        setCursor(Qt::ClosedHandCursor);
        qApp->installEventFilter(this);
    }

    Q_EMIT dragMoved(event->globalPosition().toPoint());
}

void PaneHeader::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        const bool dropped = m_dragging;
        m_press.reset();

        if (dropped) {
            m_dragging = false;
            unsetCursor();
            qApp->removeEventFilter(this);
            Q_EMIT dragDropped(event->globalPosition().toPoint());
        }
    }

    QWidget::mouseReleaseEvent(event);
}

void PaneHeader::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseDoubleClickEvent(event);
        return;
    }

    // The second press focuses like the first; no drag starts from it.
    m_press.reset();
    Q_EMIT pressed();
    Q_EMIT doubleClicked();
}

void PaneHeader::cancelDrag()
{
    m_press.reset();

    if (m_dragging) {
        m_dragging = false;
        unsetCursor();
        qApp->removeEventFilter(this);
        Q_EMIT dragCancelled();
    }
}

bool PaneHeader::eventFilter(QObject* watched, QEvent* event)
{
    // Installed on the application only while dragging: Escape ends the
    // drag instead of reaching the program in the terminal, and so does the
    // window losing the pointer's attention (another window activated).
    if (m_dragging && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast): the event type says it is one.
        if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            if (event->type() == QEvent::KeyPress) {
                cancelDrag();
            }

            event->accept();
            return true;
        }
    }

    if (m_dragging && event->type() == QEvent::ApplicationDeactivate) {
        cancelDrag();
    }

    return QWidget::eventFilter(watched, event);
}

void PaneHeader::resizeEvent(QResizeEvent* /*event*/)
{
    // The close button sits at the right end, centered on the bar (above
    // its bottom border).
    const int margin = ((height() - 1) - kCloseSize) / 2;
    m_close->move(width() - kCloseSize - margin - 2, margin);
}

PaneFrame::PaneFrame(DaemonClient& daemon, protocol::PaneId pane, QWidget* parent)
    : QWidget(parent)
    , m_header(new PaneHeader(this))
    , m_view(new TerminalView(daemon, this))
{
    m_view->setPane(pane);
    m_header->hide();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);
    layout->addWidget(m_view, 1);

    // A press on the bar works like a click into the terminal: the view
    // takes focus with the mouse reason and reports the click.
    connect(m_header, &PaneHeader::pressed, m_view, [this] {
        m_view->setFocus(Qt::MouseFocusReason);
    });

    connect(m_header, &PaneHeader::closeClicked, this, [this] {
        Q_EMIT closeRequested(m_view->pane());
    });

    connect(m_header, &PaneHeader::doubleClicked, this, [this] {
        Q_EMIT zoomRequested(m_view->pane());
    });

    connect(m_header, &PaneHeader::dragMoved, this, [this](QPoint globalPosition) {
        Q_EMIT moveDragged(m_view->pane(), globalPosition);
    });

    connect(m_header, &PaneHeader::dragDropped, this, [this](QPoint globalPosition) {
        Q_EMIT moveDropped(m_view->pane(), globalPosition);
    });

    connect(m_header, &PaneHeader::dragCancelled, this, &PaneFrame::moveCancelled);
}

PaneFrame::~PaneFrame() = default;

} // namespace matute::client
