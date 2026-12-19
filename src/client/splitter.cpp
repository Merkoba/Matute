// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/splitter.h"

#include "client/theme.h"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>

#include <cmath>
#include <utility>

namespace matute::client {

namespace {

// The invisible, wider grab area of one handle; mouse events are forwarded
// to the handle (mapped into its coordinates), which does the dragging.
class GrabStrip : public QWidget {
public:
    GrabStrip(QSplitterHandle* handle, QWidget* parent)
        : QWidget(parent)
        , m_handle(handle)
    {
        setAttribute(Qt::WA_NoSystemBackground);
        setCursor(handle->orientation() == Qt::Horizontal ? Qt::SplitHCursor : Qt::SplitVCursor);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override { forwardMouseEvent(*m_handle, *event); }
    void mouseMoveEvent(QMouseEvent* event) override { forwardMouseEvent(*m_handle, *event); }
    void mouseReleaseEvent(QMouseEvent* event) override { forwardMouseEvent(*m_handle, *event); }
    void mouseDoubleClickEvent(QMouseEvent* event) override { forwardMouseEvent(*m_handle, *event); }

private:
    QSplitterHandle* m_handle;
};

class DividerHandle : public QSplitterHandle {
public:
    DividerHandle(Qt::Orientation orientation, Splitter* splitter)
        : QSplitterHandle(orientation, splitter)
        , m_splitter(splitter)
        , m_strip(new GrabStrip(this, splitter))
    {
        m_strip->hide();
    }

    // The strip is a Qt child of the splitter (it must reach past the 1px
    // handle); it goes with its handle, unless the splitter deleted it first.
    ~DividerHandle() override { delete m_strip.data(); } // NOLINT(cppcoreguidelines-owning-memory): a parented Qt object

    DividerHandle(const DividerHandle&) = delete;
    DividerHandle& operator=(const DividerHandle&) = delete;
    DividerHandle(DividerHandle&&) = delete;
    DividerHandle& operator=(DividerHandle&&) = delete;

    // Centers the strip on the line and keeps it above the panes. The 0px
    // divider under pane headers has no line: its strip lies along the top
    // edge of the headers below it, most of it on them, so the last text row
    // of the pane above stays clickable.
    void placeStrip()
    {
        // Qt keeps an invisible 4px grab area around a handle of 1px or less,
        // over the pane above and the header below. At 0px the strip is the
        // handle, so the area lets clicks through to them.
        setAttribute(Qt::WA_TransparentForMouseEvents, !visibleLine());

        // The splitter may have deleted the strip already (see the destructor).
        GrabStrip* strip = m_strip.data();

        if (strip == nullptr) {
            return;
        }

        if (!visibleLine()) {
            strip->setGeometry(geometry().adjusted(0, -theme::kHeaderDividerGrabAbove, 0, theme::kHeaderDividerGrabBelow));
            strip->setVisible(isVisible());
            strip->raise();
            return;
        }

        const int grab = m_splitter->kind() == Splitter::Kind::Panes ? theme::kPaneDividerGrab : theme::kDividerGrab;
        const int grow = (grab - width()) / 2;
        const int growVertical = (grab - height()) / 2;
        const QRect area = orientation() == Qt::Horizontal ? geometry().adjusted(-grow, 0, grow, 0) : geometry().adjusted(0, -growVertical, 0, growVertical);
        strip->setGeometry(area);
        strip->setVisible(isVisible());
        strip->raise();
    }

protected:
    // Plain: one line filling the handle. Panes: a line along each long
    // edge, the gap left unpainted so the background shows through (nothing
    // at all when the handle is the 0px one under a pane header).
    void paintEvent(QPaintEvent* /*event*/) override
    {
        if (!visibleLine()) {
            return;
        }

        QPainter painter(this);
        const QColor color = theme::color(theme::kBorder);

        if (m_splitter->kind() == Splitter::Kind::Plain) {
            painter.fillRect(rect(), color);
            return;
        }

        // The gap gets the panes' own background, as translucent as theirs
        // over an animated background, so it doesn't show the animation
        // brighter than the terminals around it.
        QColor gap = theme::color(theme::settings().background);
        gap.setAlphaF(static_cast<float>(theme::terminalBackgroundAlpha()));
        painter.fillRect(rect(), gap);

        if (orientation() == Qt::Horizontal) {
            painter.fillRect(QRect(0, 0, 1, height()), color);
            painter.fillRect(QRect(width() - 1, 0, 1, height()), color);
        } else {
            painter.fillRect(QRect(0, 0, width(), 1), color);
            painter.fillRect(QRect(0, height() - 1, width(), 1), color);
        }
    }

    // A right press asks for the divider menu; QSplitterHandle only knows
    // the left button.
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::RightButton) {
            Q_EMIT m_splitter->handleMenuRequested(m_splitter->indexOf(this), event->globalPosition().toPoint());
            return;
        }

        QSplitterHandle::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QSplitterHandle::mouseReleaseEvent(event);

        if (event->button() == Qt::LeftButton) {
            Q_EMIT m_splitter->dragFinished();
        }
    }

