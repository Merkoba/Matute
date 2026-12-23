// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/keybindings.h"

#include <QPointF>

#include <optional>
#include <vector>

namespace matute::client {

// Recognizes a middle-button gesture ("middle up", "middle up-down") from the
// pointer's path while the button is held: start at the press, move on every
// move event, finish at the release. The path is cut into strokes, each a
// run in one direction at least kGestureStroke long; one stroke is a
// straight gesture, two opposite ones a back-and-forth.
class GestureTracker {
public:
    // A new path from the press position.
    void start(QPointF position);

    void move(QPointF position);

    // Whether the pointer has made a stroke yet (no longer a plain click).
    [[nodiscard]] bool hasMoved() const { return !m_strokes.empty(); }

    // The gesture of the whole path, or nullopt when it is none of them
    // (no stroke, a turn, more than two strokes).
    [[nodiscard]] std::optional<config::Gesture> gesture() const;

private:
    enum class Direction {
        Up,
        Down,
        Left,
        Right,
    };

    // Where the current stroke is measured from.
    QPointF m_anchor;

    std::vector<Direction> m_strokes;
};

} // namespace matute::client
