// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/icons.h"
#include "client/theme.h"

#include <QAbstractButton>
#include <QColor>

#include <optional>

class QLabel;
class QPainter;
class QVariantAnimation;

// Custom-painted building blocks shared by the sidebar, menus and dialogs.
// They use only theme tokens and never the system style.
namespace matute::client {

// A 0..1 value that eases toward 1 while hovered and back to 0 after
// (theme::kHoverMs, ease-out) and repaints its widget on every step.
// By default it follows the mouse entering and leaving the widget by
// itself; with followMouse false only setHovered moves it (a fade for
// something else, such as a menu being open).
class HoverFader : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(HoverFader)

public:
    explicit HoverFader(QWidget* widget, bool followMouse = true);
    ~HoverFader() override;

    void setHovered(bool hovered);
    [[nodiscard]] qreal value() const { return m_value; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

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

// A plain-text label in the UI font, its text in a theme color on a
// transparent background.
QLabel* makeLabel(const QString& text, QRgb color, int pixelSize = theme::kUiTextPx, QFont::Weight weight = QFont::Normal);

// A font with its ligatures off, for text that must read as typed (the
// bundled fonts draw "=>" as one arrow).
QFont withoutLigatures(QFont font);

// Sets a label's text color (transparent background), as makeLabel does.
void setLabelColor(QLabel& label, QRgb color);

// A widget filled with the sidebar color, with a 1px border line on one
// side: `edge` is the QSS property ("border-top" for the editor windows'
// bottom bars, "border-right" for their side panels).
QWidget* makeSidebarPanel(const QString& edge);

// A square button showing one line icon; faint fill on hover. The tooltip
// names the action and its shortcut.
class IconButton : public QAbstractButton {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(IconButton)

public:
    IconButton(Icon icon, QWidget* parent = nullptr);
    ~IconButton() override;

    // Tooltip text: "Split Right  Ctrl+Shift+D", plus an optional muted
    // second line (`hint`, e.g. what a middle click does).
    void setAction(const QString& name, const QString& shortcut = {}, const QString& hint = {});

    // Draws the icon in this color instead of the text colors (nullopt: back
    // to those). A disabled button stays dimmed.
    void setTint(std::optional<theme::Token> tint);

    // Shows a character instead of the line icon: a Symbols Nerd Font glyph
    // (symbol) or a letter in the UI font (the user's own buttons).
    void setGlyph(const QString& text, bool symbol);
    [[nodiscard]] const QString& glyph() const { return m_glyph; }

    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    // A middle-button press and release, both on the button.
    void middleClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    Icon m_icon;
    HoverFader* m_hover;
    std::optional<theme::Token> m_tint;

    // Drawn in place of m_icon when not empty.
    QString m_glyph;
    bool m_glyphIsSymbol = false;

    bool m_middlePressed = false;
};

// Shows the tooltips of the widgets it watches centered just above them
// instead of at the cursor. For controls at the bottom of the window: there a
// tooltip placed under the cursor runs past the window's edge, and the
// Wayland compositor moves it somewhere far from the control. Same look as
// QToolTip; it hides when the pointer leaves or presses.
class TipAbove : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TipAbove)

public:
    // parent: owns the tip (and is its transient parent).
    explicit TipAbove(QWidget* parent);
    ~TipAbove() override;

    void watch(QWidget* widget);

    // The tip label (tests and screenshots); hidden unless showing.
    [[nodiscard]] QLabel& label() const { return *m_label; }

    // Shows widget's tooltip above it now (what a hover does after Qt's delay).
    void showFor(QWidget* widget);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QLabel* m_label;
};

// Keeps every tooltip window (QToolTip's and TipAbove's) off the pointer.
// On Wayland a tooltip is an xdg_popup, and Qt's "global" positions are
// relative to the window, so QToolTip's screen-edge check doesn't catch a tip
// that runs past the bottom of the work area; the compositor then slides it
// up over the cursor. The pointer enters the tip, the window under it gets a
// Leave, and QToolTip hides the tip right away. Installed on the application,
// this makes tooltip windows transparent for input (so the pointer can never
// leave into one), keeps a tip below the cursor clear of the cursor image,
// and flips one that would run past its window's bottom to above the cursor.
class TipGuard : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TipGuard)

public:
    explicit TipGuard(QObject* parent = nullptr);
    ~TipGuard() override;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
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

private:
    Kind m_kind;
    std::optional<Icon> m_icon;
    Qt::Alignment m_alignment = Qt::AlignCenter;
    HoverFader* m_hover;
};

// A check box with a label: a small box, accent-filled with a check mark
// while checked. Space or a click toggles it.
class CheckBox : public QAbstractButton {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(CheckBox)

public:
    explicit CheckBox(const QString& text, QWidget* parent = nullptr);
    ~CheckBox() override;

    [[nodiscard]] QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    HoverFader* m_hover;
};

// A row of round swatches to pick a tab color: "Automatic" (an empty ring
// with a slash) and then protocol::kTabColors. The chosen one is ringed. A
// click or Left/Right picks one; each swatch's tooltip names it.
class ColorPicker : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ColorPicker)

public:
    explicit ColorPicker(QWidget* parent = nullptr);
    ~ColorPicker() override;

    // One of protocol::kTabColors, or empty for automatic (anything else
    // shows as automatic). Doesn't emit colorPicked.
    void setColor(const QString& color);
    [[nodiscard]] const QString& color() const { return m_color; }

    // Where swatch `index` is drawn: 0 is Automatic, then the colors in
    // order (tests).
    [[nodiscard]] QRect swatchRect(int index) const;

    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    // The user picked a color (empty: automatic).
    void colorPicked(const QString& color);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;

private:
    [[nodiscard]] int indexAt(QPoint position) const;
    [[nodiscard]] int currentIndex() const;
    void pick(int index);

    QString m_color;
    int m_hovered = -1;
};

} // namespace matute::client
