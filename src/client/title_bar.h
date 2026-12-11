// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QPoint>
#include <QWidget>

class QAbstractButton;

namespace matute::client {

class AppHeader;
class WindowButton;

// The title bar across the top of the frameless window: the main menu button
// (AppHeader) on the left, the focused pane's title centered, and minimize,
// maximize/restore and close on the right. Dragging its empty part moves the
// window (QWindow::startSystemMove); double-clicking toggles maximize.
// MainWindow hides it while fullscreen or with interface.titlebar = false.
class TitleBar : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TitleBar)

public:
    // window: the top-level it controls (and follows: maximized state,
    // activation).
    explicit TitleBar(QWidget* window);
    ~TitleBar() override;

    [[nodiscard]] AppHeader* menuButton() const { return m_header; }

    // The centered title; empty shows nothing.
    void setTitle(const QString& title);
    [[nodiscard]] QString title() const { return m_title; }

    [[nodiscard]] QAbstractButton& minimizeButton() const;
    [[nodiscard]] QAbstractButton& maximizeButton() const;
    [[nodiscard]] QAbstractButton& closeButton() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // The maximize button's icon and tooltip for the window's state.
    void updateMaximizeButton();

    QWidget* m_window;
    AppHeader* m_header;
    WindowButton* m_minimize;
    WindowButton* m_maximize;
    WindowButton* m_close;
    QString m_title;

    // A press on the empty part that may become a drag (window move).
    bool m_pressed = false;
    QPoint m_pressPosition;
};

} // namespace matute::client
