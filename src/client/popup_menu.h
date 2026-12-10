// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QElapsedTimer>
#include <QRect>
#include <QWidget>

#include <functional>
#include <vector>

class QVariantAnimation;

namespace matute::client {

// The {} initializers are not redundant for GCC: they keep
// -Wmissing-field-initializers quiet when a designated initializer omits them.
// NOLINTBEGIN(readability-redundant-member-init)
struct MenuItem {
    QString label{};

    // Shown right-aligned in muted text ("Ctrl+Shift+T").
    QString shortcut{};

    std::function<void()> run{};
    bool enabled = true;

    // Red label (Quit and Kill All Sessions…).
    bool destructive = false;

    // A thin line instead of an item; the other fields are ignored.
    bool separator = false;

    static MenuItem line() { return MenuItem{.separator = true}; }
};

// NOLINTEND(readability-redundant-member-init)

// A custom-painted dropdown (Qt::Popup): a card with items, shortcuts
// right-aligned, hover and keyboard navigation (arrows, Enter, Escape). It
// fades in and slides down 4px. Choosing an item closes the menu, then runs
// the item's action on the next event-loop turn.
class PopupMenu : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(PopupMenu)

public:
    explicit PopupMenu(QWidget* parent);
    ~PopupMenu() override;

    void setItems(std::vector<MenuItem> items);

    // Opens with the card's top-left corner at a global position (moved to
    // stay on screen). animate = false shows it fully at once (screenshots).
    void popup(QPoint globalTopLeft, bool animate = true);

    // A press inside this global rectangle soon after opening (within the
    // double-click interval) closes the menu and emits doubleClickedThrough:
    // the sidebar header opens the menu on click and maximizes on double-click.
    void setDoubleClickZone(const QRect& globalRect) { m_doubleClickZone = globalRect; }

    // Highlights an item, as if reached with the arrow keys (Enter runs it).
    // Call after popup(), which clears the highlight. Separators and
    // disabled items are ignored.
    void setCurrentItem(int index);

    // The card's size (the widget adds a margin for the shadow).
    [[nodiscard]] QSize cardSize() const;

Q_SIGNALS:
    void closed();
    void doubleClickedThrough();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    // Item geometry in widget coordinates.
    [[nodiscard]] QRectF itemRect(std::size_t index) const;
    [[nodiscard]] int itemAt(QPointF position) const;
    [[nodiscard]] QRectF cardRect() const;

    void moveSelection(int step);
    void activate(std::size_t index);

    std::vector<MenuItem> m_items;
    int m_hovered = -1;
    QVariantAnimation* m_animation;
    qreal m_progress = 1;
    QRect m_doubleClickZone;
    QElapsedTimer m_opened;
};

} // namespace matute::client
