// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/popup_menu.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/theme.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QScreen>
#include <QStyleHints>
#include <QTimer>
#include <QVariantAnimation>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <utility>

namespace matute::client {

namespace {

constexpr int kItemHeight = 30;
constexpr int kSeparatorHeight = 9;
constexpr int kCardPadding = 6;
constexpr int kItemPadding = 12;
constexpr int kShortcutGap = 32;
constexpr int kMinWidth = 200;

// A swatch item's color dot, and the room it takes before the label.
constexpr qreal kSwatchSize = 10;
constexpr int kSwatchSpace = 20;

// The check mark of a checked item.
constexpr int kCheckSize = 14;

// Space between the main card and a submenu's card.
constexpr int kSubmenuGap = 2;

// How long the pointer rests on another row before the open submenu
// switches or closes.
constexpr int kSubmenuDelayMs = 220;

// Room around the cards for their shadow.
constexpr int kShadowMargin = theme::kShadowRadius + theme::kShadowOffset;

// What an item shows right-aligned: its shortcut, or a chevron for a submenu.
QString trailingText(const MenuItem& item)
{
    return item.submenu.empty() ? item.shortcut : QStringLiteral("›");
}

bool selectable(const MenuItem& item)
{
    return !item.separator && item.enabled;
}

// How many of the compositor's units one of ours is: Qt's scale factor, which
// is interface.scale times the QT_SCALE_FACTOR we were started with (main.cpp
// puts the inherited one back in the environment).
double nativeScale()
{
    bool ok = false;
    const double inherited = qEnvironmentVariable("QT_SCALE_FACTOR").toDouble(&ok);
    return theme::interfaceScale() * (ok && inherited > 0 ? inherited : 1.0);
}

} // namespace

PopupMenu::PopupMenu(QWidget* parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
    , m_subTimer(new QTimer(this))
    , m_animation(new QVariantAnimation(this))
{
    setAttribute(Qt::WA_TranslucentBackground);

    // A press that closes the menu must not also click what is under it.
    setAttribute(Qt::WA_NoMouseReplay);
    setMouseTracking(true);
    setFont(theme::uiFont(theme::kUiTextPx));
    m_subTimer->setSingleShot(true);
    m_subTimer->setInterval(kSubmenuDelayMs);
    m_animation->setDuration(theme::kFadeMs);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);

    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_progress = value.toReal();
        update();
    });

    // The pointer stayed on another row, or off the rows: that row's
    // submenu (or none) replaces the open one, unless the pointer made it
    // into the open one meanwhile.
    connect(m_subTimer, &QTimer::timeout, this, [this] {
        if (m_subHovered < 0) {
            syncSubmenu();
        }
    });
}

PopupMenu::~PopupMenu() = default;

void PopupMenu::setItems(std::vector<MenuItem> items)
{
    m_items = std::move(items);
    m_hovered = -1;
    m_subHovered = -1;
    m_openSub = -1;
    m_subTimer->stop();
    m_cardSize = sizeOf(m_items);
    m_subSpace = QSize();

    for (const MenuItem& item : m_items) {
        if (!item.submenu.empty()) {
            m_subSpace = m_subSpace.expandedTo(sizeOf(item.submenu));
        }
    }

    // The window is as big as it will ever need to be: the main card, and
    // beside it the widest and the tallest submenu.
    QSize content = m_cardSize;

    if (!m_subSpace.isEmpty()) {
        content = QSize(m_cardSize.width() + kSubmenuGap + m_subSpace.width(), std::max(m_cardSize.height(), m_subSpace.height()));
    }

    resize(content.width() + (2 * kShadowMargin), content.height() + (2 * kShadowMargin));
    update();
}

