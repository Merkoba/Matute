// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/popup_menu.h"

#include "client/controls.h"
#include "client/theme.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QScreen>
#include <QStyleHints>
#include <QTimer>
#include <QVariantAnimation>

#include <algorithm>
#include <utility>

namespace matute::client {

namespace {

constexpr int kItemHeight = 30;
constexpr int kSeparatorHeight = 9;
constexpr int kCardPadding = 6;
constexpr int kItemPadding = 12;
constexpr int kShortcutGap = 32;
constexpr int kMinWidth = 200;

// Room around the card for its shadow.
constexpr int kShadowMargin = theme::kShadowRadius + theme::kShadowOffset;

} // namespace

PopupMenu::PopupMenu(QWidget* parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
    , m_animation(new QVariantAnimation(this))
{
    setAttribute(Qt::WA_TranslucentBackground);

    // A press that closes the menu must not also click what is under it.
    setAttribute(Qt::WA_NoMouseReplay);
    setMouseTracking(true);
    setFont(theme::uiFont(theme::kUiTextPx));
    m_animation->setDuration(theme::kFadeMs);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);

    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_progress = value.toReal();
        update();
    });
}

PopupMenu::~PopupMenu() = default;

void PopupMenu::setItems(std::vector<MenuItem> items)
{
    m_items = std::move(items);
    m_hovered = -1;
    const QSize card = cardSize();
    resize(card.width() + (2 * kShadowMargin), card.height() + (2 * kShadowMargin));
    update();
}

QSize PopupMenu::cardSize() const
{
    const QFontMetrics metrics(font());
    const QFontMetrics small(theme::uiFont(theme::kUiSmallPx + 1));
    int width = kMinWidth;
    int height = 2 * kCardPadding;

    for (const MenuItem& item : m_items) {
        if (item.separator) {
            height += kSeparatorHeight;
            continue;
        }

        height += kItemHeight;
        int itemWidth = (2 * kItemPadding) + metrics.horizontalAdvance(item.label) + (2 * kCardPadding);

        if (!item.shortcut.isEmpty()) {
            itemWidth += kShortcutGap + small.horizontalAdvance(item.shortcut);
        }

        width = std::max(width, itemWidth);
    }

    return {width, height};
}

QRectF PopupMenu::cardRect() const
{
    return QRectF(rect()).adjusted(kShadowMargin, kShadowMargin, -kShadowMargin, -kShadowMargin);
}

QRectF PopupMenu::itemRect(std::size_t index) const
{
    const QRectF card = cardRect();
    qreal y = card.top() + kCardPadding;

    for (std::size_t i = 0; i < index; ++i) {
        y += m_items.at(i).separator ? kSeparatorHeight : kItemHeight;
    }

    const qreal height = m_items.at(index).separator ? kSeparatorHeight : kItemHeight;
    return {card.left() + kCardPadding, y, card.width() - (2 * kCardPadding), height};
}

int PopupMenu::itemAt(QPointF position) const
{
    for (std::size_t i = 0; i < m_items.size(); ++i) {
        if (!m_items.at(i).separator && m_items.at(i).enabled && itemRect(i).contains(position)) {
            return static_cast<int>(i);
        }
    }

    return -1;
}

void PopupMenu::popup(QPoint globalTopLeft, bool animate)
{
    QPoint position = globalTopLeft - QPoint(kShadowMargin, kShadowMargin);

    // Keep the card on screen (Wayland ignores this for popups and
    // constrains them itself).
    if (const QScreen* screen = QGuiApplication::screenAt(globalTopLeft)) {
        const QRect available = screen->availableGeometry();
        position.setX(std::min(position.x(), available.right() - width() + kShadowMargin));
        position.setY(std::min(position.y(), available.bottom() - height() + kShadowMargin));
    }

    move(position);
    m_hovered = -1;
    m_opened.start();

    if (animate) {
        m_progress = 0;
        m_animation->start();
    } else {
        m_progress = 1;
    }

    show();
    setFocus();
}

