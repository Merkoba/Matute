// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/command_palette.h"

#include "client/controls.h"
#include "client/theme.h"

#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <utility>

namespace matute::client {

namespace {

constexpr int kCardWidth = 520;
constexpr int kCardTop = 72;
constexpr int kCardPadding = 10;
constexpr int kFieldHeight = 34;
constexpr int kRowHeight = 30;
constexpr int kMaxRows = 10;

// Space kept between the card and the window's edges in a small window.
constexpr int kWindowMargin = 16;

// 0: the label starts with the filter, 1: one of its words does, 2: neither.
int matchRank(const QString& label, const QString& filter)
{
    if (label.startsWith(filter, Qt::CaseInsensitive)) {
        return 0;
    }

    for (const QString& word : label.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (word.startsWith(filter, Qt::CaseInsensitive)) {
            return 1;
        }
    }

    return 2;
}

} // namespace

std::vector<std::size_t> filterPaletteItems(const std::vector<PaletteItem>& items, const QString& filter, const QStringList& recent)
{
    const QString trimmed = filter.trimmed();
    const QStringList words = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::array<std::vector<std::size_t>, 3> ranked;

    for (std::size_t i = 0; i < items.size(); ++i) {
        const QString& label = items.at(i).label;

        const bool matches = std::ranges::all_of(words, [&label](const QString& word) {
            return label.contains(word, Qt::CaseInsensitive);
        });

        if (matches) {
            ranked.at(static_cast<std::size_t>(trimmed.isEmpty() ? 0 : matchRank(label, trimmed))).push_back(i);
        }
    }

    // A row's place among the recent ones; the rows never run share the last.
    const auto recency = [&items, &recent](std::size_t index) {
        const qsizetype place = recent.indexOf(items.at(index).label);
        return place < 0 ? recent.size() : place;
    };

    std::vector<std::size_t> out;

    for (std::vector<std::size_t>& group : ranked) {
        std::ranges::stable_sort(group, {}, recency);
        out.insert(out.end(), group.begin(), group.end());
    }

    return out;
}

CommandPalette::CommandPalette(QWidget* window, std::vector<PaletteItem> items, QStringList recent)
    : QWidget(window)
    , m_window(window)
    , m_field(new QLineEdit(this))
    , m_items(std::move(items))
    , m_recent(std::move(recent))
{
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    m_field->setPlaceholderText(QStringLiteral("Run a command, go to a tab, open a layout"));
    m_field->setFont(theme::uiFont(theme::kUiTextPx + 1));
    m_field->setFrame(false);
    m_field->installEventFilter(this);

    m_field->setStyleSheet(
        QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 0 10px; "
                       "selection-background-color: %4; } QLineEdit:focus { border-color: %5; }")
            .arg(
                theme::color(theme::kBgSidebar).name(),
                theme::color(theme::kText).name(),
                theme::color(theme::kBorder).name(),
                theme::color(theme::kSelection).name(QColor::HexArgb),
                theme::color(theme::kAccent).name()
            )
    );

    connect(m_field, &QLineEdit::textChanged, this, &CommandPalette::applyFilter);
    window->installEventFilter(this);
    applyFilter();
}

CommandPalette::~CommandPalette() = default;

void CommandPalette::open()
{
    layoutCard();
    show();
    raise();
    m_field->setFocus(Qt::PopupFocusReason);
}

void CommandPalette::dismiss()
{
    if (std::exchange(m_closing, true)) {
        return;
    }

    hide();
    Q_EMIT finished();
    deleteLater();
}

QStringList CommandPalette::shownLabels() const
{
    QStringList labels;

    for (const std::size_t index : m_shown) {
        labels.append(m_items.at(index).label);
    }

    return labels;
}

QString CommandPalette::highlightedLabel() const
{
    return std::cmp_less(m_highlighted, m_shown.size()) ? m_items.at(m_shown.at(static_cast<std::size_t>(m_highlighted))).label : QString();
}

void CommandPalette::applyFilter()
{
    m_shown = filterPaletteItems(m_items, m_field->text(), m_recent);
    m_highlighted = 0;
    m_scroll = 0;
    layoutCard();
    update();
}

void CommandPalette::moveHighlight(int delta)
{
    const int count = static_cast<int>(m_shown.size());

    if (count == 0) {
        return;
    }

    // Single steps wrap; a page stops at the ends.
    if (delta == 1 || delta == -1) {
        m_highlighted = (m_highlighted + delta + count) % count;
    } else {
        m_highlighted = std::clamp(m_highlighted + delta, 0, count - 1);
    }

    // Keep the highlighted row among the ones drawn.
    m_scroll = std::clamp(m_scroll, m_highlighted - visibleRows() + 1, m_highlighted);
    update();
}

void CommandPalette::runHighlighted()
{
    if (std::cmp_greater_equal(m_highlighted, m_shown.size())) {
        return;
    }

    // Closed first: the row may open something that wants the focus (a
    // rename field, a menu), and finished() gives it back to the terminal.
    const PaletteItem& item = m_items.at(m_shown.at(static_cast<std::size_t>(m_highlighted)));
    const std::function<void()> run = item.run;
    const QString label = item.label;
    dismiss();
    Q_EMIT itemRun(label);

    if (run) {
        run();
    }
}

int CommandPalette::visibleRows() const
{
    return std::min(static_cast<int>(m_shown.size()), kMaxRows);
}