    // QWidget's default would treat the second click as another press.
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) {
            Q_EMIT m_splitter->handleDoubleClicked(m_splitter->indexOf(this));
        }
    }

    void moveEvent(QMoveEvent* event) override
    {
        QSplitterHandle::moveEvent(event);
        placeStrip();
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QSplitterHandle::resizeEvent(event);
        placeStrip();
    }

    void showEvent(QShowEvent* event) override
    {
        QSplitterHandle::showEvent(event);
        placeStrip();
    }

    void hideEvent(QHideEvent* event) override
    {
        QSplitterHandle::hideEvent(event);

        if (GrabStrip* strip = m_strip.data(); strip != nullptr) {
            strip->hide();
        }
    }

private:
    // False for the 0px divider between stacked panes with headers.
    [[nodiscard]] bool visibleLine() const { return m_splitter->handleWidth() > 0; }

    Splitter* m_splitter;
    QPointer<GrabStrip> m_strip;
};

} // namespace

Splitter::Splitter(Qt::Orientation orientation, QWidget* parent, Kind kind)
    : QSplitter(orientation, parent)
    , m_kind(kind)
{
    setHandleWidth(dividerWidth(orientation));
    setChildrenCollapsible(false);
    setOpaqueResize(true);

    // A dragged handle redistributes the space: remember the new shares.
    connect(this, &QSplitter::splitterMoved, this, [this] {
        if (m_ratios.empty()) {
            return;
        }

        const QList<int> current = sizes();
        double total = 0;

        for (const int size : current) {
            total += size;
        }

        if (total <= 0 || std::cmp_not_equal(current.size(), m_ratios.size())) {
            return;
        }

        for (std::size_t i = 0; i < m_ratios.size(); ++i) {
            m_ratios.at(i) = current.at(static_cast<qsizetype>(i)) / total;
        }
    });
}

void Splitter::setSplitOrientation(Qt::Orientation orientation)
{
    setOrientation(orientation);
    refreshDividers();
}

void Splitter::refreshDividers()
{
    setHandleWidth(dividerWidth(orientation()));

    // The strips follow the handles' new geometry, and
    // the handles repaint (the gap follows the background settings).
    for (int i = 1; i < count(); ++i) {
        if (auto* divider = dynamic_cast<DividerHandle*>(handle(i))) {
            divider->placeStrip();
            divider->update();
        }
    }
}

int Splitter::dividerWidth(Qt::Orientation orientation) const
{
    if (m_kind == Kind::Plain) {
        return theme::kDividerWidth;
    }

    const bool underHeaders = orientation == Qt::Vertical && theme::settings().paneHeaders;
    return underHeaders ? 0 : theme::kPaneDividerWidth;
}

QSplitterHandle* Splitter::handleAbove(QWidget* widget)
{
    // Walk up while the branch's top edge is still the container's top edge:
    // in a horizontal splitter, or as the first child of a vertical one.
    QWidget* child = widget;

    while (child != nullptr) {
        auto* splitter = qobject_cast<Splitter*>(child->parentWidget());

        if (splitter == nullptr) {
            return nullptr;
        }

        const int index = splitter->indexOf(child);
        bool above = false;

        // Children hidden by a zoom don't count: the branch is then on top.
        if (splitter->orientation() == Qt::Vertical) {
            for (int i = 0; i < index; ++i) {
                above = above || !splitter->widget(i)->isHidden();
            }
        }

        if (above) {
            return splitter->handle(index);
        }

        child = splitter;
    }

    return nullptr;
}

void forwardMouseEvent(QSplitterHandle& handle, const QMouseEvent& event)
{
    const QPointF local = handle.mapFromGlobal(event.globalPosition());

    QMouseEvent mapped(
        event.type(),
        local,
        event.scenePosition(),
        event.globalPosition(),
        event.button(),
        event.buttons(),
        event.modifiers(),
        event.pointingDevice()
    );

    QCoreApplication::sendEvent(&handle, &mapped);
}

void Splitter::setRatios(std::vector<double> ratios)
{
    m_ratios = std::move(ratios);
    applyRatios();
}

void Splitter::resizeEvent(QResizeEvent* event)
{
    QSplitter::resizeEvent(event);
    applyRatios();
}

void Splitter::applyRatios()
{
    if (m_ratios.empty() || std::cmp_not_equal(count(), m_ratios.size())) {
        return;
    }

    // The space left for the children once the handles are taken out.
    const int extent = orientation() == Qt::Horizontal ? width() : height();
    const int available = extent - (handleWidth() * (count() - 1));

    if (available <= 0) {
        return;
    }

    // Integer sizes; the last child takes the rounding remainder.
    QList<int> sizes;
    int used = 0;

    for (std::size_t i = 0; i + 1 < m_ratios.size(); ++i) {
        const int size = static_cast<int>(std::lround(m_ratios.at(i) * available));
        sizes.append(size);
        used += size;
    }

    sizes.append(std::max(0, available - used));
    setSizes(sizes);
}

Splitter::~Splitter() = default;

QSplitterHandle* Splitter::createHandle()
{
    return new DividerHandle(orientation(), this);
}

} // namespace matute::client
