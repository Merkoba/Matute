// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/controls.h"

#include "client/theme.h"
#include "protocol/layout.h"

#include <QCursor>
#include <QEnterEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QVariantAnimation>
#include <QWindow>

#include <algorithm>
#include <cmath>

namespace matute::client {

namespace {

// An IconButton's glyph (setGlyph): a symbol the size of the line icons, or
// a letter.
constexpr int kGlyphPx = 11;
constexpr int kGlyphLetterPx = 12;

constexpr int kButtonHeight = 32;
constexpr int kButtonPadding = 14;
constexpr int kIconTextGap = 8;

// A check box: the box's side, and what a disabled control fades to.
constexpr int kCheckBoxSize = 16;
constexpr int kCheckBoxHeight = 24;
constexpr qreal kDisabledOpacity = 0.45;

// Hover fill strength on top of the button's base color.
constexpr qreal kHoverLighten = 0.12;

// Pressed buttons darken their fill slightly.
constexpr qreal kPressedDarken = 0.15;

// How far below the pointer's hotspot a tooltip starts, in compositor pixels
// (a common cursor size; QToolTip uses the theme's cursor size, which is
// often a too small default under Wayland).
constexpr int kCursorClearance = 24;

// Gap between the pointer's hotspot and a tooltip flipped above it.
constexpr int kAboveCursorGap = 6;

// Draws the 1px accent focus ring inside a button's rounded rectangle.
void paintFocusRing(QPainter& painter, const QRectF& rect)
{
    painter.setPen(QPen(theme::color(theme::kAccent), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusButton, theme::kRadiusButton);
}

} // namespace

HoverFader::HoverFader(QWidget* widget, bool followMouse)
    : QObject(widget)
    , m_widget(widget)
    , m_animation(new QVariantAnimation(this))
{
    m_animation->setDuration(theme::kHoverMs);
    m_animation->setEasingCurve(QEasingCurve::OutCubic);

    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_value = value.toReal();
        m_widget->update();
    });

    if (followMouse) {
        widget->installEventFilter(this);
    }
}

HoverFader::~HoverFader() = default;

void HoverFader::setHovered(bool hovered)
{
    m_animation->stop();
    m_animation->setStartValue(m_value);
    m_animation->setEndValue(hovered ? 1.0 : 0.0);
    m_animation->start();
}

bool HoverFader::eventFilter(QObject* watched, QEvent* event)
{
    // Only watches its widget; the widget still gets the event.
    if (event->type() == QEvent::Enter) {
        setHovered(true);
    } else if (event->type() == QEvent::Leave) {
        setHovered(false);
    }

    return QObject::eventFilter(watched, event);
}

QLabel* makeLabel(const QString& text, QRgb color, int pixelSize, QFont::Weight weight)
{
    auto* label = new QLabel(text);
    label->setFont(theme::uiFont(pixelSize, weight));
    label->setTextFormat(Qt::PlainText);
    setLabelColor(*label, color);
    return label;
}

QFont withoutLigatures(QFont font)
{
    font.setFeature(QFont::Tag("calt"), 0);
    font.setFeature(QFont::Tag("liga"), 0);
    return font;
}

void setLabelColor(QLabel& label, QRgb color)
{
    label.setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
}

QWidget* makeSidebarPanel(const QString& edge)
{
    // A name of its own, so the rule styles only this widget and not its children.
    auto* panel = new QWidget();
    panel->setObjectName(QStringLiteral("sidebarPanel"));
    panel->setAttribute(Qt::WA_StyledBackground);

    panel->setStyleSheet(QStringLiteral("#sidebarPanel { background: %1; %2: 1px solid %3; }")
                             .arg(theme::color(theme::kBgSidebar).name(), edge, theme::color(theme::kBorder).name()));

    return panel;
}

QColor mix(QColor a, QColor b, qreal t)
{
    return QColor::fromRgbF(
        static_cast<float>(a.redF() + ((b.redF() - a.redF()) * t)),
        static_cast<float>(a.greenF() + ((b.greenF() - a.greenF()) * t)),
        static_cast<float>(a.blueF() + ((b.blueF() - a.blueF()) * t)),
        static_cast<float>(a.alphaF() + ((b.alphaF() - a.alphaF()) * t))
    );
}