QRect CommandPalette::cardRect() const
{
    const int cardWidth = std::min(kCardWidth, width() - (2 * kWindowMargin));

    // One row of height for "No matching commands" when the list is empty.
    const int listHeight = std::max(visibleRows(), 1) * kRowHeight;
    const int cardHeight = kCardPadding + kFieldHeight + 6 + listHeight + kCardPadding;
    return {(width() - cardWidth) / 2, std::min(kCardTop, std::max(kWindowMargin, (height() - cardHeight) / 2)), cardWidth, cardHeight};
}

QRect CommandPalette::listRect() const
{
    const QRect card = cardRect();
    const int top = card.top() + kCardPadding + kFieldHeight + 6;
    return {card.left() + kCardPadding, top, card.width() - (2 * kCardPadding), std::max(visibleRows(), 1) * kRowHeight};
}

int CommandPalette::rowAt(QPoint position) const
{
    const QRect list = listRect();

    if (!list.contains(position)) {
        return -1;
    }

    const int row = m_scroll + ((position.y() - list.top()) / kRowHeight);
    return std::cmp_less(row, m_shown.size()) ? row : -1;
}

void CommandPalette::layoutCard()
{
    setGeometry(m_window->rect());
    const QRect card = cardRect();
    m_field->setGeometry(card.left() + kCardPadding, card.top() + kCardPadding, card.width() - (2 * kCardPadding), kFieldHeight);
}

void CommandPalette::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    // Lighter than a dialog's dim: the terminals stay readable behind it.
    QColor dim = theme::color(theme::kBgOverlay);
    dim.setAlphaF(dim.alphaF() * 0.5F);
    painter.fillRect(rect(), dim);

    paintCard(painter, cardRect());
    const QRect list = listRect();
    painter.setFont(theme::uiFont(theme::kUiTextPx));

    if (m_shown.empty()) {
        painter.setPen(theme::color(theme::kTextMuted));
        painter.drawText(list, Qt::AlignCenter, QStringLiteral("No matching commands"));
        return;
    }

    const QFont labelFont = theme::uiFont(theme::kUiTextPx);
    const QFont detailFont = theme::uiFont(theme::kUiSmallPx + 1);

    for (int i = 0; i < visibleRows(); ++i) {
        const int row = m_scroll + i;

        if (std::cmp_greater_equal(row, m_shown.size())) {
            break;
        }

        const PaletteItem& item = m_items.at(m_shown.at(static_cast<std::size_t>(row)));
        const QRect area(list.left(), list.top() + (i * kRowHeight), list.width(), kRowHeight);

        if (row == m_highlighted) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(theme::color(theme::kBgActive));
            painter.drawRoundedRect(area.adjusted(0, 1, 0, -1), theme::kRadiusButton, theme::kRadiusButton);
        }

        const QRect text = area.adjusted(10, 0, -10, 0);
        painter.setFont(detailFont);
        const int detailWidth = item.detail.isEmpty() ? 0 : painter.fontMetrics().horizontalAdvance(item.detail) + 12;
        painter.setPen(theme::color(theme::kTextMuted));
        painter.drawText(text, Qt::AlignVCenter | Qt::AlignRight, item.detail);
        painter.setFont(labelFont);
        painter.setPen(theme::color(theme::kText));
        const QRect labelArea = text.adjusted(0, 0, -detailWidth, 0);
        painter.drawText(labelArea, Qt::AlignVCenter | Qt::AlignLeft, painter.fontMetrics().elidedText(item.label, Qt::ElideRight, labelArea.width()));
    }
}

void CommandPalette::mousePressEvent(QMouseEvent* event)
{
    if (!cardRect().contains(event->position().toPoint())) {
        dismiss();
        return;
    }

    if (const int row = rowAt(event->position().toPoint()); row >= 0 && event->button() == Qt::LeftButton) {
        m_highlighted = row;
        runHighlighted();
    }
}

void CommandPalette::mouseMoveEvent(QMouseEvent* event)
{
    if (const int row = rowAt(event->position().toPoint()); row >= 0 && row != m_highlighted) {
        m_highlighted = row;
        update();
    }
}

void CommandPalette::wheelEvent(QWheelEvent* event)
{
    const int count = static_cast<int>(m_shown.size());
    const int steps = event->angleDelta().y() > 0 ? -1 : 1;
    m_scroll = std::clamp(m_scroll + steps, 0, std::max(0, count - visibleRows()));
    event->accept();
    update();
}

bool CommandPalette::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_window && event->type() == QEvent::Resize) {
        layoutCard();
        return false;
    }

    if (watched != m_field || event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }

    const auto* key = dynamic_cast<QKeyEvent*>(event);

    if (key == nullptr) {
        return QWidget::eventFilter(watched, event);
    }

    switch (key->key()) {
    case Qt::Key_Escape:
        dismiss();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        runHighlighted();
        return true;
    case Qt::Key_Up:
        moveHighlight(-1);
        return true;
    case Qt::Key_Down:
        moveHighlight(1);
        return true;
    case Qt::Key_PageUp:
        moveHighlight(-kMaxRows);
        return true;
    case Qt::Key_PageDown:
        moveHighlight(kMaxRows);
        return true;
    default:
        return QWidget::eventFilter(watched, event);
    }
}

} // namespace matute::client
