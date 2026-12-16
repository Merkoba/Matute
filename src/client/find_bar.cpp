// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/find_bar.h"

#include "client/controls.h"
#include "client/theme.h"

#include <QBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>

namespace matute::client {

namespace {

constexpr int kFieldWidth = 200;
constexpr int kButtonSize = 24;

// Room for "2000 of 5000+" and "Restart daemon" without the bar changing
// width as the label does.
constexpr int kCountWidth = 96;

} // namespace

FindBar::FindBar(QWidget* parent)
    : QWidget(parent)
    , m_field(new QLineEdit(this))
    , m_count(new QLabel(this))
    , m_previous(new IconButton(Icon::ChevronUp, this))
    , m_next(new IconButton(Icon::ChevronDown, this))
{
    // The pane below must not show through, or get the clicks.
    setAttribute(Qt::WA_NoMousePropagation);
    setCursor(Qt::ArrowCursor);

    m_field->setPlaceholderText(QStringLiteral("Find"));
    m_field->setFont(theme::uiFont(theme::kUiTextPx));
    m_field->setFixedWidth(kFieldWidth);
    m_field->setMaxLength(1024);
    m_field->installEventFilter(this);

    m_field->setStyleSheet(
        QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 3px 8px; "
                       "selection-background-color: %4; } QLineEdit:focus { border-color: %5; }")
            .arg(
                theme::color(theme::kBgSidebar).name(),
                theme::color(theme::kText).name(),
                theme::color(theme::kBorder).name(),
                theme::color(theme::kSelection).name(QColor::HexArgb),
                theme::color(theme::kAccent).name()
            )
    );

    m_count->setFont(theme::uiFont(theme::kUiSmallPx + 1));
    m_count->setFixedWidth(kCountWidth);
    m_count->setAlignment(Qt::AlignCenter);
    m_previous->setAction(QStringLiteral("Previous Match"), QStringLiteral("Enter"));
    m_next->setAction(QStringLiteral("Next Match"), QStringLiteral("Shift+Enter"));
    auto* close = new IconButton(Icon::X, this);
    close->setAction(QStringLiteral("Close"), QStringLiteral("Esc"));

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(2);
    layout->addWidget(m_field);
    layout->addWidget(m_count);

    for (IconButton* button : {m_previous, m_next, close}) {
        button->setFixedSize(kButtonSize, kButtonSize);
        button->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(button);
    }

    connect(m_field, &QLineEdit::textChanged, this, &FindBar::textChanged);

    connect(m_previous, &QAbstractButton::clicked, this, [this] {
        Q_EMIT stepRequested(true);
    });

    connect(m_next, &QAbstractButton::clicked, this, [this] {
        Q_EMIT stepRequested(false);
    });

    connect(close, &QAbstractButton::clicked, this, &FindBar::closeRequested);
    setCount(0, 0, 0);
    adjustSize();
}

FindBar::~FindBar() = default;

QString FindBar::text() const
{
    return m_field->text();
}

void FindBar::setText(const QString& text)
{
    m_field->setText(text);
}

void FindBar::focusField()
{
    m_field->setFocus(Qt::ShortcutFocusReason);
    m_field->selectAll();
}

void FindBar::setCount(int current, int total, int shown)
{
    const bool searching = !m_field->text().isEmpty();
    const bool none = searching && total == 0;
    QString text;

    if (none) {
        text = QStringLiteral("No results");
    } else if (searching) {
        // More matches than can be stepped through: the newest ones are kept.
        const QString count = shown < total ? QStringLiteral("%1+").arg(shown) : QString::number(total);
        text = current > 0 ? QStringLiteral("%1 of %2").arg(current).arg(count) : count;
    }

    m_count->setText(text);
    m_count->setStyleSheet(QStringLiteral("color: %1;").arg(theme::color(none ? theme::kDanger : theme::kTextMuted).name()));
    m_previous->setEnabled(shown > 0);
    m_next->setEnabled(shown > 0);
}

void FindBar::setProblem(const QString& text)
{
    m_count->setText(text);
    m_count->setStyleSheet(QStringLiteral("color: %1;").arg(theme::color(theme::kDanger).name()));
    m_previous->setEnabled(false);
    m_next->setEnabled(false);
}

QString FindBar::countText() const
{
    return m_count->text();
}

void FindBar::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(theme::color(theme::kBorder));
    painter.setBrush(theme::color(theme::kBgCard));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton + 2, theme::kRadiusButton + 2);
}

bool FindBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched != m_field || event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }

    const auto* key = dynamic_cast<QKeyEvent*>(event);

    if (key == nullptr) {
        return QWidget::eventFilter(watched, event);
    }

    switch (key->key()) {
    case Qt::Key_Escape:
        Q_EMIT closeRequested();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        Q_EMIT stepRequested(!key->modifiers().testFlag(Qt::ShiftModifier));
        return true;
    case Qt::Key_Up:
        Q_EMIT stepRequested(true);
        return true;
    case Qt::Key_Down:
        Q_EMIT stepRequested(false);
        return true;
    default:
        return QWidget::eventFilter(watched, event);
    }
}

} // namespace matute::client
