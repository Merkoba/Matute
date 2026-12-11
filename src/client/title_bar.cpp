// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/title_bar.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/sidebar.h"
#include "client/theme.h"

#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWindow>

#include <algorithm>

namespace matute::client {

namespace {

// Space kept between the title and the widgets on either side.
constexpr int kTitleGap = 16;

} // namespace

// Minimize, maximize/restore or close: a full-height flat button with a
// line icon, filled on hover (close fills with the danger color).
class WindowButton : public QAbstractButton {
public:
    WindowButton(Icon icon, bool danger, QWidget* parent)
        : QAbstractButton(parent)
        , m_icon(icon)
        , m_danger(danger)
        , m_hover(new HoverFader(this))
    {
        setFocusPolicy(Qt::NoFocus);
        setFixedSize(theme::kWindowButtonWidth, theme::kTitleBarHeight);
    }

    void setIcon(Icon icon)
    {
        m_icon = icon;
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        const qreal hover = isDown() ? 1.0 : m_hover->value();
        QColor fill = m_danger ? theme::color(theme::kDanger) : theme::color(isDown() ? theme::kBgActive : theme::kBgHover);
        fill.setAlphaF(static_cast<float>(hover));
        painter.fillRect(rect(), fill);
        const QColor idle = theme::color(theme::kTextMuted);
        const QColor hovered = m_danger ? QColor(Qt::white) : theme::color(theme::kText);
        paintIcon(painter, rect(), m_icon, theme::kIconSize, mix(idle, hovered, hover));
    }

    void enterEvent(QEnterEvent* event) override
    {
        m_hover->setHovered(true);
        QAbstractButton::enterEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        m_hover->setHovered(false);
        QAbstractButton::leaveEvent(event);
    }

private:
    Icon m_icon;
    bool m_danger;
    HoverFader* m_hover;
};

TitleBar::TitleBar(QWidget* window)
    : QWidget(window)
    , m_window(window)
    , m_header(new AppHeader(true, this))
    , m_minimize(new WindowButton(Icon::Minimize, false, this))
    , m_maximize(new WindowButton(Icon::Maximize, false, this))
    , m_close(new WindowButton(Icon::X, true, this))
{
    setFixedHeight(theme::kTitleBarHeight);
    m_header->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(2, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);
    layout->addStretch(1);
    layout->addWidget(m_minimize);
    layout->addWidget(m_maximize);
    layout->addWidget(m_close);
    updateMaximizeButton();

    connect(m_minimize, &QAbstractButton::clicked, this, [this] {
        m_window->showMinimized();
    });

    connect(m_maximize, &QAbstractButton::clicked, this, [this] {
        m_window->setWindowState(m_window->windowState() ^ Qt::WindowMaximized);
    });

    connect(m_close, &QAbstractButton::clicked, this, [this] {
        m_window->close();
    });

    // Maximized state (button icon) and activation (title color).
    m_window->installEventFilter(this);
}

TitleBar::~TitleBar() = default;

void TitleBar::setTitle(const QString& title)
{
    if (title != m_title) {
        m_title = title;
        update();
    }
}

QAbstractButton& TitleBar::minimizeButton() const
{
    return *m_minimize;
}

QAbstractButton& TitleBar::maximizeButton() const
{
    return *m_maximize;
}

QAbstractButton& TitleBar::closeButton() const
{
    return *m_close;
}

void TitleBar::updateMaximizeButton()
{
    const bool maximized = m_window->isMaximized();
    m_maximize->setIcon(maximized ? Icon::Restore : Icon::Maximize);
}

void TitleBar::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgSidebar));
    painter.fillRect(QRect(0, height() - 1, width(), 1), theme::color(theme::kBorder));

    if (m_title.isEmpty()) {
        return;
    }

    // Centered on the whole bar when it fits, else pushed aside (and then
    // elided) so it never runs under the menu button or the window buttons.
    const QFont font = theme::uiFont(theme::kUiTextPx, QFont::Medium);
    const QFontMetrics metrics(font);
    const int left = m_header->geometry().right() + kTitleGap;
    const int right = m_minimize->geometry().left() - kTitleGap;
    const int available = right - left;

    if (available <= 0) {
        return;
    }

    const QString text = metrics.elidedText(m_title, Qt::ElideRight, available);
    const int textWidth = metrics.horizontalAdvance(text);
    const int x = std::clamp((width() - textWidth) / 2, left, right - textWidth);
    const bool active = m_window->isActiveWindow();
    painter.setFont(font);
    painter.setPen(theme::color(active ? theme::kText : theme::kTextMuted));
    painter.drawText(QRect(x, 0, textWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, text);
}

void TitleBar::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_pressPosition = event->position().toPoint();
    }
}

void TitleBar::mouseMoveEvent(QMouseEvent* event)
{
    // Past the drag threshold the press becomes a window move; the compositor
    // takes the pointer from here, so no release reaches us.
    if (m_pressed && (event->position().toPoint() - m_pressPosition).manhattanLength() >= QApplication::startDragDistance()) {
        m_pressed = false;

        if (QWindow* handle = m_window->windowHandle()) {
            handle->startSystemMove();
        }
    }
}

void TitleBar::mouseReleaseEvent(QMouseEvent* /*event*/)
{
    m_pressed = false;
}

void TitleBar::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = false;
        m_window->setWindowState(m_window->windowState() ^ Qt::WindowMaximized);
    }
}

bool TitleBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_window) {
        if (event->type() == QEvent::WindowStateChange) {
            updateMaximizeButton();
        } else if (event->type() == QEvent::ActivationChange) {
            update();
        }
    }

    return QWidget::eventFilter(watched, event);
}

} // namespace matute::client