QSize PopupMenu::sizeOf(const Items& items)
{
    const QFontMetrics metrics(theme::uiFont(theme::kUiTextPx));
    const QFontMetrics small(theme::uiFont(theme::kUiSmallPx + 1));
    int width = kMinWidth;
    int height = 2 * kCardPadding;

    for (const MenuItem& item : items) {
        if (item.separator) {
            height += kSeparatorHeight;
            continue;
        }

        height += kItemHeight;
        int itemWidth = (2 * kItemPadding) + metrics.horizontalAdvance(item.label) + (2 * kCardPadding);

        if (item.swatch.isValid()) {
            itemWidth += kSwatchSpace;
        }

        if (const QString trailing = trailingText(item); !trailing.isEmpty()) {
            itemWidth += kShortcutGap + small.horizontalAdvance(trailing);
        } else if (item.checked) {
            itemWidth += kShortcutGap + kCheckSize;
        }

        width = std::max(width, itemWidth);
    }

    return {width, height};
}

QRectF PopupMenu::cardRect() const
{
    return {QPointF(kShadowMargin, kShadowMargin + cardDrop()), QSizeF(m_cardSize)};
}

// The window is as tall as the tallest submenu, so near the bottom of the
// screen it gets moved up (by the compositor on Wayland, by popup() elsewhere)
// much further than the main card alone would need. The card moves down
// inside the window by that much, so it stays where it was asked for.
int PopupMenu::cardDrop() const
{
    const int room = height() - (2 * kShadowMargin) - m_cardSize.height();
    return std::clamp(m_wantedY - y(), 0, std::max(room, 0));
}

QRectF PopupMenu::subCardRect() const
{
    if (m_openSub < 0) {
        return {};
    }

    // Beside the main card, its first row level with its parent row; moved
    // up as far as needed to fit the window (above the main card too, when
    // that one was moved down: see cardDrop).
    const QRectF card = cardRect();
    const QSizeF size(sizeOf(subItems()));
    const qreal level = rowRect(card, m_items, static_cast<std::size_t>(m_openSub)).top() - kCardPadding;
    const qreal lowest = height() - kShadowMargin - size.height();
    return {QPointF(card.right() + kSubmenuGap, std::max<qreal>(kShadowMargin, std::min(level, lowest))), size};
}

QRectF PopupMenu::rowRect(const QRectF& card, const Items& items, std::size_t index)
{
    qreal y = card.top() + kCardPadding;

    for (std::size_t i = 0; i < index; ++i) {
        y += items.at(i).separator ? kSeparatorHeight : kItemHeight;
    }

    const qreal height = items.at(index).separator ? kSeparatorHeight : kItemHeight;
    return {card.left() + kCardPadding, y, card.width() - (2 * kCardPadding), height};
}

int PopupMenu::rowAt(const QRectF& card, const Items& items, QPointF position)
{
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (selectable(items.at(i)) && rowRect(card, items, i).contains(position)) {
            return static_cast<int>(i);
        }
    }

    return -1;
}

const PopupMenu::Items& PopupMenu::subItems() const
{
    static const Items none;
    return m_openSub >= 0 ? m_items.at(static_cast<std::size_t>(m_openSub)).submenu : none;
}

bool PopupMenu::hasSubmenu(int index) const
{
    return index >= 0 && std::cmp_less(index, m_items.size()) && !m_items.at(static_cast<std::size_t>(index)).submenu.empty();
}

