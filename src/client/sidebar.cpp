// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/sidebar.h"

#include "client/background_switcher.h"
#include "client/controls.h"
#include "client/key_bindings.h"
#include "client/popup_menu.h"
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

#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace matute::client {

namespace {

constexpr int kMarkSize = 22;
constexpr int kHeaderInset = 6;

// The menu button's vertical inset inside the title bar.
constexpr int kCompactInset = 6;
constexpr int kActionGap = 4;

// An item of the filter button's menu: its label and the
// TabList filter mode it types after ">". An empty label is a line.
struct FilterChoice {
    QLatin1StringView label;
    QLatin1StringView mode;
};

constexpr std::array kFilterChoices = {
    FilterChoice{.label = QLatin1StringView("Working"), .mode = QLatin1StringView("working")},
    FilterChoice{.label = QLatin1StringView("Done"), .mode = QLatin1StringView("done")},
    FilterChoice{.label = QLatin1StringView("Needs Input"), .mode = QLatin1StringView("input")},
    FilterChoice{.label = QLatin1StringView("Tasks"), .mode = QLatin1StringView("tasks")},
    FilterChoice{.label = {}, .mode = {}},
    FilterChoice{.label = QLatin1StringView("Idle"), .mode = QLatin1StringView("idle")},
    FilterChoice{.label = QLatin1StringView("Agents"), .mode = QLatin1StringView("agents")},
    FilterChoice{.label = {}, .mode = {}},
    FilterChoice{.label = QLatin1StringView("Split"), .mode = QLatin1StringView("split")},
    FilterChoice{.label = QLatin1StringView("Remote"), .mode = QLatin1StringView("remote")},
    FilterChoice{.label = QLatin1StringView("Bell"), .mode = QLatin1StringView("bell")},
};

} // namespace

AppHeader::AppHeader(bool compact, QWidget* parent)
    : QWidget(parent)
    , m_hover(new HoverFader(this))
    , m_compact(compact)
{
    setFixedHeight(compact ? theme::kTitleBarHeight : theme::kSidebarHeaderHeight);
    setAttribute(Qt::WA_Hover);
    refreshShortcut();
}

AppHeader::~AppHeader() = default;

void AppHeader::refreshShortcut()
{
    const QString shortcut = shortcutText(Action::MainMenu);
    setToolTip(shortcut.isEmpty() ? QStringLiteral("Main Menu") : QStringLiteral("Main Menu  <span style='color:%1'>%2</span>").arg(theme::color(theme::kTextMuted).name(), shortcut.toHtmlEscaped()));
}

QRect AppHeader::buttonRect() const
{
    // The sidebar's tall header sits the button a little low, closer to the
    // action row; the title bar centers it.
    if (m_compact) {
        return rect().adjusted(kHeaderInset, kCompactInset, -kHeaderInset, -kCompactInset);
    }

    return rect().adjusted(kHeaderInset, kHeaderInset + 2, -kHeaderInset, -kHeaderInset + 2);
}

QSize AppHeader::sizeHint() const
{
    // Icon, wordmark and chevron with the paddings paintEvent uses.
    const QFont font = theme::uiFont(theme::kUiTitlePx, QFont::DemiBold);
    const qreal content = 8 + kMarkSize + 10 + QFontMetricsF(font).horizontalAdvance(QStringLiteral("Matute")) + 6 + theme::kIconSize + 10;
    return {(2 * kHeaderInset) + static_cast<int>(std::ceil(content)), height()};
}

void AppHeader::setMenuOpen(bool open)
{
    m_menuOpen = open;
    update();
}

void AppHeader::paintEvent(QPaintEvent* /*event*/)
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

void AppHeader::enterEvent(QEnterEvent* event)
{
    m_hover->setHovered(true);
    QWidget::enterEvent(event);
}

void AppHeader::leaveEvent(QEvent* event)
{
    m_hover->setHovered(false);
    QWidget::leaveEvent(event);
}

void AppHeader::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_pressPosition = event->position().toPoint();
    }
}

void AppHeader::mouseMoveEvent(QMouseEvent* event)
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

void AppHeader::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_pressed && event->button() == Qt::LeftButton && buttonRect().contains(event->position().toPoint())) {
        Q_EMIT menuRequested();
    }

    m_pressed = false;
}

