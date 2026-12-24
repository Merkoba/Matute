// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/overlay.h"

#include "client/icons.h"
#include "client/controls.h"
#include "client/theme.h"

#include <QBoxLayout>
#include <QEvent>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QVariantAnimation>

#include <algorithm>
#include <iterator>

namespace matute::client {

namespace {

// Room around the card for its shadow, and the padding inside it.
constexpr int kCardMargin = theme::kShadowRadius + theme::kShadowOffset;
constexpr int kCardPadding = 24;
constexpr int kMarkSize = 40;

// A wrapping label of the card.
QLabel* makeCardLabel(QWidget* parent, int pixelSize, QFont::Weight weight, QRgb color)
{
    QLabel* label = makeLabel(QString(), color, pixelSize, weight);
    label->setParent(parent);
    label->setWordWrap(true);
    return label;
}

} // namespace

// The card: paints itself (shadow, fill, border) inside a margin.
class OverlayCard : public QWidget {
public:
    explicit OverlayCard(QWidget* parent)
        : QWidget(parent)
    {
    }

    bool showMark = false;

protected:
    // Clicks on the card itself don't fall through to the dim (cancel).
    void mousePressEvent(QMouseEvent* event) override { event->accept(); }

    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        const QRectF card = QRectF(rect()).adjusted(kCardMargin, kCardMargin, -kCardMargin, -kCardMargin);
        paintCard(painter, card);

        if (showMark) {
            painter.setRenderHint(QPainter::Antialiasing);
            paintIcon(painter, QRectF(card.left() + kCardPadding, card.top() + kCardPadding, kMarkSize, kMarkSize), Icon::AppIcon, kMarkSize);
        }
    }
};

Overlay::Overlay(QWidget* window)
    : QWidget(window)
    , m_window(window)
    , m_card(new OverlayCard(this))
    , m_content(new QVBoxLayout())
    , m_buttonRow(new QHBoxLayout())
    , m_title(makeCardLabel(m_card, theme::kUiTitlePx + 1, QFont::DemiBold, theme::kText))
    , m_message(makeCardLabel(m_card, theme::kUiTextPx, QFont::Normal, theme::kTextMuted))
    , m_fade(new QVariantAnimation(this))
{
    hide();
    setFocusPolicy(Qt::StrongFocus);
    auto* layout = new QVBoxLayout(m_card);
    layout->setContentsMargins(kCardMargin + kCardPadding, kCardMargin + kCardPadding, kCardMargin + kCardPadding, kCardMargin + kCardPadding);
    layout->setSpacing(8);
    layout->addWidget(m_title);
    layout->addWidget(m_message);
    m_message->hide();
    layout->addLayout(m_content);
    layout->addSpacing(12);
    m_buttonRow->setSpacing(8);
    m_buttonRow->addStretch(1);
    layout->addLayout(m_buttonRow);
    m_fade->setDuration(theme::kFadeMs);
    m_fade->setEasingCurve(QEasingCurve::OutCubic);
    m_fade->setStartValue(0.0);
    m_fade->setEndValue(1.0);

    // The dim and the card fade in together.
    auto* cardOpacity = new QGraphicsOpacityEffect(m_card);
    m_card->setGraphicsEffect(cardOpacity);

    connect(m_fade, &QVariantAnimation::valueChanged, this, [this, cardOpacity](const QVariant& value) {
        m_opacity = value.toReal();
        cardOpacity->setOpacity(m_opacity);
        update();
    });

    connect(m_fade, &QVariantAnimation::finished, this, [cardOpacity] {
        // A full-opacity effect still renders through an offscreen buffer.
        cardOpacity->setEnabled(false);
    });

    window->installEventFilter(this);
}

Overlay::~Overlay() = default;

void Overlay::setTitle(const QString& title)
{
    m_title->setText(title);
}

QString Overlay::title() const
{
    return m_title->text();
}

void Overlay::setMessage(const QString& message)
{
    m_message->setText(message);
    m_message->setVisible(!message.isEmpty());
}

void Overlay::setShowMark(bool show)
{
    m_card->showMark = show;
    auto* layout = qobject_cast<QVBoxLayout*>(m_card->layout());

    // The mark sits above the title.
    if (show && layout->indexOf(m_title) == 0) {
        layout->insertSpacing(0, kMarkSize + 8);
    }
}

void Overlay::addContent(QWidget* content)
{
    content->setParent(m_card);
    m_content->addWidget(content);
}

void Overlay::setCardWidth(int width)
{
    m_cardWidth = width;
}

void Overlay::setButtons(std::vector<Button> buttons)
{
    m_buttons = std::move(buttons);

    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        auto* widget = new TextButton(m_buttons.at(i).label, m_buttons.at(i).kind, m_card);
        widget->setMinimumWidth(widget->sizeHint().width() + 8);
        m_buttonRow->addWidget(widget);
        m_buttonWidgets.push_back(widget);

        connect(widget, &QAbstractButton::clicked, this, [this, i] {
            press(i);
        });
    }
}

