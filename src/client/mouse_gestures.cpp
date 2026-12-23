// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/mouse_gestures.h"

#include <algorithm>
#include <cmath>

namespace matute::client {

namespace {

// How far the pointer moves (logical pixels) for one stroke. Shorter moves
// are a click's wobble, so a middle click that barely moves still pastes.
constexpr qreal kGestureStroke = 30.0;

// Strokes past two can't be a gesture; counting stops there.
constexpr std::size_t kMaxStrokes = 3;

} // namespace

void GestureTracker::start(QPointF position)
{
    m_anchor = position;
    m_strokes.clear();
}

void GestureTracker::move(QPointF position)
{
    const QPointF delta = position - m_anchor;
    const qreal across = std::abs(delta.x());
    const qreal along = std::abs(delta.y());

    if (std::max(across, along) < kGestureStroke) {
        return;
    }

    // The bigger axis decides; each stroke is measured afresh from where the
    // last step ended, so a drag that turns starts a new stroke.
    Direction direction{};

    if (along >= across) {
        direction = delta.y() < 0 ? Direction::Up : Direction::Down;
    } else {
        direction = delta.x() < 0 ? Direction::Left : Direction::Right;
    }

    m_anchor = position;

    if ((m_strokes.empty() || m_strokes.back() != direction) && m_strokes.size() < kMaxStrokes) {
        m_strokes.push_back(direction);
    }
}

std::optional<config::Gesture> GestureTracker::gesture() const
{
    using config::Gesture;

    if (m_strokes.size() == 1) {
        switch (m_strokes.front()) {
        case Direction::Up:
            return Gesture::Up;
        case Direction::Down:
            return Gesture::Down;
        case Direction::Left:
            return Gesture::Left;
        case Direction::Right:
            return Gesture::Right;
        }
    }

    if (m_strokes.size() != 2) {
        return std::nullopt;
    }

    const Direction first = m_strokes.front();
    const Direction second = m_strokes.back();

    if (first == Direction::Up && second == Direction::Down) {
        return Gesture::UpDown;
    }

    if (first == Direction::Down && second == Direction::Up) {
        return Gesture::DownUp;
    }

    if (first == Direction::Left && second == Direction::Right) {
        return Gesture::LeftRight;
    }

    if (first == Direction::Right && second == Direction::Left) {
        return Gesture::RightLeft;
    }

    // A turn (up then left) isn't a gesture.
    return std::nullopt;
}

} // namespace matute::client
