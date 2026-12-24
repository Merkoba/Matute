// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QRect>
#include <QWidget>

#include <functional>
#include <vector>

class QPainter;
class QTimer;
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

    // Runs when the item becomes the highlighted one (mouse or keys), for
    // previews. PopupMenu::highlightCleared tells when no such item is.
    std::function<void()> highlight{};

    // A submenu: the item opens this card beside the menu instead of
    // running (one level; a submenu's own submenus are ignored). Shown with
    // a chevron where the shortcut goes.
    std::vector<MenuItem> submenu{};

    bool enabled = true;

    // A color dot before the label (a tab color); none when invalid.
    QColor swatch{};

    // A check mark where the shortcut goes: the current choice of a list.
    bool checked = false;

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
//
// An item with a submenu opens a second card to the right of the first, in
// the same popup window (the widget is sized for the largest one up front,
// so nothing depends on nested or resized Wayland popups). Hovering the item
// opens it (switching from one open submenu to another waits a moment, so
// the pointer can cross other items on its way into the card), and it closes
// a moment after the pointer leaves the item without entering the card;
// Right or Enter moves into it, Left back out.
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
    // disabled items are ignored. With subIndex, the item's submenu opens
    // and that item of it is the highlighted one.
    void setCurrentItem(int index, int subIndex = -1);

    // The main card's size (the widget adds a margin for the shadow, and
    // room for the submenus).
    [[nodiscard]] QSize cardSize() const { return m_cardSize; }

    // Where the main card's top-left corner is on screen. The window is
    // taller than the card when a submenu is, and gets moved to fit the
    // screen; the card keeps the position popup() was given as long as the
    // card itself fits.
    [[nodiscard]] QPoint cardPosition() const { return mapToGlobal(cardRect().topLeft().toPoint()); }

    // The item whose submenu is showing, or -1.
    [[nodiscard]] int openSubmenu() const { return m_openSub; }

    // The menu closed (or is closing) because an item was chosen; its action
    // runs on the next event-loop turn. False again at the next popup(). For
    // closed() handlers that undo something unless a choice follows (the
    // color theme preview).
    [[nodiscard]] bool itemChosen() const { return m_itemChosen; }

Q_SIGNALS:
    void closed();

    // The highlight left the items with a highlight callback: it is on
    // another item now, or on none (the pointer left the menu).
    void highlightCleared();
    void doubleClickedThrough();

protected:
    void moveEvent(QMoveEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    using Items = std::vector<MenuItem>;

    // Geometry in widget coordinates: the main card, the open submenu's
    // card, and the rows of a card.
    [[nodiscard]] QRectF cardRect() const;
    [[nodiscard]] QRectF subCardRect() const;

    // How far down inside the window the main card sits, making up for the
    // window having been moved up to fit the screen.
    [[nodiscard]] int cardDrop() const;

    // Wayland: tells the compositor where on the parent window the popup
    // hangs, so that a menu at `position` (global) gets an anchor inside it.
    void anchorInParent(QPoint position);
    [[nodiscard]] static QSize sizeOf(const Items& items);
    [[nodiscard]] static QRectF rowRect(const QRectF& card, const Items& items, std::size_t index);
    [[nodiscard]] static int rowAt(const QRectF& card, const Items& items, QPointF position);

    // The open submenu's items (empty when none is open).
    [[nodiscard]] const Items& subItems() const;
    [[nodiscard]] bool hasSubmenu(int index) const;

    void paintItems(QPainter& painter, const QRectF& card, const Items& items, int highlighted) const;

    // The pointer is at position: highlights what is under it and opens,
    // switches or (after a moment) closes the submenu.
    void pointerAt(QPointF position);

    // Moves the highlight by keyboard, inside the submenu while it has it.
    void moveSelection(int step);

    // Changes the highlighted item (-1: none; sub is a row of the open
    // submenu), repaints and runs its highlight callback or emits
    // highlightCleared.
    void setHighlight(int index, int sub);

    // Shows the submenu of the highlighted item, or none if it has none.
    void syncSubmenu();

    // Starts the delay that closes the open submenu, unless it is already
    // running: the pointer is off the rows, or left the menu.
    void closeSubmenuSoon();

    // Opens the highlighted item's submenu and moves into it (keyboard).
    void enterSubmenu();

    void activate(const MenuItem& item);

    Items m_items;

    // The highlighted row of the main card; while a submenu row has the
    // highlight (m_subHovered), its parent row.
    int m_hovered = -1;
    int m_subHovered = -1;
    int m_openSub = -1;

    // The main card's size, and the room reserved to its right for the
    // largest submenu (empty without submenus).
    QSize m_cardSize;
    QSize m_subSpace;

    // The window's y as popup() asked for it, before anything moved it to
    // fit the screen.
    int m_wantedY = 0;

    // Delays switching or closing the open submenu while the pointer is on
    // other rows or off the rows (it may be on its way into the submenu).
    QTimer* m_subTimer;

    bool m_itemChosen = false;
    QVariantAnimation* m_animation;
    qreal m_progress = 1;
    QRect m_doubleClickZone;
    QElapsedTimer m_opened;
};

} // namespace matute::client
