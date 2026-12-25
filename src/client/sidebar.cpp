// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/sidebar.h"

#include "client/action_buttons.h"
#include "client/background_switcher.h"
#include "client/controls.h"
#include "client/icons.h"
#include "client/key_bindings.h"
#include "client/popup_menu.h"
#include "client/tab_list.h"
#include "client/theme.h"

#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QEnterEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QVariantAnimation>
#include <QWindow>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace matute::client {

namespace {

constexpr int kMarkSize = 22;

// The app icon's motion. It is drawn from a larger pixmap while transformed,
// so growing it does not blur it.
constexpr int kMarkPixmapSize = 26;
constexpr qreal kMarkPop = 0.14;
constexpr qreal kMarkOpenTilt = -9;
constexpr qreal kMarkWiggleDegrees = 16;
constexpr qreal kMarkWiggleSwings = 2;
constexpr int kMarkWiggleMs = 520;

constexpr int kHeaderInset = 6;

// The menu button's vertical inset, and the room left of the app icon
// inside it (also right of it when the wordmark is hidden).
constexpr int kInset = 6;
constexpr int kMarkPadding = 8;

constexpr int kActionGap = 4;

// The Go To Top / Go To Bottom buttons under the tab list: thin, with a
// little room above and below.
constexpr int kScrollButtonHeight = 22;
constexpr int kScrollRowGap = 4;
constexpr int kScrollIconSize = 16;

// How much of its fill a scroll button keeps while dimmed.
constexpr float kScrollDimmedFill = 0.45F;

// A Go To Top / Go To Bottom button: a thin pill with a chevron. Unlike an
// IconButton it has a faint fill at rest, so the small chevron reads as a
// button instead of floating under the list; the fill deepens on hover and
// fades while the button is disabled (the list is already at that end).
class ScrollEndButton : public QAbstractButton {
public:
    ScrollEndButton(Icon icon, const QString& name, QWidget* parent)
        : QAbstractButton(parent)
        , m_icon(icon)
        , m_hover(new HoverFader(this))
    {
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_Hover);
        setFixedHeight(kScrollButtonHeight);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setAccessibleName(name);
        setToolTip(name);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QColor fill = mix(theme::color(theme::kBgHover), theme::color(theme::kBgActive), m_hover->value());
        QColor chevron = mix(theme::color(theme::kTextMuted), theme::color(theme::kText), m_hover->value());

        if (!isEnabled()) {
            fill = theme::color(theme::kBgHover);
            fill.setAlphaF(kScrollDimmedFill);
            chevron = theme::color(theme::kBorder);
        } else if (isDown()) {
            fill = theme::color(theme::kBorder);
        }

        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(QRectF(rect()), theme::kRadiusButton, theme::kRadiusButton);
        paintIcon(painter, QRectF(rect()), m_icon, kScrollIconSize, chevron);
    }

    // Enabling and disabling changes the look, and the cursor with it.
    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::EnabledChange) {
            setCursor(isEnabled() ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }

        QAbstractButton::changeEvent(event);
    }

private:
    Icon m_icon;
    HoverFader* m_hover;
};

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
    FilterChoice{.label = QLatin1StringView("Groups"), .mode = QLatin1StringView("groups")},
    FilterChoice{.label = QLatin1StringView("Remote"), .mode = QLatin1StringView("remote")},
    FilterChoice{.label = QLatin1StringView("Bell"), .mode = QLatin1StringView("bell")},
};

} // namespace

AppHeader::AppHeader(QWidget* parent)
    : QWidget(parent)
    , m_hover(new HoverFader(this))
    , m_open(new HoverFader(this, false))
    , m_wiggle(new QVariantAnimation(this))
{
    setFixedHeight(theme::kTitleBarHeight);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover);
    m_wiggle->setStartValue(0.0);
    m_wiggle->setEndValue(1.0);
    m_wiggle->setDuration(kMarkWiggleMs);
    connect(m_wiggle, &QVariantAnimation::valueChanged, this, qOverload<>(&QWidget::update));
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
    return rect().adjusted(kHeaderInset, kInset, -kHeaderInset, -kInset);
}

QSize AppHeader::sizeHint() const
{
    return m_wordmark ? QSize(fullWidth(), theme::kTitleBarHeight) : minimumSizeHint();
}

QSize AppHeader::minimumSizeHint() const
{
    return {(2 * kHeaderInset) + (2 * kMarkPadding) + kMarkSize, theme::kTitleBarHeight};
}

int AppHeader::fullWidth() const
{
    // Icon and wordmark with the paddings paintEvent uses.
    const QFont font = theme::uiFont(theme::kUiTitlePx, QFont::DemiBold);
    const qreal content = kMarkPadding + kMarkSize + 10 + QFontMetricsF(font).horizontalAdvance(QStringLiteral("Matute")) + 10;
    return (2 * kHeaderInset) + static_cast<int>(std::ceil(content));
}

void AppHeader::setWordmarkVisible(bool visible)
{
    if (visible != m_wordmark) {
        m_wordmark = visible;
        updateGeometry();
        update();
    }
}

