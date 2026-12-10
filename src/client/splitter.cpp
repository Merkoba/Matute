// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/splitter.h"

#include "client/theme.h"

#include <QMouseEvent>
#include <QPainter>

#include <cmath>

namespace matute::client {

namespace {

class DividerHandle : public QSplitterHandle {
public:
    DividerHandle(Qt::Orientation orientation, Splitter* splitter)
        : QSplitterHandle(orientation, splitter)
        , m_splitter(splitter)
    {
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::color(theme::kBgTerminal));

        // One device-pixel-aligned line, at least one device pixel thick.
        const qreal dpr = devicePixelRatioF();
        const qreal thickness = std::max(1.0, std::round(theme::kDividerWidth * dpr)) / dpr;
        const bool horizontal = orientation() == Qt::Horizontal;
        const qreal extent = horizontal ? width() : height();
        qreal offset = 0;

        if (m_splitter->linePlacement() == Splitter::LinePlacement::Center) {
            offset = std::floor(((extent - thickness) / 2) * dpr) / dpr;
        }

        const QRectF line = horizontal ? QRectF(offset, 0, thickness, height()) : QRectF(0, offset, width(), thickness);
        painter.fillRect(line, theme::color(theme::kBorder));
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QSplitterHandle::mouseReleaseEvent(event);

        if (event->button() == Qt::LeftButton) {
            Q_EMIT m_splitter->dragFinished();
        }
    }

private:
    Splitter* m_splitter;
};

} // namespace

Splitter::Splitter(Qt::Orientation orientation, LinePlacement placement, QWidget* parent)
    : QSplitter(orientation, parent)
    , m_placement(placement)
{
    setHandleWidth(theme::kDividerGrab);
    setChildrenCollapsible(false);
    setOpaqueResize(true);
}

Splitter::~Splitter() = default;

QSplitterHandle* Splitter::createHandle()
{
    return new DividerHandle(orientation(), this);
}

} // namespace matute::client
