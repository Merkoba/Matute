// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QSplitter>

namespace matute::client {

// A QSplitter whose handles are theme::kDividerGrab wide (easy to grab) but
// look like a 1px border line: the rest of the handle is painted in the
// terminal background, so it reads as part of the terminal's padding.
class Splitter : public QSplitter {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Splitter)

public:
    // Where the visible line sits inside the grab area.
    enum class LinePlacement {
        // At the start edge (sidebar | terminal: the grab area extends into the terminal).
        Start,
        // Centered (between two panes).
        Center,
    };

    Splitter(Qt::Orientation orientation, LinePlacement placement, QWidget* parent = nullptr);
    ~Splitter() override;

    [[nodiscard]] LinePlacement linePlacement() const { return m_placement; }

Q_SIGNALS:
    // The user released a handle after dragging it (sizes are final).
    void dragFinished();

protected:
    QSplitterHandle* createHandle() override;

private:
    LinePlacement m_placement;
};

} // namespace matute::client
