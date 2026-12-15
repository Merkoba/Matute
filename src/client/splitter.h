// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QSplitter>

#include <vector>

class QMouseEvent;

namespace matute::client {

// A QSplitter whose handles are painted as border lines, so lines of nested
// splits meet exactly. A Plain splitter (the sidebar's edge) has 1px lines.
// A Panes splitter has a double line (theme::kPaneDividerWidth) between
// panes; between stacked panes it has none (0px) while pane headers are
// shown (panes.headers), since the headers drag it (Splitter::handleAbove). Each visible
// handle gets an invisible grab strip (theme::kDividerGrab or
// kPaneDividerGrab wide, centered on the handle, laid over the neighbors'
// padding) that forwards the drag to it.
class Splitter : public QSplitter {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Splitter)

public:
    enum class Kind {
        Plain,
        Panes,
    };

    explicit Splitter(Qt::Orientation orientation, QWidget* parent = nullptr, Kind kind = Kind::Plain);
    ~Splitter() override;

    [[nodiscard]] Kind kind() const { return m_kind; }

    // setOrientation plus the handle width that goes with it for this kind.
    void setSplitOrientation(Qt::Orientation orientation);

    // Applies the handle width again and repaints the handles, after
    // panes.headers or the background settings changed.
    void refreshDividers();

    // Pane splits: the children's shares of the space (sum 1). Once set they
    // are kept on every resize (QSplitter alone would hand extra space out by
    // stretch factors); dragging a handle updates them.
    void setRatios(std::vector<double> ratios);
    [[nodiscard]] const std::vector<double>& ratios() const { return m_ratios; }

    // Sizes the children from the stored ratios; does nothing while the
    // child count doesn't match them (TerminalArea calls it again once the
    // children that left are parked).
    void applyRatios();

    // The handle of the divider right on top of `widget`: the nearest
    // vertical Splitter ancestor in which the branch holding `widget` is not
    // the first shown child. Null when nothing lies above it (top of its
    // tab, or everything above is hidden by a zoom).
    [[nodiscard]] static QSplitterHandle* handleAbove(QWidget* widget);

Q_SIGNALS:
    // The user released a handle after dragging it (sizes are final).
    void dragFinished();

    // A handle was double-clicked; `index` is the handle's index (that of
    // the widget right after it).
    void handleDoubleClicked(int index);

    // A handle was right-clicked (also through its grab strip, or the pane
    // header that stands in for a 0px handle); `index` as above.
    void handleMenuRequested(int index, QPoint globalPosition);

protected:
    QSplitterHandle* createHandle() override;
    void resizeEvent(QResizeEvent* event) override;

private:
    // The handle width for this kind in `orientation`.
    [[nodiscard]] int dividerWidth(Qt::Orientation orientation) const;

    Kind m_kind;
    std::vector<double> m_ratios;
};

// Resends a mouse event to a splitter handle, mapped into the handle's
// coordinates, so a widget elsewhere can drive the handle's drag.
void forwardMouseEvent(QSplitterHandle& handle, const QMouseEvent& event);

} // namespace matute::client