void AppHeader::mouseDoubleClickEvent(QMouseEvent* event)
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
    , m_header(new AppHeader(false, this))
    , m_filter(new QLineEdit(this))
    , m_filterMenu(new PopupMenu(this))
    , m_switcher(new BackgroundSwitcher(this))
{
    setMinimumWidth(theme::kSidebarMinWidth);
    setMaximumWidth(theme::kSidebarMaxWidth);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_header);

    // Action row: New Tab fills the width, Go Back and the two split buttons are square.
    auto* actions = new QHBoxLayout();
    m_actions = actions;
    actions->setContentsMargins(theme::kSidebarPadding - 2, 4, theme::kSidebarPadding - 2, 10);
    actions->setSpacing(kActionGap);
    auto* newTab = new TextButton(QStringLiteral("New Tab"), TextButton::Kind::Flat, this);
    newTab->setIcon(Icon::Plus);
    newTab->setTextAlignment(Qt::AlignLeft);
    newTab->setFixedHeight(theme::kActionRowHeight);
    newTab->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_newTab = newTab;
    auto* goBack = new IconButton(Icon::GoBack, this);
    m_goBack = goBack;
    goBack->setEnabled(false);
    auto* splitRight = new IconButton(Icon::SplitRight, this);
    m_splitRight = splitRight;
    auto* splitDown = new IconButton(Icon::SplitDown, this);
    m_splitDown = splitDown;
    refreshShortcuts();
    actions->addWidget(newTab);
    actions->addWidget(goBack);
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
    filterRow->setSpacing(kActionGap);
    filterRow->addWidget(m_filter);

    // The menu of ">mode" filters: as tall as the field and as wide as the
    // action buttons, so its icon lines up with Split Down above it.
    auto* filterButton = new IconButton(Icon::Filter, this);
    filterButton->setAction(QStringLiteral("Filter Menu"), {}, QStringLiteral("Tabs by what is going on in them"));
    filterButton->setFixedSize(theme::kActionRowHeight, m_filter->sizeHint().height());
    filterButton->setFocusPolicy(Qt::NoFocus);
    filterRow->addWidget(filterButton);
    layout->addLayout(filterRow);
    layout->addStretch(1);
    layout->addWidget(m_switcher);

    connect(newTab, &QAbstractButton::clicked, this, &Sidebar::newTabClicked);
    connect(goBack, &QAbstractButton::clicked, this, &Sidebar::goBackClicked);
    connect(splitRight, &QAbstractButton::clicked, this, &Sidebar::splitRightClicked);
    connect(splitDown, &QAbstractButton::clicked, this, &Sidebar::splitDownClicked);
    connect(splitRight, &IconButton::middleClicked, this, &Sidebar::splitLeftClicked);
    connect(splitDown, &IconButton::middleClicked, this, &Sidebar::splitUpClicked);
    connect(filterButton, &QAbstractButton::clicked, this, &Sidebar::showFilterMenu);
}

Sidebar::~Sidebar() = default;

void Sidebar::setHeaderVisible(bool visible)
{
    m_header->setVisible(visible);
    m_actions->setContentsMargins(theme::kSidebarPadding - 2, visible ? 4 : theme::kSidebarPadding, theme::kSidebarPadding - 2, 10);
}

void Sidebar::refreshShortcuts()
{
    m_header->refreshShortcut();
    const QString muted = theme::color(theme::kTextMuted).name();
    const QString newTab = shortcutText(Action::NewTab);
    m_newTab->setToolTip(newTab.isEmpty() ? QStringLiteral("New Tab") : QStringLiteral("New Tab  <span style='color:%1'>%2</span>").arg(muted, newTab.toHtmlEscaped()));
    m_goBack->setAction(QStringLiteral("Go Back"), shortcutText(Action::GoBack), QStringLiteral("To the tab used before; click again to go further back"));
    m_splitRight->setAction(QStringLiteral("Split Right"), shortcutText(Action::SplitRight), QStringLiteral("Middle-click: Split Left"));
    m_splitDown->setAction(QStringLiteral("Split Down"), shortcutText(Action::SplitDown), QStringLiteral("Middle-click: Split Up"));
}

void Sidebar::setGoBackEnabled(bool enabled)
{
    m_goBack->setEnabled(enabled);
}

bool Sidebar::goBackEnabled() const
{
    return m_goBack->isEnabled();
}

void Sidebar::showFilterMenu()
{
    std::vector<MenuItem> items;

    for (const FilterChoice& choice : kFilterChoices) {
        if (choice.label.isEmpty()) {
            items.push_back(MenuItem::line());
            continue;
        }

        const QString text = QLatin1Char('>') + choice.mode;

        // Focused, so Up/Down/Enter pick a tab and Escape clears it.
        items.push_back(MenuItem{
            .label = choice.label,
            .shortcut = text,
            .run = [this, text] {
                m_filter->setText(text);
                m_filter->setFocus();
            },
        });
    }

    items.push_back(MenuItem::line());

    // Like Escape in the field: the focus goes back to the terminal.
    items.push_back(MenuItem{
        .label = QStringLiteral("Clear Filter"),
        .run = [this] {
            m_filter->clear();

            if (m_list != nullptr) {
                m_list->finishFilter(false);
            }
        },
        .enabled = !m_filter->text().isEmpty(),
    });

    m_filterMenu->setItems(std::move(items));
    m_filterMenu->popup(m_filter->mapToGlobal(QPoint(0, m_filter->height() + 4)));
}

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
    // Leaving the filter field drops the arrows' highlight.
    if (watched == m_filter && event->type() == QEvent::FocusOut && m_list != nullptr) {
        m_list->clearHighlight();
    }

    // Up/Down in the filter move the highlight through the list. Escape
    // clears the filter, or leaves it when already empty.
    if (watched == m_filter && event->type() == QEvent::KeyPress && m_list != nullptr) {
        const auto* key = dynamic_cast<QKeyEvent*>(event);

        if (key != nullptr && key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)) {
            m_list->moveHighlight(key->key() == Qt::Key_Down ? 1 : -1);
            return true;
        }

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
