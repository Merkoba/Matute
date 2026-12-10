// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QObject>

#include <array>

class QWidget;

namespace matute::client {

class ResizeGrip;

// Resizing for a frameless window: eight invisible grips (four edges, four
// corners, theme::kResizeMargin thick) laid over the window's edges that hand
// the drag to the compositor with QWindow::startSystemResize. Hidden while
// the window is maximized or fullscreen.
class WindowFrame : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(WindowFrame)

public:
    explicit WindowFrame(QWidget* window);
    ~WindowFrame() override;

    // Puts the grips back on top (after the window adds widgets over them).
    void raiseGrips();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void layoutGrips();

    QWidget* m_window;
    std::array<ResizeGrip*, 8> m_grips{};
};

} // namespace matute::client