void PopupMenu::popup(QPoint globalTopLeft, bool animate)
{
    QPoint position = globalTopLeft - QPoint(kShadowMargin, kShadowMargin);
    m_wantedY = position.y();

    // Keep the card on screen. Not on Wayland: there "global" points are
    // window-relative, so clamping against the screen geometry drags menus
    // opened low in a tall window up and away from the cursor. The position
    // is passed on as the popup's anchor and the compositor slides or flips
    // it on screen itself.
    const bool wayland = QGuiApplication::platformName().startsWith(QLatin1StringView("wayland"));
    const QScreen* screen = wayland ? nullptr : QGuiApplication::screenAt(globalTopLeft);

    if (screen != nullptr) {
        const QRect available = screen->availableGeometry();
        position.setX(std::min(position.x(), available.right() - width() + kShadowMargin));
        position.setY(std::min(position.y(), available.bottom() - height() + kShadowMargin));
    }

    move(position);

    if (wayland) {
        anchorInParent(position);
    }

    m_hovered = -1;
    m_subHovered = -1;
    m_openSub = -1;
    m_subTimer->stop();
    m_itemChosen = false;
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

// On Wayland a popup is placed by an anchor on its parent window, which Qt
// puts at the popup's top left corner. The shadow margin takes that corner
// outside the parent for a menu opened near its left or top edge, which the
// protocol does not allow; and with the parent against the edge of the screen
// the anchor is on no monitor at all, where river never shows the popup. Along
// an axis where that happens the popup hangs from its opposite corner instead,
// which is inside the parent, and grows back towards the wanted position: it
// ends up in the same place.
void PopupMenu::anchorInParent(QPoint position)
{
    const QWidget* parent = parentWidget() != nullptr ? parentWidget()->window() : nullptr;

    if (parent == nullptr || parent->width() <= 0 || parent->height() <= 0) {
        return;
    }

    // The properties live on the window, which a menu never shown doesn't
    // have yet. Not winId(): that marks the menu as a native widget, and Qt
    // then gives every sibling (the whole main window's contents) a native
    // window of its own, which breaks their painting.
    create();

    QWindow* handle = windowHandle();

    if (handle == nullptr) {
        return;
    }

    // Qt reads the anchor in the compositor's units, which are ours times
    // Qt's scale factor (interface.scale), and rounds a window's place and
    // size to them separately: so do we, to land where Qt would have put it.
    const double scale = nativeScale();

    const auto native = [scale](int length) {
        return static_cast<int>(std::lround(length * scale));
    };

    const QPoint local = position - parent->mapToGlobal(QPoint(0, 0));
    const bool farX = local.x() < 0;
    const bool farY = local.y() < 0;
    const int lastX = std::max(static_cast<int>(std::floor(parent->width() * scale)) - 1, 0);
    const int lastY = std::max(static_cast<int>(std::floor(parent->height() * scale)) - 1, 0);

    // The anchor is an edge of a one pixel cell: the near edge of the cell
    // at the wanted position, or the far edge of the popup's last pixel.
    const int cellX = farX ? std::clamp(native(local.x()) + native(width()) - 1, 0, lastX) : std::min(native(local.x()), lastX);
    const int cellY = farY ? std::clamp(native(local.y()) + native(height()) - 1, 0, lastY) : std::min(native(local.y()), lastY);

    const Qt::Edges anchor = (farX ? Qt::RightEdge : Qt::LeftEdge) | (farY ? Qt::BottomEdge : Qt::TopEdge);
    const Qt::Edges gravity = (farX ? Qt::LeftEdge : Qt::RightEdge) | (farY ? Qt::TopEdge : Qt::BottomEdge);
    handle->setProperty("_q_waylandPopupAnchorRect", QRect(cellX, cellY, 1, 1));
    handle->setProperty("_q_waylandPopupAnchor", QVariant::fromValue(anchor));
    handle->setProperty("_q_waylandPopupGravity", QVariant::fromValue(gravity));
}

void PopupMenu::moveEvent(QMoveEvent* /*event*/)
{
    // The compositor placed the popup somewhere else than asked: the card
    // moves inside the window (cardDrop).
    update();
}

void PopupMenu::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(m_progress);

    // Slides down into place while fading in.
    painter.translate(0, -(1 - m_progress) * theme::kMenuSlide);
    paintCard(painter, cardRect());
    paintItems(painter, cardRect(), m_items, m_hovered);

    if (m_openSub >= 0) {
        paintCard(painter, subCardRect());
        paintItems(painter, subCardRect(), subItems(), m_subHovered);
    }
}

