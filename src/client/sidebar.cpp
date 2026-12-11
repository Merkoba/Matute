// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/sidebar.h"

#include "client/background_switcher.h"
#include "client/controls.h"
#include "client/key_bindings.h"
#include "client/tab_list.h"
#include "client/theme.h"

#include <QApplication>
#include <QBoxLayout>
#include <QEnterEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QWindow>

#include <memory>

namespace matute::client {

namespace {

constexpr int kMarkSize = 22;
constexpr int kHeaderInset = 6;
constexpr int kActionGap = 4;

} // namespace

SidebarHeader::SidebarHeader(QWidget* parent)
    : QWidget(parent)
    , m_hover(new HoverFader(this))
{
    setFixedHeight(theme::kSidebarHeaderHeight);
    setAttribute(Qt::WA_Hover);
    setToolTip(QStringLiteral("Main Menu  <span style='color:%1'>%2</span>").arg(theme::color(theme::kTextMuted).name(), shortcutText(Action::MainMenu)));
}

SidebarHeader::~SidebarHeader() = default;

QRect SidebarHeader::buttonRect() const
{
    return rect().adjusted(kHeaderInset, kHeaderInset + 2, -kHeaderInset, -kHeaderInset + 2);
}

void SidebarHeader::setMenuOpen(bool open)
{
    m_menuOpen = open;
    update();
}

void SidebarHeader::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF button = buttonRect();
    QColor fill = theme::color(theme::kBgHover);
    fill.setAlphaF(static_cast<float>(m_menuOpen ? 1.0 : m_hover->value()));
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(button, theme::kRadiusButton, theme::kRadiusButton);

    // App icon, wordmark, chevron.
    const qreal left = button.left() + 8;
    paintIcon(painter, QRectF(left, button.top(), kMarkSize, button.height()), Icon::AppIcon, kMarkSize);
    painter.setPen(theme::color(theme::kText));
    const QFont font = theme::uiFont(theme::kUiTitlePx, QFont::DemiBold);
    painter.setFont(font);
    const qreal textLeft = left + kMarkSize + 10;
    const QRectF textRect(textLeft, button.top(), button.right() - textLeft, button.height());
    painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Matute"));
    const qreal chevronLeft = textLeft + QFontMetricsF(font).horizontalAdvance(QStringLiteral("Matute")) + 6;
    const QColor chevron = mix(theme::color(theme::kTextMuted), theme::color(theme::kText), m_hover->value());
    paintIcon(painter, QRectF(chevronLeft, button.top() + 1, theme::kIconSize, button.height()), Icon::ChevronDown, theme::kIconSize - 2, chevron);
}

void SidebarHeader::enterEvent(QEnterEvent* event)
{
    m_hover->setHovered(true);
    QWidget::enterEvent(event);
}

void SidebarHeader::leaveEvent(QEvent* event)
{
    m_hover->setHovered(false);
    QWidget::leaveEvent(event);
}

void SidebarHeader::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_pressPosition = event->position().toPoint();
    }
}

void SidebarHeader::mouseMoveEvent(QMouseEvent* event)
{
    // Past the drag threshold the press becomes a window move; the compositor
    // takes the pointer from here, so no release reaches us.
    if (m_pressed && (event->position().toPoint() - m_pressPosition).manhattanLength() >= QApplication::startDragDistance()) {
        m_pressed = false;

        if (QWindow* handle = window()->windowHandle()) {
            handle->startSystemMove();
        }
    }
}

void SidebarHeader::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_pressed && event->button() == Qt::LeftButton && buttonRect().contains(event->position().toPoint())) {
        Q_EMIT menuRequested();
    }

    m_pressed = false;
}

void SidebarHeader::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }

    // The first click of the pair already opened the menu; the second
    // toggles maximize instead of opening it again.
    m_pressed = false;
    QWidget* top = window();
    top->setWindowState(top->windowState() ^ Qt::WindowMaximized);
}

