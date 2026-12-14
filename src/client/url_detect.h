// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/screen_model.h"

#include <QString>

#include <cstdint>
#include <optional>
#include <vector>

namespace matute::client {

// A URL found in the terminal grid, together with the inclusive column span on
// each absolute row it covers (more than one span when soft-wrapped).
struct DetectedUrl {
    struct Span {
        std::uint32_t row = 0;
        int firstColumn = 0;
        int lastColumn = 0;

        friend bool operator==(const Span&, const Span&) = default;
    };

    QString url;
    std::vector<Span> spans;

    friend bool operator==(const DetectedUrl&, const DetectedUrl&) = default;
};

// Returns the http:// or https:// URL covering `cell` (joining soft-wrapped
// rows around cell.y), or nullopt if none. Trailing sentence punctuation and
// unmatched closing brackets are trimmed while balanced pairs like Wikipedia's
// `Foo_(bar)` are kept.
std::optional<DetectedUrl> urlAtCell(const ScreenModel& model, protocol::ScreenPoint cell);

} // namespace matute::client