void paintShadow(QPainter& painter, const QRectF& rect, qreal radius)
{
    // Approximates a blur with stacked translucent rounded rectangles, the
    // outermost faintest; cheap and smooth enough for a soft drop shadow.
    painter.save();
    painter.setPen(Qt::NoPen);
    const QColor shadow = theme::color(theme::kShadow);
    const int steps = theme::kShadowRadius;
    const QRectF base = rect.translated(0, theme::kShadowOffset);

    for (int i = steps; i > 0; --i) {
        QColor layer = shadow;

        // Each layer adds a little; the inner ones overlap the most.
        layer.setAlphaF(static_cast<float>(shadow.alphaF() / steps * 1.2));
        painter.setBrush(layer);
        const qreal grow = i * 0.75;
        painter.drawRoundedRect(base.adjusted(-grow, -grow, grow, grow), radius + grow, radius + grow);
    }

    painter.restore();
}

void paintCard(QPainter& painter, const QRectF& rect)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    paintShadow(painter, rect, theme::kRadiusCard);
    painter.setPen(QPen(theme::color(theme::kBorder), 1));
    painter.setBrush(theme::color(theme::kBgCard));
    painter.drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), theme::kRadiusCard, theme::kRadiusCard);
    painter.restore();
}

TipAbove::TipAbove(QWidget* parent)
    : QObject(parent)
    , m_label(new QLabel(parent, Qt::ToolTip | Qt::FramelessWindowHint))
{
    // Transparent outside the rounded border, like QToolTip.
    m_label->setAttribute(Qt::WA_StyledBackground);
    m_label->setAttribute(Qt::WA_ShowWithoutActivating);
    m_label->setStyleSheet(QStringLiteral("QLabel { %1 }").arg(theme::toolTipStyle()));
    m_label->hide();
}

TipAbove::~TipAbove() = default;

void TipAbove::watch(QWidget* widget)
{
    widget->installEventFilter(this);
}

void TipAbove::showFor(QWidget* widget)
{
    const QString text = widget->toolTip();

    if (text.isEmpty()) {
        m_label->hide();
        return;
    }

    m_label->setText(text);
    m_label->adjustSize();

    // Centered over the widget with a small gap, kept inside the window
    // horizontally (the switcher's arrows sit near its left edge).
    constexpr int kGap = 6;
    constexpr int kEdge = 4;
    const QWidget* top = widget->window();
    QPoint position = widget->mapTo(top, QPoint((widget->width() - m_label->width()) / 2, -m_label->height() - kGap));
    position.setX(std::clamp(position.x(), kEdge, std::max(kEdge, top->width() - m_label->width() - kEdge)));
    m_label->move(top->mapToGlobal(position));
    m_label->show();
}

bool TipAbove::eventFilter(QObject* watched, QEvent* event)
{
    auto* widget = qobject_cast<QWidget*>(watched);

    if (widget == nullptr) {
        return QObject::eventFilter(watched, event);
    }

    switch (event->type()) {
    case QEvent::ToolTip:
        // Ours instead of QToolTip's.
        showFor(widget);
        return true;
    case QEvent::Leave:
    case QEvent::MouseButtonPress:
    case QEvent::Hide:
    case QEvent::WindowDeactivate:
        m_label->hide();
        break;
    default:
        break;
    }

    return QObject::eventFilter(watched, event);
}

TipGuard::TipGuard(QObject* parent)
    : QObject(parent)
{
}

TipGuard::~TipGuard() = default;

bool TipGuard::eventFilter(QObject* watched, QEvent* event)
{
    // Only Show: a Move can also be the compositor's own placement, and
    // correcting that could fight it. A tip QToolTip moves while visible
    // (reused for another spot) keeps Qt's position, still input-transparent.
    if (event->type() != QEvent::Show) {
        return QObject::eventFilter(watched, event);
    }

    auto* tip = qobject_cast<QWidget*>(watched);

    if (tip == nullptr || !tip->isWindow() || tip->windowType() != Qt::ToolTip) {
        return QObject::eventFilter(watched, event);
    }

    // Show arrives before the native window is mapped, so both the flag and
    // the move below apply to the popup the compositor first sees. Setting it
    // on the QWindow (not the widget) doesn't recreate anything.
    if (QWindow* handle = tip->windowHandle(); handle != nullptr && !handle->flags().testFlag(Qt::WindowTransparentForInput)) {
        handle->setFlag(Qt::WindowTransparentForInput);
    }

    const QPoint cursor = QCursor::pos();
    const QRect rect = tip->geometry();

    // A tip already above the pointer (TipAbove's, or QToolTip's own flip)
    // can't cover it.
    if (rect.bottom() < cursor.y()) {
        return QObject::eventFilter(watched, event);
    }

    // interface.scale enlarges Qt's units but not the cursor.
    const int clearance = static_cast<int>(std::ceil(kCursorClearance / theme::interfaceScale()));
    int top = std::max(rect.top(), cursor.y() + clearance);
    const QWidget* window = tip->parentWidget() != nullptr ? tip->parentWidget()->window() : nullptr;

    // Past the window's bottom it would likely be past the work area too,
    // where the compositor slides it back up over the pointer.
    if (window != nullptr && top + rect.height() > window->mapToGlobal(QPoint(0, window->height())).y()) {
        top = cursor.y() - kAboveCursorGap - rect.height();
    }

    // By the offset: move() places the frame and geometry() is the client
    // area, which differ when the platform gives the tip a frame.
    if (top != rect.top()) {
        tip->move(tip->pos() + QPoint(0, top - rect.top()));
    }

    return QObject::eventFilter(watched, event);
}