void AppHeader::setMenuOpen(bool open)
{
    m_menuOpen = open;
    m_open->setHovered(open);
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

    // App icon, wordmark (when there is room for it).
    const qreal left = button.left() + kMarkPadding;
    paintMark(painter, QRectF(left, button.top(), kMarkSize, button.height()));

    if (!m_wordmark) {
        return;
    }

    painter.setPen(theme::color(theme::kText));
    const QFont font = theme::uiFont(theme::kUiTitlePx, QFont::DemiBold);
    painter.setFont(font);
    const qreal textLeft = left + kMarkSize + 10;
    const QRectF textRect(textLeft, button.top(), button.right() - textLeft, button.height());
    painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("Matute"));
}

void AppHeader::paintMark(QPainter& painter, const QRectF& area) const
{
    const qreal open = m_open->value();
    const qreal scale = 1 + (kMarkPop * std::max(m_hover->value(), open));
    qreal angle = kMarkOpenTilt * open;

    if (m_wiggle->state() == QAbstractAnimation::Running) {
        // Swings left and right, each swing smaller than the last.
        const qreal t = m_wiggle->currentValue().toReal();
        angle += kMarkWiggleDegrees * std::sin(t * kMarkWiggleSwings * 2 * std::numbers::pi) * (1 - t);
    }

    // At rest the icon is drawn untransformed, on whole pixels.
    if (qFuzzyCompare(scale, 1.0) && qFuzzyIsNull(angle)) {
        paintIcon(painter, area, Icon::AppIcon, kMarkSize);
        return;
    }

    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.translate(area.center());
    painter.rotate(angle);
    painter.scale(scale * kMarkSize / kMarkPixmapSize, scale * kMarkSize / kMarkPixmapSize);
    const qreal half = kMarkPixmapSize / 2.0;
    paintIcon(painter, QRectF(-half, -half, kMarkPixmapSize, kMarkPixmapSize), Icon::AppIcon, kMarkPixmapSize);
    painter.restore();
}

