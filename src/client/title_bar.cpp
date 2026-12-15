// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/title_bar.h"

#include "client/action_buttons.h"
#include "client/controls.h"
#include "client/icons.h"
#include "client/sidebar.h"
#include "client/tab_list.h"
#include "client/theme.h"

#include <QAbstractButton>
#include <QApplication>
#include <QBoxLayout>
#include <QEnterEvent>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTextDocument>
#include <QToolTip>
#include <QWindow>

#include <algorithm>
#include <vector>

namespace matute::client {

namespace {

// Space kept between the info and the widgets on either side.
constexpr int kTitleGap = 16;

// Space between the menu button's edge and the action buttons.
constexpr int kActionsGap = 4;

// Space between the info's parts.
constexpr int kPartGap = 12;

// Narrowest an elided directory or status gets before it is dropped.
constexpr int kMinPartWidth = 64;

// The "2/3" pill: horizontal padding (both sides together) and height.
constexpr int kPillPadding = 10;
constexpr int kPillHeight = 16;

// The status dot's diameter and the gap after it.
constexpr int kDotSize = 6;
constexpr int kDotGap = 6;

enum class PartKind { Title, Location, Pill, Status };

// One part of the info as laid out: its text width (after cutting) plus
// non-text width (pill padding, status dot).
struct Part {
    PartKind kind;
    QString text;
    QFont font;
    int extra = 0;
    int width = 0;
    int natural = 0;
    bool shown = true;
};

bool isPathChar(QChar c)
{
    return c.isLetterOrNumber() || c == QLatin1Char('/') || c == QLatin1Char('.') || c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('~');
}

// Whether text mentions path as a whole path (not as part of a longer one),
// as in "user@host: ~/code".
bool mentionsPath(const QString& text, const QString& path)
{
    if (path.isEmpty()) {
        return false;
    }

    for (qsizetype at = text.indexOf(path); at >= 0; at = text.indexOf(path, at + 1)) {
        const qsizetype end = at + path.size();
        const bool startsClean = at == 0 || !isPathChar(text.at(at - 1));
        const bool endsClean = end == text.size() || !isPathChar(text.at(end));

        if (startsClean && endsClean) {
            return true;
        }
    }

    return false;
}

QColor stateColor(protocol::AgentState state)
{
    switch (state) {
    case protocol::AgentState::NeedsInput:
        return theme::color(theme::kStateAttention);
    case protocol::AgentState::Done:
        return theme::color(theme::kStateDone);
    case protocol::AgentState::Working:
    case protocol::AgentState::Idle:
    case protocol::AgentState::None:
        break;
    }

    return theme::color(theme::kAccent);
}

} // namespace

TitleInfo makeTitleInfo(const PaneInfo& pane, int paneIndex, int paneCount)
{
    TitleInfo info;
    info.title = pane.title;
    info.paneIndex = paneIndex;
    info.paneCount = paneCount;
    info.agentSummary = agentSummary(pane);
    info.agentState = info.agentSummary.isEmpty() ? protocol::AgentState::None : pane.agentState;

    // Shells often put the directory in the title; don't show it twice.
    if (!pane.remoteHost.isEmpty()) {
        if (!mentionsPath(pane.title, pane.remoteCwd)) {
            info.location = pane.remoteHost + QLatin1Char(':') + pane.remoteCwd;
        }
    } else {
        // The title is checked against both forms, whichever the label shows.
        if (!mentionsPath(pane.title, pane.cwd) && !mentionsPath(pane.title, shortenHome(pane.cwd))) {
            info.location = displayDirectory(pane.cwd);
        }
    }

    return info;
}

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
    , m_actions(new ActionButtons(true, this))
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
    layout->addSpacing(kActionsGap);
    layout->addWidget(m_actions);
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

void TitleBar::refreshShortcuts()
{
    m_header->refreshShortcut();
    m_actions->refreshShortcuts();
}

void TitleBar::setInfo(const TitleInfo& info)
{
    if (info != m_info) {
        m_info = info;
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

    m_infoRect = {};
    m_infoCut = false;

    // Centered on the whole bar when it fits, else pushed aside (and then
    // cut) so it never runs under the action buttons or the window buttons.
    const int left = m_actions->geometry().right() + kTitleGap;
    const int right = m_minimize->geometry().left() - kTitleGap;
    const int available = right - left;

    if (available <= 0) {
        return;
    }

    const QFont titleFont = theme::uiFont(theme::kUiTextPx, QFont::Medium);
    const QFont textFont = theme::uiFont(theme::kUiTextPx);
    const QFont smallFont = theme::uiFont(theme::kUiSmallPx);
    std::vector<Part> parts;

    // Most important first: when space is short the last part shown is cut
    // or dropped first.
    if (!m_info.title.isEmpty()) {
        parts.push_back({.kind = PartKind::Title, .text = m_info.title, .font = titleFont});
    }

    if (!m_info.location.isEmpty()) {
        parts.push_back({.kind = PartKind::Location, .text = m_info.location, .font = textFont});
    }

    if (m_info.paneCount > 1) {
        QString position = QStringLiteral("%1/%2").arg(m_info.paneIndex).arg(m_info.paneCount);

        if (m_info.zoomed) {
            position += QStringLiteral(" · zoomed");
        }

        parts.push_back({.kind = PartKind::Pill, .text = position, .font = smallFont, .extra = kPillPadding});
    }

    if (!m_info.agentSummary.isEmpty()) {
        parts.push_back({.kind = PartKind::Status, .text = m_info.agentSummary, .font = textFont, .extra = kDotSize + kDotGap});
    }

    if (parts.empty()) {
        return;
    }

    for (Part& part : parts) {
        part.natural = QFontMetrics(part.font).horizontalAdvance(part.text);
        part.width = part.natural;
    }

    const auto total = [&parts] {
        int sum = 0;
        int count = 0;

        for (const Part& part : parts) {
            if (part.shown) {
                sum += part.extra + part.width;
                count += 1;
            }
        }

        return sum + (kPartGap * std::max(0, count - 1));
    };

    // Cut from the least important part up: the status and directory elide
    // down to kMinPartWidth and are dropped below it, the pill is dropped,
    // and the title elides as far as needed.
    for (auto part = parts.rbegin(); part != parts.rend() && total() > available; ++part) {
        const int excess = total() - available;
        m_infoCut = true;

        if (part->kind == PartKind::Title) {
            part->width = std::max(0, part->width - excess);
        } else if (part->kind != PartKind::Pill && part->width - excess >= kMinPartWidth) {
            part->width -= excess;
        } else {
            part->shown = false;
        }
    }

    // Elide the parts that were narrowed; elidedText may come out narrower.
    // Untouched parts are left alone, since elidedText can cut a string at
    // exactly its own horizontalAdvance (rounding).
    for (Part& part : parts) {
        if (!part.shown || part.width >= part.natural) {
            continue;
        }

        const QFontMetrics metrics(part.font);
        const Qt::TextElideMode mode = part.kind == PartKind::Location ? Qt::ElideLeft : Qt::ElideRight;
        part.text = metrics.elidedText(part.text, mode, part.width);
        part.width = metrics.horizontalAdvance(part.text);
    }

    const int width = total();
    int x = std::clamp((this->width() - width) / 2, left, std::max(left, right - width));
    m_infoRect = QRect(x, 0, width, height());
    const bool active = m_window->isActiveWindow();
    const QColor muted = theme::color(theme::kTextMuted);
    painter.setRenderHint(QPainter::Antialiasing);

    for (const Part& part : parts) {
        if (!part.shown || part.text.isEmpty()) {
            continue;
        }

        painter.setFont(part.font);

        switch (part.kind) {
        case PartKind::Title:
            painter.setPen(theme::color(active ? theme::kText : theme::kTextMuted));
            painter.drawText(QRect(x, 0, part.width, height()), Qt::AlignVCenter | Qt::AlignLeft, part.text);
            break;
        case PartKind::Location:
            painter.setPen(muted);
            painter.drawText(QRect(x, 0, part.width, height()), Qt::AlignVCenter | Qt::AlignLeft, part.text);
            break;
        case PartKind::Pill: {
            const QRectF pill(x, (height() - kPillHeight) / 2.0, part.width + part.extra, kPillHeight);
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(theme::kBgActive));
            painter.drawRoundedRect(pill, 4, 4);
            painter.setPen(muted);
            painter.drawText(pill, Qt::AlignCenter, part.text);
            break;
        }
        case PartKind::Status: {
            const QPointF center(x + (kDotSize / 2.0), height() / 2.0);
            painter.setPen(Qt::NoPen);
            painter.setBrush(stateColor(m_info.agentState));
            painter.drawEllipse(center, kDotSize / 2.0, kDotSize / 2.0);
            painter.setPen(muted);
            painter.drawText(QRect(x + part.extra, 0, part.width, height()), Qt::AlignVCenter | Qt::AlignLeft, part.text);
            break;
        }
        }

        x += part.extra + part.width + kPartGap;
    }
}

bool TitleBar::event(QEvent* event)
{
    // When the info had to be cut, hovering it shows all of it.
    if (event->type() == QEvent::ToolTip) {
        const auto* help = dynamic_cast<QHelpEvent*>(event);

        if (help != nullptr && m_infoCut && m_infoRect.contains(help->pos())) {
            QString position = m_info.paneCount > 1 ? QStringLiteral("Pane %1 of %2").arg(m_info.paneIndex).arg(m_info.paneCount) : QString();

            if (m_info.zoomed && !position.isEmpty()) {
                position += QStringLiteral(" (zoomed)");
            }

            QStringList lines;

            for (const QString& line : {m_info.title, m_info.location, position, m_info.agentSummary}) {
                if (!line.isEmpty()) {
                    lines.append(line);
                }
            }

            // The title and status come from programs: shown as plain text, so
            // one that starts with a tag can't render as rich text.
            const QString text = Qt::convertFromPlainText(lines.join(QLatin1Char('\n')), Qt::WhiteSpaceNormal);
            QToolTip::showText(help->globalPos(), text, this, m_infoRect);
        } else {
            QToolTip::hideText();
            event->ignore();
        }

        return true;
    }

    return QWidget::event(event);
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
