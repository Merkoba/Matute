// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/completion_list.h"

#include "client/theme.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QWheelEvent>

#include <algorithm>
#include <utility>

namespace matute::client {

CompletionList::CompletionList(QWidget* parent, std::function<void(int)> chosen)
    : QWidget(parent)
    , m_chosen(std::move(chosen))
{
    setFocusPolicy(Qt::NoFocus);
    setCursor(Qt::ArrowCursor);
    hide();
}

void CompletionList::setItems(std::vector<CompletionItem> items)
{
    m_items = std::move(items);
    m_index = 0;
    m_first = 0;
    const QFontMetrics metrics(font());
    int width = 160;

    for (const CompletionItem& item : m_items) {
        width = std::max(width, metrics.horizontalAdvance(item.label) + (6 * kPadding));
    }

    const int rows = std::min(static_cast<int>(m_items.size()), kVisibleRows);
    resize(std::min(width, kMaxWidth), (rows * kRowHeight) + (2 * kPadding));
    update();
}

void CompletionList::moveHighlight(int delta)
{
    if (m_items.empty()) {
        return;
    }

    m_index = std::clamp(m_index + delta, 0, static_cast<int>(m_items.size()) - 1);
    m_first = std::clamp(m_first, m_index - kVisibleRows + 1, m_index);
    update();
}

void CompletionList::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(theme::color(theme::kBorder), 1));
    painter.setBrush(theme::color(theme::kBgCard));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton, theme::kRadiusButton);
    painter.setFont(font());
    const int last = std::min(m_first + kVisibleRows, static_cast<int>(m_items.size()));

    for (int row = m_first; row < last; ++row) {
        const QRect area(kPadding, kPadding + ((row - m_first) * kRowHeight), width() - (2 * kPadding), kRowHeight);

        if (row == m_index) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(theme::kBgActive));
            painter.drawRoundedRect(area, 4, 4);
        }

        painter.setPen(theme::color(row == m_index ? theme::kText : theme::kTextMuted));
        const QRect text = area.adjusted(kPadding * 2, 0, -kPadding, 0);
        const QString label = painter.fontMetrics().elidedText(m_items.at(static_cast<std::size_t>(row)).label, Qt::ElideRight, text.width());
        painter.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, label);
    }
}

void CompletionList::mousePressEvent(QMouseEvent* event)
{
    const int row = m_first + static_cast<int>((event->position().y() - kPadding) / kRowHeight);

    if (row >= 0 && std::cmp_less(row, m_items.size()) && m_chosen) {
        m_chosen(row);
    }
}

void CompletionList::wheelEvent(QWheelEvent* event)
{
    const int maxFirst = std::max(0, static_cast<int>(m_items.size()) - kVisibleRows);
    m_first = std::clamp(m_first + (event->angleDelta().y() > 0 ? -1 : 1), 0, maxFirst);
    update();
}

} // namespace matute::client
