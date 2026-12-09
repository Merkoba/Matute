// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/screen.h"

#include <QSize>
#include <QString>

namespace matute::client {

// A canned screen exercising the renderer: prompt, colored listing, box
// drawing and block characters (seams), every text decoration, the ANSI
// palette, a truecolor gradient, CJK and emoji, and the cursor.
protocol::ScreenUpdate sampleScreen(QSize grid);

// Renders the UI screenshots (./run.sh --screenshots) as PNG files into dir.
// Returns a process exit code.
int renderScreenshots(const QString& dir);

} // namespace matute::client