TextButton* Overlay::button(const QString& label) const
{
    for (TextButton* widget : m_buttonWidgets) {
        if (widget->text() == label) {
            return widget;
        }
    }

    return nullptr;
}

void Overlay::layoutCard()
{
    setGeometry(m_window->rect());
    // Never narrower than its row of buttons needs (four of them overflow
    // the default width).
    const int width = std::min(std::max(m_cardWidth + (2 * kCardMargin), m_card->minimumSizeHint().width()), this->width());

    m_card->setFixedWidth(width);

    // Word-wrapped labels need the height for this width, not the size hint.
    const int wanted = m_card->hasHeightForWidth() ? m_card->heightForWidth(width) : m_card->sizeHint().height();
    const int height = std::min(wanted, this->height());
    m_card->setGeometry((this->width() - width) / 2, (this->height() - height) / 2, width, height);
}

void Overlay::open(bool animate)
{
    layoutCard();
    show();
    raise();

    // Initial focus on the accept button, so that Enter does what the dialog
    // is asking about; on the cancel button when there is none or it can't be
    // pressed yet (the icon picker's Choose with nothing highlighted).
    TextButton* initial = m_buttonWidgets.empty() ? nullptr : m_buttonWidgets.front();
    bool accepting = false;

    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        const bool accept = m_buttons.at(i).accept && m_buttonWidgets.at(i)->isEnabled();

        if (accept || (m_buttons.at(i).cancel && !accepting)) {
            initial = m_buttonWidgets.at(i);
            accepting = accept;
        }
    }

    if (initial != nullptr) {
        initial->setFocus(Qt::TabFocusReason);
    } else {
        setFocus();
    }

    if (animate) {
        m_opacity = 0;
        m_fade->start();
    } else {
        m_fade->stop();
        m_opacity = 1;
        m_card->graphicsEffect()->setEnabled(false);
        update();
    }
}

void Overlay::dismiss()
{
    if (m_closing) {
        return;
    }

    m_closing = true;
    hide();
    Q_EMIT finished();
    deleteLater();
}

void Overlay::press(std::size_t index)
{
    if (m_closing) {
        return;
    }

    std::function<void()> run = m_buttons.at(index).run;
    dismiss();

    if (run) {
        run();
    }
}

void Overlay::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    QColor dim = theme::color(theme::kBgOverlay);
    dim.setAlphaF(static_cast<float>(dim.alphaF() * m_opacity));
    painter.fillRect(rect(), dim);
}

void Overlay::keyPressEvent(QKeyEvent* event)
{
    const bool control = event->modifiers().testFlag(Qt::ControlModifier);

    switch (event->key()) {
    case Qt::Key_Escape:
        if (pressCancel()) {
            return;
        }

        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        // A held Enter (the one that opened the dialog, from the command
        // palette say) must not also confirm it.
        if (event->isAutoRepeat()) {
            break;
        }

        for (std::size_t i = 0; i < m_buttons.size(); ++i) {
            const bool target = control ? m_buttons.at(i).accept : m_buttonWidgets.at(i)->hasFocus();

            if (target) {
                press(i);
                return;
            }
        }

        break;
    default:
        break;
    }

    // Nothing reaches the terminal or the window's bindings while open.
    event->accept();
}

void Overlay::mousePressEvent(QMouseEvent* /*event*/)
{
    // A press on the dimmed area (the card's children take their own) cancels.
    pressCancel();
}

bool Overlay::pressCancel()
{
    const auto cancel = std::ranges::find_if(m_buttons, &Button::cancel);

    if (cancel == m_buttons.end()) {
        return false;
    }

    press(static_cast<std::size_t>(std::distance(m_buttons.begin(), cancel)));
    return true;
}

bool Overlay::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_window && event->type() == QEvent::Resize && isVisible()) {
        layoutCard();
    }

    return QWidget::eventFilter(watched, event);
}

bool Overlay::focusNextPrevChild(bool next)
{
    // Tab cycles through the card's buttons only.
    if (m_buttonWidgets.empty()) {
        return true;
    }

    const auto count = static_cast<int>(m_buttonWidgets.size());
    int current = -1;

    for (int i = 0; i < count; ++i) {
        if (m_buttonWidgets.at(static_cast<std::size_t>(i))->hasFocus()) {
            current = i;
        }
    }

    const int target = (((current + (next ? 1 : -1)) % count) + count) % count;
    m_buttonWidgets.at(static_cast<std::size_t>(target))->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    return true;
}

void confirmDiscard(QWidget* window, const QString& message, std::function<void()> discard)
{
    auto* confirm = new Overlay(window);
    confirm->setTitle(QStringLiteral("Discard unsaved changes?"));
    confirm->setMessage(message);

    confirm->setButtons({
        Overlay::Button{.label = QStringLiteral("Keep Editing"), .cancel = true},
        Overlay::Button{
            .label = QStringLiteral("Discard"),
            .kind = TextButton::Kind::Destructive,
            .run =
                [window, discard = std::move(discard)] {
                    discard();
                    window->close();
                },
            .accept = true,
        },
    });

    confirm->open();
}

} // namespace matute::client