void PopupMenu::paintItems(QPainter& painter, const QRectF& card, const Items& items, int highlighted) const
{
    const QFont small = theme::uiFont(theme::kUiSmallPx + 1);
    const bool mainCard = &items == &m_items;

    for (std::size_t i = 0; i < items.size(); ++i) {
        const MenuItem& item = items.at(i);
        const QRectF area = rowRect(card, items, i);

        if (item.separator) {
            painter.fillRect(QRectF(area.left() + 4, area.center().y(), area.width() - 8, 1), theme::color(theme::kBorder));
            continue;
        }

        // The row whose submenu is open stays marked while the highlight is
        // elsewhere.
        const bool open = mainCard && std::cmp_equal(i, m_openSub);

        if (std::cmp_equal(i, highlighted) || open) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(std::cmp_equal(i, highlighted) ? theme::kBgActive : theme::kBgHover));
            painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);
        }

        QColor text = item.destructive ? theme::color(theme::kDanger) : theme::color(theme::kText);

        if (!item.enabled) {
            text = theme::color(theme::kTextMuted);
            text.setAlphaF(0.6F);
        }

        const QRectF textArea = area.adjusted(kItemPadding, 0, -kItemPadding, 0);
        QRectF labelArea = textArea;

        if (item.swatch.isValid()) {
            const QRectF dot(textArea.left(), textArea.center().y() - (kSwatchSize / 2), kSwatchSize, kSwatchSize);
            painter.setPen(Qt::NoPen);
            painter.setBrush(item.swatch);
            painter.drawEllipse(dot);
            labelArea.setLeft(textArea.left() + kSwatchSpace);
        }

        painter.setPen(text);
        painter.setFont(font());
        painter.drawText(labelArea, Qt::AlignVCenter | Qt::AlignLeft, item.label);

        if (const QString trailing = trailingText(item); !trailing.isEmpty()) {
            painter.setPen(theme::color(theme::kTextMuted));
            painter.setFont(small);
            painter.drawText(textArea, Qt::AlignVCenter | Qt::AlignRight, trailing);
        } else if (item.checked) {
            const QRectF check(textArea.right() - kCheckSize, textArea.center().y() - (kCheckSize / 2.0), kCheckSize, kCheckSize);
            paintIcon(painter, check, Icon::Check, kCheckSize, theme::color(theme::kAccent));
        }
    }
}

void PopupMenu::mouseMoveEvent(QMouseEvent* event)
{
    pointerAt(event->position());
}

void PopupMenu::pointerAt(QPointF position)
{
    if (const QRectF sub = subCardRect(); m_openSub >= 0 && sub.contains(position)) {
        m_subTimer->stop();
        setHighlight(m_openSub, rowAt(sub, subItems(), position));
        return;
    }

    const int index = rowAt(cardRect(), m_items, position);
    setHighlight(index, -1);

    // On its own row the open submenu stays.
    if (index == m_openSub) {
        m_subTimer->stop();
        return;
    }

    // Off the rows (between the cards, or outside them) it closes once the
    // pointer has stayed away for a moment. The timer is not restarted, so
    // wandering around out there doesn't keep it open.
    if (index < 0) {
        closeSubmenuSoon();
        return;
    }

    // The first submenu opens at once; replacing an open one waits, since
    // the pointer crosses other rows on its way into it.
    if (m_openSub < 0) {
        syncSubmenu();
    } else {
        m_subTimer->start();
    }
}

