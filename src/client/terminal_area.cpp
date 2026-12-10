// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/terminal_area.h"

#include "client/terminal_view.h"
#include "client/theme.h"

#include <QPainter>
#include <QVBoxLayout>

#include <algorithm>

namespace matute::client {

TerminalArea::TerminalArea(DaemonClient& daemon, QWidget* parent)
    : QWidget(parent)
    , m_view(new TerminalView(daemon, this))
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view);
    m_view->hide();
    connect(m_view, &TerminalView::actionRequested, this, &TerminalArea::actionRequested);
}

TerminalArea::~TerminalArea() = default;

void TerminalArea::applyLayout(const protocol::Layout& layout)
{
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
