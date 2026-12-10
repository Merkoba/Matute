// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QColor>
#include <QPixmap>

class QPainter;

namespace matute::client {

// The SVG icons in resources/icons (compiled into the binary).
enum class Icon {
    Plus,
    X,
    ChevronDown,
    Check,
    SplitRight,
    SplitDown,

    // The app mark and app icon keep their own colors; the others are tinted.
    AppMark,
    // The full-color app icon (the window icon PNG), as in the launcher.
    AppIcon,
};

// The icon rendered at a logical size and device pixel ratio, tinted with
// color (except the app mark and app icon). Cached, so painting it every frame is cheap.
QPixmap iconPixmap(Icon icon, int logicalSize, qreal devicePixelRatio, QColor color = {});

// Paints an icon centered in a rectangle, at the painter's device pixel ratio.
void paintIcon(QPainter& painter, const QRectF& rect, Icon icon, int logicalSize, QColor color = {});

// The in-app mark rendered to a square image of size pixels.
QImage appMarkImage(int size);

} // namespace matute::client
