// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/icons.h"

#include <QAbstractButton>
#include <QColor>

#include <optional>

class QPainter;
class QVariantAnimation;

// Custom-painted building blocks shared by the sidebar, menus and dialogs.
// They use only theme tokens and never the system style.
namespace matute::client {

// A 0..1 value that eases toward 1 while hovered and back to 0 after
// (theme::kHoverMs, ease-out) and repaints its widget on every step.
class HoverFader : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(HoverFader)

public:
    explicit HoverFader(QWidget* widget);
    ~HoverFader() override;

    void setHovered(bool hovered);
    [[nodiscard]] qreal value() const { return m_value; }

private:
    QWidget* m_widget;
    QVariantAnimation* m_animation;
    qreal m_value = 0;
};

// Blends two colors: t = 0 gives a, 1 gives b.
QColor mix(QColor a, QColor b, qreal t);

// A soft shadow around a rounded rectangle (cards and menus only).
void paintShadow(QPainter& painter, const QRectF& rect, qreal radius);

// A card: shadow, bg.card fill, 1px border, 10px corners.
void paintCard(QPainter& painter, const QRectF& rect);

// A square button showing one line icon; faint fill on hover. The tooltip
// names the action and its shortcut.
class IconButton : public QAbstractButton {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(IconButton)

public:
    IconButton(Icon icon, QWidget* parent = nullptr);
    ~IconButton() override;

    // Tooltip text: "Split Right  Ctrl+Shift+D".
    void setAction(const QString& name, const QString& shortcut = {});

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    Icon m_icon;
    HoverFader* m_hover;
};

// A button with a label and an optional leading icon.
class TextButton : public QAbstractButton {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TextButton)

public:
    enum class Kind {
        // Transparent until hovered (sidebar "New Tab").
        Flat,
        // bg.active fill (dialog buttons such as Cancel).
        Normal,
        // Danger fill (Close Tab, Kill All).
        Destructive,
        // Accent fill (the one constructive action of a card, e.g. Reconnect).
        Primary,
    };

    TextButton(const QString& text, Kind kind, QWidget* parent = nullptr);
    ~TextButton() override;

    void setIcon(Icon icon) { m_icon = icon; update(); }

    // Label alignment (centered by default; the sidebar button is left aligned).
    void setTextAlignment(Qt::Alignment alignment) { m_alignment = alignment; update(); }

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    Kind m_kind;
    std::optional<Icon> m_icon;
    Qt::Alignment m_alignment = Qt::AlignCenter;
    HoverFader* m_hover;
};

} // namespace matute::client