IconButton::IconButton(Icon icon, QWidget* parent)
    : QAbstractButton(parent)
    , m_icon(icon)
    , m_hover(new HoverFader(this))
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_Hover);
}

IconButton::~IconButton() = default;

void IconButton::setAction(const QString& name, const QString& shortcut, const QString& hint)
{
    // The tip is rich text and the parts are plain: a user binding such as
    // "Ctrl+<" or "Ctrl+&" would otherwise break the markup.
    const QString muted = theme::color(theme::kTextMuted).name();
    const QString plainName = name.toHtmlEscaped();
    QString tip = shortcut.isEmpty() ? plainName : QStringLiteral("%1  <span style='color:%2'>%3</span>").arg(plainName, muted, shortcut.toHtmlEscaped());

    if (!hint.isEmpty()) {
        tip += QStringLiteral("<br><span style='color:%1'>%2</span>").arg(muted, hint.toHtmlEscaped());
    }

    setAccessibleName(name);
    setToolTip(tip);
}

void IconButton::setTint(std::optional<theme::Token> tint)
{
    m_tint = tint;
    update();
}

void IconButton::setGlyph(const QString& text, bool symbol)
{
    m_glyph = text;
    m_glyphIsSymbol = symbol;
    update();
}

QSize IconButton::sizeHint() const
{
    return {theme::kActionRowHeight, theme::kActionRowHeight};
}

void IconButton::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = rect();
    QColor fill = theme::color(theme::kBgHover);
    fill.setAlphaF(static_cast<float>(m_hover->value()));

    if (isDown()) {
        fill = theme::color(theme::kBgActive);
    }

    // A disabled button does not react to the pointer.
    if (!isEnabled()) {
        fill = Qt::transparent;
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);
    const QColor iconColor = m_tint ? theme::color(*m_tint) : mix(theme::color(theme::kTextMuted), theme::color(theme::kText), m_hover->value());
    const QColor color = isEnabled() ? iconColor : theme::color(theme::kBorder);

    if (m_glyph.isEmpty()) {
        paintIcon(painter, area, m_icon, theme::kIconSize, color);
        return;
    }

    painter.setPen(color);
    painter.setFont(m_glyphIsSymbol ? theme::symbolFont(kGlyphPx) : theme::uiFont(kGlyphLetterPx, QFont::DemiBold));
    painter.drawText(area, Qt::AlignCenter, m_glyph);
}

// QAbstractButton only clicks on the left button; a middle click is tracked
// here and reported separately (middleClicked).
void IconButton::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::MiddleButton) {
        m_middlePressed = true;
        event->accept();
        return;
    }

    QAbstractButton::mousePressEvent(event);
}

void IconButton::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::MiddleButton) {
        const bool clicked = m_middlePressed && rect().contains(event->position().toPoint());
        m_middlePressed = false;
        event->accept();

        if (clicked) {
            Q_EMIT middleClicked();
        }

        return;
    }

    QAbstractButton::mouseReleaseEvent(event);
}

TextButton::TextButton(const QString& text, Kind kind, QWidget* parent)
    : QAbstractButton(parent)
    , m_kind(kind)
    , m_hover(new HoverFader(this))
{
    setText(text);
    setCursor(Qt::PointingHandCursor);
    setFont(theme::uiFont(theme::kUiTextPx, kind == Kind::Flat ? QFont::Normal : QFont::Medium));
    setAttribute(Qt::WA_Hover);

    // Dialog buttons take keyboard focus (Tab between them); the flat
    // sidebar button never steals it from the terminal.
    setFocusPolicy(kind == Kind::Flat ? Qt::NoFocus : Qt::StrongFocus);
}

TextButton::~TextButton() = default;