void AppHeader::enterEvent(QEnterEvent* event)
{
    // One wiggle per enter; not again while the menu holds the icon tilted.
    if (!m_menuOpen) {
        m_wiggle->stop();
        m_wiggle->start();
    }

    QWidget::enterEvent(event);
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
    , m_headerRow(new QWidget(this))
    , m_header(new AppHeader(m_headerRow))
    , m_actions(new ActionButtons(m_headerRow))
    , m_filter(new QLineEdit(this))
    , m_filterMenu(new PopupMenu(this))
    , m_scrollRow(new QWidget(this))
    , m_scrollTop(new ScrollEndButton(Icon::ChevronUp, QStringLiteral("Go To Top"), m_scrollRow))
    , m_scrollBottom(new ScrollEndButton(Icon::ChevronDown, QStringLiteral("Go To Bottom"), m_scrollRow))
    , m_switcher(new BackgroundSwitcher(this))
{
    setMinimumWidth(theme::kSidebarMinWidth);
    setMaximumWidth(theme::kSidebarMaxWidth);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The header row: menu button, action buttons, empty space (a drag
    // handle). fitHeaderRow drops the wordmark when the row is too narrow.
    auto* headerLayout = new QHBoxLayout(m_headerRow);
    headerLayout->setContentsMargins(2, 4, theme::kSidebarPadding - 2, 4);
    headerLayout->setSpacing(0);
    headerLayout->addWidget(m_header);
    headerLayout->addSpacing(kActionGap);
    headerLayout->addWidget(m_actions);
    headerLayout->addStretch(1);
    m_headerRow->installEventFilter(this);
    layout->addWidget(m_headerRow);

    // The tab filter, a quiet field until focused.
    m_filter->setPlaceholderText(QStringLiteral("Filter tabs"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setFont(theme::uiFont(theme::kUiTextPx));
    m_filter->installEventFilter(this);

    // Only a click focuses it: as the first focusable widget it would
    // otherwise take the focus when the window activates (before the
    // terminals exist), and the attach then leaves it there.
    m_filter->setFocusPolicy(Qt::ClickFocus);

    m_filter->setStyleSheet(theme::fieldStyle(QStringLiteral("3px 8px")));

    auto* filterRow = new QHBoxLayout();
    m_filterRow = filterRow;
    filterRow->setContentsMargins(theme::kSidebarPadding - 2, 0, theme::kSidebarPadding - 2, 4);
    filterRow->setSpacing(kActionGap);
    filterRow->addWidget(m_filter);

    // The menu of ">mode" filters, as tall as the field.
    auto* filterButton = new IconButton(Icon::Filter, this);
    filterButton->setAction(QStringLiteral("Filter Menu"), {}, QStringLiteral("Tabs by what is going on in them"));
    filterButton->setFixedSize(theme::kActionRowHeight, m_filter->sizeHint().height());
    filterButton->setFocusPolicy(Qt::NoFocus);
    filterRow->addWidget(filterButton);
    m_filterButton = filterButton;
    layout->addLayout(filterRow);
    layout->addStretch(1);

    // Two thin buttons under the list, half its width each: its top and its
    // bottom. Their tooltips go above them, like the switcher's below. The
    // row is hidden, and takes no room, until the list overflows.
    auto* scrollRow = new QHBoxLayout(m_scrollRow);
    scrollRow->setContentsMargins(theme::kSidebarPadding - 2, kScrollRowGap, theme::kSidebarPadding - 2, kScrollRowGap);
    scrollRow->setSpacing(4);

    for (QAbstractButton* button : {m_scrollTop, m_scrollBottom}) {
        button->setEnabled(false);
        scrollRow->addWidget(button);
        m_switcher->tips().watch(button);
    }

    m_scrollRow->hide();
    layout->addWidget(m_scrollRow);
    layout->addWidget(m_switcher);

    connect(filterButton, &QAbstractButton::clicked, this, &Sidebar::showFilterMenu);
}

Sidebar::~Sidebar() = default;

void Sidebar::setHeaderVisible(bool visible)
{
    m_headerRow->setVisible(visible);

    // The row's icons (menu button without its wordmark, action buttons)
    // must fit; the explicit minimum keeps the layout from enforcing it.
    const QMargins margins = m_headerRow->layout()->contentsMargins();
    const int rowMinimum = margins.left() + m_header->minimumSizeHint().width() + kActionGap + m_actions->sizeHint().width() + margins.right();
    setMinimumWidth(visible ? std::max(theme::kSidebarMinWidth, rowMinimum) : theme::kSidebarMinWidth);
    fitHeaderRow();
    m_filterRow->setContentsMargins(theme::kSidebarPadding - 2, visible ? 0 : theme::kSidebarPadding, theme::kSidebarPadding - 2, 4);
}

void Sidebar::refreshShortcuts()
{
    m_header->refreshShortcut();
    m_actions->refreshShortcuts();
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

    // Under the button that was clicked, like the other button menus (not
    // under the field, which starts far to the left of the cursor).
    m_filterMenu->popup(m_filterButton->mapToGlobal(QPoint(0, m_filterButton->height() + 4)));
}

void Sidebar::setTabList(TabList* list)
{
    auto* box = qobject_cast<QVBoxLayout*>(layout());

    // Replace the stretch that holds the place of the list, above the
    // scroll buttons and the background switcher (a taken layout item
    // belongs to the caller).
    const int index = box->count() - 3;
    const std::unique_ptr<QLayoutItem> stretch(box->takeAt(index));
    box->insertWidget(index, list, 1);
    m_list = list;
    connect(m_filter, &QLineEdit::textChanged, list, &TabList::setFilter);
    connect(list, &TabList::filterResetRequested, m_filter, &QLineEdit::clear);

    connect(m_filter, &QLineEdit::returnPressed, list, [list] {
        list->finishFilter(true);
    });

    connect(m_scrollTop, &QAbstractButton::clicked, list, &TabList::scrollToTop);
    connect(m_scrollBottom, &QAbstractButton::clicked, list, &TabList::scrollToBottom);

    // Each button dims at its end of the list; when it all fits there is
    // nowhere to go, and the whole row hides. Showing the row shortens the
    // list, which only makes it overflow more, so this cannot flip back and
    // forth.
    const auto refresh = [this, list] {
        const bool up = list->canScrollUp();
        const bool down = list->canScrollDown();
        m_scrollTop->setEnabled(up);
        m_scrollBottom->setEnabled(down);
        m_scrollRow->setVisible(up || down);
    };

    connect(list, &TabList::scrollEndsChanged, this, refresh);
    refresh();
}

void Sidebar::fitHeaderRow()
{
    const QMargins margins = m_headerRow->layout()->contentsMargins();
    const int needed = margins.left() + m_header->fullWidth() + kActionGap + m_actions->sizeHint().width() + margins.right();
    m_header->setWordmarkVisible(m_headerRow->width() >= needed);
}

bool Sidebar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_headerRow && event->type() == QEvent::Resize) {
        fitHeaderRow();
    }

    // The header row's empty part works like the title bar: a drag moves the
    // window (past the drag threshold the compositor takes the pointer, so
    // no release follows), a double-click toggles maximize.
    if (watched == m_headerRow) {
        const auto* mouse = dynamic_cast<QMouseEvent*>(event);

        if (mouse != nullptr && event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
            m_rowPressed = true;
            m_rowPressPosition = mouse->position().toPoint();
            return true;
        }

        if (mouse != nullptr && event->type() == QEvent::MouseMove && m_rowPressed) {
            if ((mouse->position().toPoint() - m_rowPressPosition).manhattanLength() >= QApplication::startDragDistance()) {
                m_rowPressed = false;

                if (QWindow* handle = window()->windowHandle()) {
                    handle->startSystemMove();
                }
            }

            return true;
        }

        if (mouse != nullptr && event->type() == QEvent::MouseButtonRelease) {
            m_rowPressed = false;
            return true;
        }

        if (mouse != nullptr && event->type() == QEvent::MouseButtonDblClick && mouse->button() == Qt::LeftButton) {
            m_rowPressed = false;
            window()->setWindowState(window()->windowState() ^ Qt::WindowMaximized);
            return true;
        }
    }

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