void PopupMenu::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(m_progress);

    // Slides down into place while fading in.
    painter.translate(0, -(1 - m_progress) * theme::kMenuSlide);
    paintCard(painter, cardRect());
    const QFont small = theme::uiFont(theme::kUiSmallPx + 1);

    for (std::size_t i = 0; i < m_items.size(); ++i) {
        const MenuItem& item = m_items.at(i);
        const QRectF area = itemRect(i);

        if (item.separator) {
            painter.fillRect(QRectF(area.left() + 4, area.center().y(), area.width() - 8, 1), theme::color(theme::kBorder));
            continue;
        }

        if (std::cmp_equal(i, m_hovered)) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(theme::kBgActive));
            painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);
        }

        QColor text = item.destructive ? theme::color(theme::kDanger) : theme::color(theme::kText);

        if (!item.enabled) {
            text = theme::color(theme::kTextMuted);
            text.setAlphaF(0.6F);
        }

        const QRectF textArea = area.adjusted(kItemPadding, 0, -kItemPadding, 0);
        painter.setPen(text);
        painter.setFont(font());
        painter.drawText(textArea, Qt::AlignVCenter | Qt::AlignLeft, item.label);

        if (!item.shortcut.isEmpty()) {
            painter.setPen(theme::color(theme::kTextMuted));
            painter.setFont(small);
            painter.drawText(textArea, Qt::AlignVCenter | Qt::AlignRight, item.shortcut);
        }
    }
}

void PopupMenu::mouseMoveEvent(QMouseEvent* event)
{
    const int hovered = itemAt(event->position());

    if (hovered != m_hovered) {
        m_hovered = hovered;
        update();
    }
}

void PopupMenu::mousePressEvent(QMouseEvent* event)
{
    // Presses outside the card close the menu (Qt delivers them to the
    // popup first). The second click of a double-click on the header that
    // opened us is passed on instead of being swallowed.
    if (!cardRect().contains(event->position())) {
        const bool doubleClick = m_doubleClickZone.contains(event->globalPosition().toPoint())
                                 && m_opened.elapsed() < QGuiApplication::styleHints()->mouseDoubleClickInterval();

        close();

        if (doubleClick) {
            Q_EMIT doubleClickedThrough();
        }
    }
}

void PopupMenu::mouseReleaseEvent(QMouseEvent* event)
{
    const int index = itemAt(event->position());

    if (event->button() == Qt::LeftButton && index >= 0) {
        activate(static_cast<std::size_t>(index));
    }
}

void PopupMenu::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Up:
        moveSelection(-1);
        break;
    case Qt::Key_Down:
        moveSelection(1);
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        if (m_hovered >= 0) {
            activate(static_cast<std::size_t>(m_hovered));
        }

        break;
    case Qt::Key_Escape:
        close();
        break;
    default:
        break;
    }
}

void PopupMenu::leaveEvent(QEvent* /*event*/)
{
    m_hovered = -1;
    update();
}

void PopupMenu::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    Q_EMIT closed();
}

void PopupMenu::setCurrentItem(int index)
{
    if (index < 0 || std::cmp_greater_equal(index, m_items.size())) {
        return;
    }

    const MenuItem& item = m_items.at(static_cast<std::size_t>(index));

    if (!item.separator && item.enabled) {
        m_hovered = index;
        update();
    }
}

void PopupMenu::moveSelection(int step)
{
    if (m_items.empty()) {
        return;
    }

    const auto count = static_cast<int>(m_items.size());
    int index = m_hovered;

    // Skip separators and disabled items; give up after one full round.
    for (int tries = 0; tries < count; ++tries) {
        index = index < 0 && step < 0 ? count - 1 : (((index + step) % count) + count) % count;
        const MenuItem& item = m_items.at(static_cast<std::size_t>(index));

        if (!item.separator && item.enabled) {
            m_hovered = index;
            update();
            return;
        }
    }
}

void PopupMenu::activate(std::size_t index)
{
    std::function<void()> run = m_items.at(index).run;
    close();

    // After the popup is gone, so the action can open dialogs or menus.
    if (run) {
        QTimer::singleShot(0, this, std::move(run));
    }
}

} // namespace matute::client
