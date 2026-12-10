// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/terminal_area.h"

#include "client/controls.h"
#include "client/icons.h"
#include "client/terminal_view.h"
#include "client/theme.h"

#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace matute::client {

namespace {

constexpr int kEmptyMarkSize = 56;

// The empty state (every tab closed; the window stays open): app mark,
// "Matute" and a New Tab button with its shortcut.
class EmptyState : public QWidget {
public:
    explicit EmptyState(QWidget* parent)
        : QWidget(parent)
        , m_button(new TextButton(QStringLiteral("New Tab"), TextButton::Kind::Primary, this))
    {
        m_button->setIcon(Icon::Plus);
        m_button->setFocusPolicy(Qt::NoFocus);
        m_button->resize(m_button->sizeHint() + QSize(12, 0));
    }

protected:
    void resizeEvent(QResizeEvent* /*event*/) override
    {
        m_button->move((width() - m_button->width()) / 2, (height() / 2) + 24);
    }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal center = width() / 2.0;
        const qreal middle = height() / 2.0;
        paintIcon(painter, QRectF(center - (kEmptyMarkSize / 2.0), middle - 96, kEmptyMarkSize, kEmptyMarkSize), Icon::AppMark, kEmptyMarkSize);
        painter.setPen(theme::color(theme::kText));
        painter.setFont(theme::uiFont(20, QFont::DemiBold));
        painter.drawText(QRectF(0, middle - 32, width(), 32), Qt::AlignCenter, QStringLiteral("Matute"));
        painter.setPen(theme::color(theme::kTextMuted));
        painter.setFont(theme::uiFont(theme::kUiSmallPx + 1));
        const QRectF hint(0, m_button->geometry().bottom() + 10, width(), 18);
        painter.drawText(hint, Qt::AlignCenter, shortcutText(Action::NewTab));
    }

private:
    TextButton* m_button;
};

} // namespace

TerminalArea::TerminalArea(DaemonClient& daemon, QWidget* parent)
    : QWidget(parent)
    , m_view(new TerminalView(daemon, this))
    , m_empty(new EmptyState(this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view);
    layout->addWidget(m_empty);
    m_view->hide();
    m_empty->hide();
    connect(m_view, &TerminalView::actionRequested, this, &TerminalArea::actionRequested);

    connect(m_empty->findChild<TextButton*>(), &QAbstractButton::clicked, this, [this] {
        Q_EMIT actionRequested(Action::NewTab);
    });
}

TerminalArea::~TerminalArea() = default;

void TerminalArea::applyLayout(const protocol::Layout& layout)
{
    m_hasTabs = !layout.tabs.empty();
    const auto active = std::ranges::find(layout.tabs, layout.activeTab, &protocol::TabLayout::id);
    m_view->setPane(active == layout.tabs.end() ? 0 : active->focusedPane);
    updateVisibility();
}

void TerminalArea::applyUpdate(const protocol::ScreenUpdate& update)
{
    m_view->applyUpdate(update);
}

void TerminalArea::resendSizes()
{
    m_view->resendSize();
}

void TerminalArea::setStatusText(const QString& text)
{
    m_status = text;
    updateVisibility();
}

protocol::PaneId TerminalArea::focusedPane() const
{
    return m_view->pane();
}

TerminalView* TerminalArea::viewFor(protocol::PaneId pane) const
{
    return pane != 0 && m_view->pane() == pane ? m_view : nullptr;
}

void TerminalArea::focusTerminal()
{
    if (m_view->isVisible()) {
        m_view->setFocus();
    }
}

void TerminalArea::updateVisibility()
{
    const bool showTerminal = m_status.isEmpty() && m_view->pane() != 0;
    m_view->setVisible(showTerminal);
    m_empty->setVisible(m_status.isEmpty() && !m_hasTabs);
    update();
}

void TerminalArea::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgTerminal));

    if (!m_status.isEmpty()) {
        painter.setPen(theme::color(theme::kTextMuted));
        painter.setFont(theme::uiFont(theme::kUiTextPx));
        painter.drawText(rect().adjusted(32, 32, -32, -32), Qt::AlignCenter | Qt::TextWordWrap, m_status);
    }
}

} // namespace matute::client