QSize TextButton::sizeHint() const
{
    const QFontMetrics metrics(font());
    int width = metrics.horizontalAdvance(text()) + (2 * kButtonPadding);

    if (m_icon) {
        width += theme::kIconSize + kIconTextGap;
    }

    return {width, kButtonHeight};
}

void TextButton::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(isEnabled() ? 1.0 : kDisabledOpacity);
    const QRectF area = rect();
    const qreal hover = isEnabled() ? m_hover->value() : 0.0;
    QColor fill;
    QColor textColor = theme::color(theme::kText);

    switch (m_kind) {
    case Kind::Flat:
        fill = theme::color(theme::kBgHover);
        fill.setAlphaF(static_cast<float>(hover));
        break;
    case Kind::Normal:
        fill = mix(theme::color(theme::kBgActive), theme::color(theme::kBorder), hover);
        break;
    case Kind::Destructive:
        fill = mix(theme::color(theme::kDanger), Qt::white, hover * kHoverLighten);
        textColor = theme::color(theme::kOnAccent);
        break;
    case Kind::Primary:
        fill = mix(theme::color(theme::kAccent), Qt::white, hover * kHoverLighten);
        textColor = theme::color(theme::kOnAccent);
        break;
    }

    if (isDown()) {
        fill = mix(fill, Qt::black, kPressedDarken);
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(area, theme::kRadiusButton, theme::kRadiusButton);

    if (hasFocus()) {
        paintFocusRing(painter, area);
    }

    // Content: optional icon + label, centered or left aligned.
    const QFontMetrics metrics(font());
    const int iconWidth = m_icon ? theme::kIconSize + kIconTextGap : 0;
    const int contentWidth = iconWidth + metrics.horizontalAdvance(text());
    qreal x = (m_alignment & Qt::AlignLeft) != 0 ? 10.0 : (area.width() - contentWidth) / 2.0;

    if (m_icon) {
        const QRectF iconRect(x, 0, theme::kIconSize, area.height());
        paintIcon(painter, iconRect, *m_icon, theme::kIconSize, m_kind == Kind::Flat ? mix(theme::color(theme::kTextMuted), textColor, hover) : textColor);
        x += iconWidth;
    }

    painter.setPen(textColor);
    painter.setFont(font());
    painter.drawText(QRectF(x, 0, area.width() - x, area.height()), Qt::AlignVCenter | Qt::AlignLeft, text());
}

CheckBox::CheckBox(const QString& text, QWidget* parent)
    : QAbstractButton(parent)
    , m_hover(new HoverFader(this))
{
    setText(text);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFont(theme::uiFont(theme::kUiTextPx));
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::StrongFocus);
}

CheckBox::~CheckBox() = default;

QSize CheckBox::sizeHint() const
{
    const QFontMetrics metrics(font());
    return {kCheckBoxSize + kIconTextGap + metrics.horizontalAdvance(text()) + 2, kCheckBoxHeight};
}