Sidebar::Sidebar(QWidget* parent)
    : QWidget(parent)
    , m_header(new SidebarHeader(this))
    , m_filter(new QLineEdit(this))
    , m_switcher(new BackgroundSwitcher(this))
{
    setMinimumWidth(theme::kSidebarMinWidth);
    setMaximumWidth(theme::kSidebarMaxWidth);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);

    // Action row: New Tab fills the width, the two split buttons are square.
    auto* actions = new QHBoxLayout();
    actions->setContentsMargins(theme::kSidebarPadding - 2, 4, theme::kSidebarPadding - 2, 10);
    actions->setSpacing(kActionGap);
    auto* newTab = new TextButton(QStringLiteral("New Tab"), TextButton::Kind::Flat, this);
    newTab->setIcon(Icon::Plus);
    newTab->setTextAlignment(Qt::AlignLeft);
    newTab->setFixedHeight(theme::kActionRowHeight);
    newTab->setToolTip(QStringLiteral("New Tab  <span style='color:%1'>%2</span>").arg(theme::color(theme::kTextMuted).name(), shortcutText(Action::NewTab)));
    newTab->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_newTab = newTab;
    auto* splitRight = new IconButton(Icon::SplitRight, this);
    splitRight->setAction(QStringLiteral("Split Right"), shortcutText(Action::SplitRight));
    auto* splitDown = new IconButton(Icon::SplitDown, this);
    splitDown->setAction(QStringLiteral("Split Down"), shortcutText(Action::SplitDown));
    actions->addWidget(newTab);
    actions->addWidget(splitRight);
    actions->addWidget(splitDown);
    layout->addLayout(actions);

    // The tab filter, a quiet field until focused.
    m_filter->setPlaceholderText(QStringLiteral("Filter tabs"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setFont(theme::uiFont(theme::kUiTextPx));
    m_filter->installEventFilter(this);

    // Only a click focuses it: as the first focusable widget it would
    // otherwise take the focus when the window activates (before the
    // terminals exist), and the attach then leaves it there.
    m_filter->setFocusPolicy(Qt::ClickFocus);

    m_filter->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 3px 8px; "
                                           "selection-background-color: %4; } QLineEdit:focus { border-color: %5; }")
                                .arg(
                                    theme::color(theme::kBgCard).name(),
                                    theme::color(theme::kText).name(),
                                    theme::color(theme::kBorder).name(),
                                    theme::color(theme::kSelection).name(QColor::HexArgb),
                                    theme::color(theme::kAccent).name()
                                ));

    auto* filterRow = new QHBoxLayout();
    filterRow->setContentsMargins(theme::kSidebarPadding - 2, 0, theme::kSidebarPadding - 2, 4);
    filterRow->addWidget(m_filter);
    layout->addLayout(filterRow);
    layout->addStretch(1);
    layout->addWidget(m_switcher);

    connect(newTab, &QAbstractButton::clicked, this, &Sidebar::newTabClicked);
    connect(splitRight, &QAbstractButton::clicked, this, &Sidebar::splitRightClicked);
    connect(splitDown, &QAbstractButton::clicked, this, &Sidebar::splitDownClicked);
}

Sidebar::~Sidebar() = default;

void Sidebar::setTabList(TabList* list)
{
    auto* box = qobject_cast<QVBoxLayout*>(layout());

    // Replace the stretch that holds the place of the list, above the
    // background switcher (a taken layout item belongs to the caller).
    const int index = box->count() - 2;
    const std::unique_ptr<QLayoutItem> stretch(box->takeAt(index));
    box->insertWidget(index, list, 1);
    m_list = list;
    connect(m_filter, &QLineEdit::textChanged, list, &TabList::setFilter);
    connect(list, &TabList::filterResetRequested, m_filter, &QLineEdit::clear);

    connect(m_filter, &QLineEdit::returnPressed, list, [list] {
        list->finishFilter(true);
    });
}

bool Sidebar::eventFilter(QObject* watched, QEvent* event)
{
    // Escape in the filter: clear it, or leave it when already empty.
    if (watched == m_filter && event->type() == QEvent::KeyPress && m_list != nullptr) {
        const auto* key = dynamic_cast<QKeyEvent*>(event);

        if (key != nullptr && key->key() == Qt::Key_Escape) {
            if (m_filter->text().isEmpty()) {
                m_list->finishFilter(false);
            } else {
                m_filter->clear();
            }

            return true;
        }
    }

    return QWidget::eventFilter(watched, event);
}

void Sidebar::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgSidebar));
}

} // namespace matute::client
