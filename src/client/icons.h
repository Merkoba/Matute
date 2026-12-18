// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QColor>
#include <QPixmap>

class QPainter;

namespace matute::client {

// The icons in resources/icons (compiled into the binary).
enum class Icon {
    Bell,
    Plus,
    X,
    ChevronDown,
    ChevronLeft,
    ChevronRight,
    ChevronUp,
    Check,
    GoBack,
    Filter,
    SplitRight,
    SplitDown,
    Minimize,
    Maximize,
    Restore,
    Search,
    Palette,

    // The full-color app icon (the window icon PNG), as in the launcher. Keeps
    // its own colors; the others are tinted.
    AppIcon,
};

// The icon rendered at a logical size and device pixel ratio, tinted with
// color (except the app icon). Cached, so painting it every frame is cheap.
QPixmap iconPixmap(Icon icon, int logicalSize, qreal devicePixelRatio, QColor color = {});

// Paints an icon centered in a rectangle, at the painter's device pixel ratio.
void paintIcon(QPainter& painter, const QRectF& rect, Icon icon, int logicalSize, QColor color = {});

} // namespace matute::client
