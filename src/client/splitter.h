// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QSplitter>

#include <vector>

namespace matute::client {

// A QSplitter with 1px handles painted as a border line, so lines of
// nested splits meet exactly. Each handle gets an invisible grab strip
// (theme::kDividerGrab wide, centered on the line, laid over the
// neighbors' padding) that forwards the drag to it.
class Splitter : public QSplitter {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Splitter)

public:
    explicit Splitter(Qt::Orientation orientation, QWidget* parent = nullptr);
    ~Splitter() override;

    // Pane splits: the children's shares of the space (sum 1). Once set they
    // are kept on every resize (QSplitter alone would hand extra space out by
    // stretch factors); dragging a handle updates them.
    void setRatios(std::vector<double> ratios);
    [[nodiscard]] const std::vector<double>& ratios() const { return m_ratios; }

Q_SIGNALS:
    // The user released a handle after dragging it (sizes are final).
    void dragFinished();

protected:
    QSplitterHandle* createHandle() override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void applyRatios();

    std::vector<double> m_ratios;
};

} // namespace matute::client