void CheckBox::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(isEnabled() ? 1.0 : kDisabledOpacity);
    const qreal hover = isEnabled() ? m_hover->value() : 0.0;
    const QRectF box(0.5, ((height() - kCheckBoxSize) / 2.0) + 0.5, kCheckBoxSize - 1, kCheckBoxSize - 1);
    const QColor accent = theme::color(theme::kAccent);
    const QColor border = hasFocus() ? accent : mix(theme::color(theme::kBorder), theme::color(theme::kTextMuted), 0.35 + (hover * 0.4));
    painter.setPen(QPen(isChecked() ? accent : border, 1));
    painter.setBrush(isChecked() ? accent : theme::color(theme::kBgCard));
    painter.drawRoundedRect(box, 4, 4);

    if (isChecked()) {
        paintIcon(painter, box.adjusted(-0.5, -0.5, 0.5, 0.5), Icon::Check, kCheckBoxSize - 4, theme::color(theme::kOnAccent));
    }

    painter.setPen(theme::color(theme::kText));
    painter.setFont(font());
    const int x = kCheckBoxSize + kIconTextGap;
    painter.drawText(QRect(x, 0, width() - x, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
}

namespace {

// ColorPicker: swatch diameter, the space between swatches, and the room
// around each for the chosen-ring.
constexpr int kSwatchDiameter = 18;
constexpr int kSwatchGap = 8;
constexpr int kSwatchRing = 4;

constexpr int kSwatchCount = static_cast<int>(protocol::kTabColors.size()) + 1;

// "Automatic", then the colors capitalized ("Blue").
QString swatchName(int index)
{
    if (index == 0) {
        return QStringLiteral("Automatic");
    }

    QString name = protocol::kTabColors.at(static_cast<std::size_t>(index - 1));
    name[0] = name[0].toUpper();
    return name;
}

} // namespace

ColorPicker::ColorPicker(QWidget* parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

ColorPicker::~ColorPicker() = default;

void ColorPicker::setColor(const QString& color)
{
    const QString value = protocol::isTabColor(color) ? color : QString();

    if (value != m_color) {
        m_color = value;
        update();
    }
}

QRect ColorPicker::swatchRect(int index) const
{
    const int step = kSwatchDiameter + kSwatchGap;
    return {kSwatchRing + (index * step), (height() - kSwatchDiameter) / 2, kSwatchDiameter, kSwatchDiameter};
}

QSize ColorPicker::sizeHint() const
{
    const int width = (kSwatchCount * kSwatchDiameter) + ((kSwatchCount - 1) * kSwatchGap) + (2 * kSwatchRing);
    return {width, kSwatchDiameter + (2 * kSwatchRing)};
}

int ColorPicker::indexAt(QPoint position) const
{
    for (int index = 0; index < kSwatchCount; ++index) {
        // The gaps count for the swatch before them, so the row has no dead spots.
        if (swatchRect(index).adjusted(-kSwatchGap / 2, -kSwatchRing, kSwatchGap / 2, kSwatchRing).contains(position)) {
            return index;
        }
    }

    return -1;
}

int ColorPicker::currentIndex() const
{
    const auto* const found = std::ranges::find_if(protocol::kTabColors, [this](QLatin1StringView entry) {
        return m_color == entry;
    });

    return found == protocol::kTabColors.end() ? 0 : static_cast<int>(found - protocol::kTabColors.begin()) + 1;
}

void ColorPicker::pick(int index)
{
    if (index < 0 || index >= kSwatchCount) {
        return;
    }

    const QString color = index == 0 ? QString() : QString(protocol::kTabColors.at(static_cast<std::size_t>(index - 1)));

    if (color != m_color) {
        m_color = color;
        update();
        Q_EMIT colorPicked(m_color);
    }
}

void ColorPicker::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setOpacity(isEnabled() ? 1.0 : kDisabledOpacity);
    const int current = currentIndex();

    for (int index = 0; index < kSwatchCount; ++index) {
        const QRectF swatch = QRectF(swatchRect(index)).adjusted(0.5, 0.5, -0.5, -0.5);

        // Automatic: an empty ring crossed by a slash.
        if (index == 0) {
            const QColor muted = theme::color(theme::kTextMuted);
            painter.setPen(QPen(muted, 1.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(swatch.adjusted(1, 1, -1, -1));
            const qreal inset = swatch.width() * 0.25;
            painter.drawLine(QPointF(swatch.left() + inset, swatch.bottom() - inset), QPointF(swatch.right() - inset, swatch.top() + inset));
        } else {
            QColor fill = theme::tabColor(protocol::kTabColors.at(static_cast<std::size_t>(index - 1)));

            if (index == m_hovered && index != current) {
                fill = fill.lighter(112);
            }

            painter.setPen(Qt::NoPen);
            painter.setBrush(fill);
            painter.drawEllipse(swatch);
        }

        // The chosen one is ringed; with the keyboard focus the ring is the accent.
        if (index == current) {
            painter.setPen(QPen(theme::color(hasFocus() ? theme::kAccent : theme::kText), 1.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(swatch.adjusted(-3, -3, 3, 3));
        }
    }
}

void ColorPicker::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        pick(indexAt(event->position().toPoint()));
    }

    QWidget::mousePressEvent(event);
}

void ColorPicker::mouseMoveEvent(QMouseEvent* event)
{
    const int hovered = indexAt(event->position().toPoint());

    if (hovered != m_hovered) {
        m_hovered = hovered;
        update();
    }

    QWidget::mouseMoveEvent(event);
}

void ColorPicker::leaveEvent(QEvent* event)
{
    m_hovered = -1;
    update();
    QWidget::leaveEvent(event);
}

void ColorPicker::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Left) {
        pick(currentIndex() - 1);
    } else if (event->key() == Qt::Key_Right) {
        pick(currentIndex() + 1);
    } else {
        QWidget::keyPressEvent(event);
    }
}

bool ColorPicker::event(QEvent* event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto* help = dynamic_cast<QHelpEvent*>(event);
        const int index = help == nullptr ? -1 : indexAt(help->pos());

        if (index >= 0) {
            QToolTip::showText(help->globalPos(), swatchName(index), this, swatchRect(index));
        } else {
            QToolTip::hideText();
            event->ignore();
        }

        return true;
    }

    return QWidget::event(event);
}

} // namespace matute::client
