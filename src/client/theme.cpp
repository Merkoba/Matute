// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/theme.h"

namespace matute::client::theme {

namespace {

constexpr int kTerminalPointSize = 11;

protocol::Rgb toRgb(QRgb color)
{
    return protocol::Rgb{
        static_cast<std::uint8_t>(qRed(color)),
        static_cast<std::uint8_t>(qGreen(color)),
        static_cast<std::uint8_t>(qBlue(color)),
    };
}

} // namespace

QFont terminalFont()
{
    QFont font;
    font.setFamilies({QStringLiteral("JetBrains Mono"), QStringLiteral("monospace")});
    font.setStyleHint(QFont::Monospace, QFont::PreferDefault);
    font.setFixedPitch(true);
    font.setPointSize(kTerminalPointSize);

    // Cell metrics come from whole-pixel advances; kerning would only shift
    // glyphs inside their cells.
    font.setKerning(false);

    return font;
}

QFont uiFont(int pixelSize, QFont::Weight weight)
{
    QFont font;
    font.setFamilies({QStringLiteral("Inter"), QStringLiteral("sans-serif")});
    font.setStyleHint(QFont::SansSerif);
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    return font;
}

QString applicationStyleSheet()
{
    const auto name = [](QRgb rgba) {
        return color(rgba).name(QColor::HexRgb);
    };

    // Thin scroll bars (license viewer): a rounded muted handle, no arrows.
    return QStringLiteral(
               "QToolTip { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 8px; font-size: %4px; }"
               "QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }"
               "QScrollBar::handle:vertical { background: %5; border-radius: 3px; min-height: 24px; }"
               "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
               "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    )
        .arg(name(kBgCard), name(kText), name(kBorder))
        .arg(kUiSmallPx + 1)
        .arg(name(kBorder));
}

protocol::TerminalTheme terminalTheme()
{
    protocol::TerminalTheme out;
    out.foreground = toRgb(kTerminalForeground);
    out.background = toRgb(kTerminalBackground);
    out.cursor = toRgb(kTerminalCursor);

    for (std::size_t i = 0; i < kAnsiPalette.size(); ++i) {
        out.palette.at(i) = toRgb(kAnsiPalette.at(i));
    }

    return out;
}

} // namespace matute::client::theme
