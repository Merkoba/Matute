// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/window_frame.h"

#include "client/theme.h"

#include <QEvent>
#include <QMouseEvent>
#include <QWidget>
#include <QWindow>

namespace matute::client {

namespace {

// Where a grip starts along one axis: at 0 on the start edge, at the far
// end on the end edge, after the corner otherwise (edge strips).
int gripStart(bool startEdge, bool endEdge, int extent, int margin)
{
    if (startEdge) {
        return 0;
    }

    return endEdge ? extent - margin : margin;
}

} // namespace

// One invisible strip or corner; a press starts a compositor resize.
class ResizeGrip : public QWidget {
public:
    ResizeGrip(Qt::Edges edges, QWidget* parent)
        : QWidget(parent)
        , m_edges(edges)
    {
        setCursor(cursorFor(edges));
        setAttribute(Qt::WA_NoSystemBackground);
    }

    [[nodiscard]] Qt::Edges edges() const { return m_edges; }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        QWindow* handle = window()->windowHandle();

        if (event->button() == Qt::LeftButton && handle != nullptr) {
            handle->startSystemResize(m_edges);
        }
    }

private:
    static Qt::CursorShape cursorFor(Qt::Edges edges)
    {
        const bool horizontal = edges.testAnyFlags(Qt::LeftEdge | Qt::RightEdge);
        const bool vertical = edges.testAnyFlags(Qt::TopEdge | Qt::BottomEdge);

        if (horizontal && vertical) {
            const bool mainDiagonal = edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge);
            return mainDiagonal ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor;
        }

        return horizontal ? Qt::SizeHorCursor : Qt::SizeVerCursor;
    }

    Qt::Edges m_edges;
};

WindowFrame::WindowFrame(QWidget* window)
    : QObject(window)
    , m_window(window)
{
    const std::array<Qt::Edges, 8> edges = {
        Qt::TopEdge,
        Qt::BottomEdge,
        Qt::LeftEdge,
        Qt::RightEdge,
        Qt::TopEdge | Qt::LeftEdge,
        Qt::TopEdge | Qt::RightEdge,
        Qt::BottomEdge | Qt::LeftEdge,
        Qt::BottomEdge | Qt::RightEdge,
    };

    for (std::size_t i = 0; i < edges.size(); ++i) {
        m_grips.at(i) = new ResizeGrip(edges.at(i), window);
    }

    window->installEventFilter(this);
    layoutGrips();
}

WindowFrame::~WindowFrame() = default;

void WindowFrame::raiseGrips()
{
    for (ResizeGrip* grip : m_grips) {
        grip->raise();
    }
}

bool WindowFrame::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_window && (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange)) {
        layoutGrips();
    }

    return QObject::eventFilter(watched, event);
}

void WindowFrame::layoutGrips()
{
    const int margin = theme::kResizeMargin;
    const int width = m_window->width();
    const int height = m_window->height();
    const bool resizable = (m_window->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)) == 0;

    for (ResizeGrip* grip : m_grips) {
        const Qt::Edges edges = grip->edges();
        const int x = gripStart(edges.testFlag(Qt::LeftEdge), edges.testFlag(Qt::RightEdge), width, margin);
        const int y = gripStart(edges.testFlag(Qt::TopEdge), edges.testFlag(Qt::BottomEdge), height, margin);
        const int w = edges.testAnyFlags(Qt::LeftEdge | Qt::RightEdge) ? margin : width - (2 * margin);
        const int h = edges.testAnyFlags(Qt::TopEdge | Qt::BottomEdge) ? margin : height - (2 * margin);
        grip->setGeometry(x, y, w, h);
        grip->setVisible(resizable);
    }

    raiseGrips();
}

} // namespace matute::client
