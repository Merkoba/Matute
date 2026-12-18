// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/icons.h"

#include <QImage>
#include <QPaintEngine>
#include <QPainter>
#include <QPixmapCache>
#include <QSvgRenderer>

#include <cmath>

namespace matute::client {

namespace {

QString resourcePath(Icon icon)
{
    switch (icon) {
    case Icon::Bell:
        return QStringLiteral(":/icons/bell.svg");
    case Icon::Plus:
        return QStringLiteral(":/icons/plus.svg");
    case Icon::X:
        return QStringLiteral(":/icons/x.svg");
    case Icon::ChevronDown:
        return QStringLiteral(":/icons/chevron-down.svg");
    case Icon::ChevronLeft:
        return QStringLiteral(":/icons/chevron-left.svg");
    case Icon::ChevronRight:
        return QStringLiteral(":/icons/chevron-right.svg");
    case Icon::ChevronUp:
        return QStringLiteral(":/icons/chevron-up.svg");
    case Icon::Search:
        return QStringLiteral(":/icons/search.svg");
    case Icon::Palette:
        return QStringLiteral(":/icons/palette.svg");
    case Icon::Check:
        return QStringLiteral(":/icons/check.svg");
    case Icon::GoBack:
        return QStringLiteral(":/icons/go-back.svg");
    case Icon::Filter:
        return QStringLiteral(":/icons/filter.svg");
    case Icon::SplitRight:
        return QStringLiteral(":/icons/split-right.svg");
    case Icon::SplitDown:
        return QStringLiteral(":/icons/split-down.svg");
    case Icon::Minimize:
        return QStringLiteral(":/icons/minimize.svg");
    case Icon::Maximize:
        return QStringLiteral(":/icons/maximize.svg");
    case Icon::Restore:
        return QStringLiteral(":/icons/restore.svg");
    case Icon::AppIcon:
        return QStringLiteral(":/app/app-icon.png");
    }

    return {};
}

// Renders an SVG into a transparent square image of size device pixels.
QImage renderSvg(const QString& path, int size)
{
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QSvgRenderer renderer(path);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter, QRectF(0, 0, size, size));
    return image;
}

} // namespace

QPixmap iconPixmap(Icon icon, int logicalSize, qreal devicePixelRatio, QColor color)
{
    // QPixmapCache (owned by Qt, cleared with the application) keyed by
    // icon, device size and tint.
    const int size = static_cast<int>(std::lround(logicalSize * devicePixelRatio));
    const QString key = QStringLiteral("matute-icon/%1/%2/%3").arg(static_cast<int>(icon)).arg(size).arg(color.rgba());
    QPixmap cached;

    if (QPixmapCache::find(key, &cached)) {
        return cached;
    }

    // The app icon is a raster; smooth scaling area-averages on downscale.
    QImage image = icon == Icon::AppIcon
        ? QImage(resourcePath(icon)).scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation)
        : renderSvg(resourcePath(icon), size);

    // Line icons are drawn in black; keep their alpha and replace the color.
    if (icon != Icon::AppIcon && color.isValid()) {
        QPainter painter(&image);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(image.rect(), color);
    }

    QPixmap pixmap = QPixmap::fromImage(image);
    pixmap.setDevicePixelRatio(devicePixelRatio);
    QPixmapCache::insert(key, pixmap);
    return pixmap;
}

void paintIcon(QPainter& painter, const QRectF& rect, Icon icon, int logicalSize, QColor color)
{
    // The engine's device is the real target: while a widget renders into an
    // image (screenshots, grab), painter.device() is still the widget.
    const QPaintEngine* engine = painter.paintEngine();
    const qreal dpr = engine != nullptr && engine->paintDevice() != nullptr ? engine->paintDevice()->devicePixelRatioF() : painter.device()->devicePixelRatioF();
    const QPixmap pixmap = iconPixmap(icon, logicalSize, dpr, color);
    const QSizeF size(logicalSize, logicalSize);
    const QPointF topLeft = rect.center() - QPointF(size.width() / 2, size.height() / 2);

    // Snap to whole device pixels so thin strokes stay crisp.
    const QPointF snapped(std::round(topLeft.x() * dpr) / dpr, std::round(topLeft.y() * dpr) / dpr);
    painter.drawPixmap(snapped, pixmap);
}

} // namespace matute::client