void PopupMenu::mousePressEvent(QMouseEvent* event)
{
    // Presses outside the cards close the menu (Qt delivers them to the
    // popup first). The second click of a double-click on the header that
    // opened us is passed on instead of being swallowed.
    const bool inside = cardRect().contains(event->position()) || (m_openSub >= 0 && subCardRect().contains(event->position()));

    if (!inside) {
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
    if (event->button() != Qt::LeftButton) {
        return;
    }

    if (const QRectF sub = subCardRect(); m_openSub >= 0 && sub.contains(event->position())) {
        const int row = rowAt(sub, subItems(), event->position());

        if (row >= 0) {
            activate(subItems().at(static_cast<std::size_t>(row)));
        }

        return;
    }

    const int index = rowAt(cardRect(), m_items, event->position());

    if (index < 0) {
        return;
    }

    // A click on a submenu's row opens it right away instead of choosing.
    if (hasSubmenu(index)) {
        m_subTimer->stop();
        setHighlight(index, -1);
        syncSubmenu();
    } else {
        activate(m_items.at(static_cast<std::size_t>(index)));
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
    case Qt::Key_Right:
        if (m_subHovered < 0) {
            enterSubmenu();
        }

        break;
    case Qt::Key_Left:
        // Back to the submenu's row; the submenu stays in view.
        if (m_subHovered >= 0) {
            setHighlight(m_openSub, -1);
        }

        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Space:
        if (m_subHovered >= 0) {
            activate(subItems().at(static_cast<std::size_t>(m_subHovered)));
        } else if (hasSubmenu(m_hovered)) {
            enterSubmenu();
        } else if (m_hovered >= 0) {
            activate(m_items.at(static_cast<std::size_t>(m_hovered)));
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
    // The submenu goes too, after the usual moment (the pointer may only
    // have overshot the window's edge on its way into it).
    setHighlight(-1, -1);
    closeSubmenuSoon();
}

void PopupMenu::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_subTimer->stop();
    Q_EMIT closed();
}

void PopupMenu::setCurrentItem(int index, int subIndex)
{
    if (index < 0 || std::cmp_greater_equal(index, m_items.size()) || !selectable(m_items.at(static_cast<std::size_t>(index)))) {
        return;
    }

    const Items& submenu = m_items.at(static_cast<std::size_t>(index)).submenu;
    m_subTimer->stop();

    if (subIndex >= 0 && std::cmp_less(subIndex, submenu.size()) && selectable(submenu.at(static_cast<std::size_t>(subIndex)))) {
        m_openSub = index;
        setHighlight(index, subIndex);
        update();
        return;
    }

    setHighlight(index, -1);
    syncSubmenu();
}

void PopupMenu::moveSelection(int step)
{
    const bool inSubmenu = m_subHovered >= 0;
    const Items& items = inSubmenu ? subItems() : m_items;

    if (items.empty()) {
        return;
    }

    const auto count = static_cast<int>(items.size());
    int index = inSubmenu ? m_subHovered : m_hovered;

    // Skip separators and disabled items; give up after one full round.
    for (int tries = 0; tries < count; ++tries) {
        index = index < 0 && step < 0 ? count - 1 : (((index + step) % count) + count) % count;

        if (!selectable(items.at(static_cast<std::size_t>(index)))) {
            continue;
        }

        if (inSubmenu) {
            setHighlight(m_openSub, index);
        } else {
            // By keyboard the submenu follows the highlight at once.
            m_subTimer->stop();
            setHighlight(index, -1);
            syncSubmenu();
        }

        return;
    }
}

void PopupMenu::setHighlight(int index, int sub)
{
    if (index == m_hovered && sub == m_subHovered) {
        return;
    }

    m_hovered = index;
    m_subHovered = sub;
    update();
    const MenuItem* item = nullptr;

    if (sub >= 0) {
        item = &subItems().at(static_cast<std::size_t>(sub));
    } else if (index >= 0) {
        item = &m_items.at(static_cast<std::size_t>(index));
    }

    if (item != nullptr && item->highlight) {
        // A copy: the callback may replace the items.
        const std::function<void()> highlight = item->highlight;
        highlight();
    } else {
        Q_EMIT highlightCleared();
    }
}

void PopupMenu::syncSubmenu()
{
    const int target = hasSubmenu(m_hovered) ? m_hovered : -1;

    if (target != m_openSub) {
        m_openSub = target;
        m_subHovered = -1;
        update();
    }
}

void PopupMenu::closeSubmenuSoon()
{
    if (m_openSub >= 0 && !m_subTimer->isActive()) {
        m_subTimer->start();
    }
}

void PopupMenu::enterSubmenu()
{
    if (!hasSubmenu(m_hovered)) {
        return;
    }

    m_subTimer->stop();
    syncSubmenu();
    const Items& items = subItems();
    const auto first = std::ranges::find_if(items, selectable);

    if (first != items.end()) {
        setHighlight(m_openSub, static_cast<int>(std::distance(items.begin(), first)));
    }
}

void PopupMenu::activate(const MenuItem& item)
{
    std::function<void()> run = item.run;
    m_itemChosen = true;
    close();

    // After the popup is gone, so the action can open dialogs or menus.
    if (run) {
        QTimer::singleShot(0, this, std::move(run));
    }
}

} // namespace matute::client
