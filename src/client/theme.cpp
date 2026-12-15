// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/theme.h"

#include "client/fonts.h"

#include <algorithm>

namespace matute::client::theme {

namespace {

config::Settings& current()
{
    static config::Settings settings;
    return settings;
}

// The bundled terminal font (fonts.h), also the default font.family.
const QString kBundledTerminalFamily = QStringLiteral("JetBrains Mono");

double& startupScale()
{
    static double scale = 1.0;
    return scale;
}

int& zoomPoints()
{
    static int points = 0;
    return points;
}

protocol::Rgb toRgb(QRgb color)
{
    return protocol::Rgb{
        static_cast<std::uint8_t>(qRed(color)),
        static_cast<std::uint8_t>(qGreen(color)),
        static_cast<std::uint8_t>(qBlue(color)),
    };
}

} // namespace

const config::Settings& settings()
{
    return current();
}

void setSettings(const config::Settings& settings)
{
    current() = settings;
}

double interfaceScale()
{
    return startupScale();
}

void setInterfaceScale(double scale)
{
    startupScale() = scale > 0 ? scale : 1.0;
}

bool backgroundAnimated()
{
    return settings().backgroundAnimation != QLatin1StringView("off");
}

double terminalBackgroundAlpha()
{
    return backgroundAnimated() ? settings().backgroundOpacity : 1.0;
}

int fontZoom()
{
    return zoomPoints();
}

void setFontZoom(int points)
{
    zoomPoints() = points;
}

double terminalFontSize()
{
    return std::clamp(current().fontSize + zoomPoints(), kMinFontSize, kMaxFontSize);
}

QFont terminalFont()
{
    loadBundledFonts();
    QFont font;

    // Nerd Font icons live in the Private Use Area, which ordinary fonts lack.
    // Listing the symbols font right after the primary families makes Qt try
    // it before fontconfig's own fallback, which can pick unrelated PUA glyphs
    // (e.g. Unifont CSUR). It must never come first: the primary font sets the
    // cell metrics. A family that isn't available is skipped (the symbols font
    // and JetBrains Mono are bundled, see fonts.h).
    QStringList families{QStringLiteral("monospace"), QStringLiteral("Symbols Nerd Font Mono")};
    const QString family = current().fontFamily.trimmed();

    // A configured family that isn't installed falls back to the bundled
    // default, so a typo doesn't change the look to whatever the system's
    // monospace is. An empty font.family asks for the system font.
    if (!family.isEmpty()) {
        families.prepend(kBundledTerminalFamily);

        if (family != kBundledTerminalFamily) {
            families.prepend(family);
        }
    }

    font.setFamilies(families);
    font.setStyleHint(QFont::Monospace, QFont::PreferDefault);
    font.setFixedPitch(true);
    font.setPointSizeF(terminalFontSize() / startupScale());

    // Cell metrics come from whole-pixel advances; kerning would only shift
    // glyphs inside their cells.
    font.setKerning(false);

    return font;
}

QFont uiFont(int pixelSize, QFont::Weight weight)
{
    loadBundledFonts();
    QFont font;
    font.setFamilies({QStringLiteral("Inter"), QStringLiteral("sans-serif")});
    font.setStyleHint(QFont::SansSerif);
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    return font;
}

QString toolTipStyle()
{
    return QStringLiteral("background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 8px; font-size: %4px;")
        .arg(color(kBgCard).name(), color(kText).name(), color(kBorder).name())
        .arg(kUiSmallPx + 1);
}

QString applicationStyleSheet()
{
    // Thin scroll bars (license viewer): a rounded muted handle, no arrows.
    return QStringLiteral(
               "QToolTip { %1 }"
               "QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }"
               "QScrollBar::handle:vertical { background: %2; border-radius: 3px; min-height: 24px; }"
               "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
               "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"
    )
        .arg(toolTipStyle(), color(kBorder).name());
}

protocol::TerminalTheme terminalTheme()
{
    const config::Settings& settings = current();
    protocol::TerminalTheme out;
    out.foreground = toRgb(settings.foreground);
    out.background = toRgb(settings.background);
    out.cursor = toRgb(settings.cursor);

    for (std::size_t i = 0; i < settings.palette.size(); ++i) {
        out.palette.at(i) = toRgb(settings.palette.at(i));
    }

    return out;
}

QJsonObject sessionSettings()
{
    return QJsonObject{
        {QStringLiteral("theme"), terminalTheme().toJson()},
        {QStringLiteral("shell"), current().shell},
        {QStringLiteral("scrollback_lines"), current().scrollbackLines},
        {QStringLiteral("restore_session"), current().restoreSession},
    };
}

} // namespace matute::client::theme
