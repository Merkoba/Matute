// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/theme.h"

#include "client/fonts.h"
#include "protocol/layout.h"

#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QHash>
#include <QStyleHints>

#include <algorithm>

namespace matute::client::theme {

namespace {

using Palette = std::array<QRgb, kTokenCount>;

// One color per Token, in the order of the k* constants in theme.h.
constexpr Palette kDarkPalette = {
    0xFF0E1014, // kBgTerminal
    0xFF13151A, // kBgSidebar
    0xFF1B1E25, // kBgHover
    0xFF20242C, // kBgActive
    0x8C000000, // kBgOverlay
    0xFF181B21, // kBgCard
    0xFF24272F, // kBorder
    0xFFE4E6EB, // kText
    0xFF8B909C, // kTextMuted
    0xFF8A93FF, // kAccent
    0xFFF0B45E, // kStateAttention
    0xFF74D39A, // kStateDone
    0xFFF07178, // kDanger
    0x668A93FF, // kSelection
    0x66000000, // kShadow
    0xFF0E1014, // kOnAccent
};

// The same roles on light surfaces: the accent and the state colors are
// darker so they keep their contrast as text and thin lines.
constexpr Palette kLightPalette = {
    0xFFFBFBFD, // kBgTerminal
    0xFFF0F1F5, // kBgSidebar
    0xFFE4E6EC, // kBgHover
    0xFFD9DCE5, // kBgActive
    0x59181B21, // kBgOverlay
    0xFFFFFFFF, // kBgCard
    0xFFD2D5DE, // kBorder
    0xFF1D2026, // kText
    0xFF636977, // kTextMuted
    0xFF4F5AE0, // kAccent
    0xFFB06F0A, // kStateAttention
    0xFF23874C, // kStateDone
    0xFFD23F4C, // kDanger
    0x554F5AE0, // kSelection
    0x33181B21, // kShadow
    0xFFFFFFFF, // kOnAccent
};

InterfaceTheme& currentTheme()
{
    static InterfaceTheme theme = InterfaceTheme::Dark;
    return theme;
}

config::Settings& current()
{
    static config::Settings settings;
    return settings;
}

// The bundled terminal font (fonts.h), also the default font.family.
const QString kBundledTerminalFamily = QStringLiteral("JetBrains Mono");

// The installed family a font.family value means. A generic name
// ("monospace", "sans-serif", "serif": fontconfig aliases, not families) is
// turned into the family it stands for on this system. Qt only resolves such
// a name when nothing concrete follows it in the family list, and ours always
// ends in the bundled fonts, so left as it is it would be skipped for them.
// An installed family resolves to itself, and a name the system doesn't know
// comes back unchanged, to fall back to the bundled font.
QString concreteFamily(const QString& family)
{
    // The font database doesn't change while we run, and this is asked for
    // every view each time the settings apply.
    static QHash<QString, QString> resolved;
    const auto known = resolved.constFind(family);

    if (known != resolved.constEnd()) {
        return *known;
    }

    QString concrete = family;

    // Asked for alone, a name the database accepts gives the font it means.
    // (An unknown name would give the system's default font here instead.)
    if (QFontDatabase::hasFamily(family)) {
        concrete = QFontInfo(QFont(family)).family();
    }

    resolved.insert(family, concrete);
    return concrete;
}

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

Token::operator QRgb() const
{
    const Palette& palette = currentTheme() == InterfaceTheme::Light ? kLightPalette : kDarkPalette;
    return palette.at(index);
}

InterfaceTheme interfaceTheme()
{
    return currentTheme();
}

void setInterfaceTheme(InterfaceTheme theme)
{
    currentTheme() = theme;
}

InterfaceTheme resolveInterfaceTheme(QStringView setting)
{
    if (setting == QLatin1StringView("light")) {
        return InterfaceTheme::Light;
    }

    if (setting == QLatin1StringView("auto") && qGuiApp != nullptr) {
        return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light ? InterfaceTheme::Light : InterfaceTheme::Dark;
    }

    return InterfaceTheme::Dark;
}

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

namespace {

QString& activeTabBackground()
{
    static QString animation;
    return animation;
}

} // namespace

const QString& tabBackground()
{
    return activeTabBackground();
}

void setTabBackground(const QString& animation)
{
    activeTabBackground() = animation;
}

const QString& backgroundAnimation()
{
    return tabBackground().isEmpty() ? settings().backgroundAnimation : tabBackground();
}

bool backgroundAnimated()
{
    return backgroundAnimation() != QLatin1StringView("off");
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
    const QString configured = current().fontFamily.trimmed();
    const QString family = configured.isEmpty() ? configured : concreteFamily(configured);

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

QFont symbolFont(int pixelSize)
{
    loadBundledFonts();
    QFont font(QStringLiteral("Symbols Nerd Font Mono"));
    font.setPixelSize(pixelSize);
    return font;
}

QColor tabColor(const QString& name)
{
    // In protocol::kTabColors order: red, orange, yellow, green, teal, blue,
    // purple, pink. The light shades keep their contrast as text on light
    // surfaces, like the state colors do.
    static constexpr std::array<QRgb, protocol::kTabColors.size()> kDark = {
        0xFFF07178,
        0xFFF29E61,
        0xFFE8C468,
        0xFF74D39A,
        0xFF5CCFC4,
        0xFF6CA8F5,
        0xFFA98BF5,
        0xFFF07FC0,
    };

    static constexpr std::array<QRgb, protocol::kTabColors.size()> kLight = {
        0xFFD23F4C,
        0xFFC2601A,
        0xFF9C7A08,
        0xFF23874C,
        0xFF13857C,
        0xFF2F6FD6,
        0xFF7A4FD6,
        0xFFC2408A,
    };

    const auto* const found = std::ranges::find_if(protocol::kTabColors, [name](QLatin1StringView entry) {
        return name == entry;
    });

    if (found == protocol::kTabColors.end()) {
        return {};
    }

    const auto index = static_cast<std::size_t>(found - protocol::kTabColors.begin());
    return color(interfaceTheme() == InterfaceTheme::Light ? kLight.at(index) : kDark.at(index));
}

QString toolTipStyle()
{
    return QStringLiteral("background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 4px 8px; font-size: %4px;")
        .arg(color(kBgCard).name(), color(kText).name(), color(kBorder).name())
        .arg(kUiSmallPx + 1);
}

QString fieldStyle(const QString& padding, QRgb background, const QString& widgets)
{
    QStringList focused = widgets.split(QStringLiteral(", "));

    for (QString& widget : focused) {
        widget += QStringLiteral(":focus");
    }

    return QStringLiteral(
               "%1 { background: %2; color: %3; border: 1px solid %4; border-radius: 6px; padding: %5; "
               "selection-background-color: %6; } %7 { border-color: %8; }"
    )
        .arg(
            widgets,
            color(background).name(),
            color(kText).name(),
            color(kBorder).name(),
            padding,
            color(kSelection).name(QColor::HexArgb),
            focused.join(QStringLiteral(", ")),
            color(kAccent).name()
        );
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
        {QStringLiteral("restore_scrollback"), current().restoreScrollback},
        {QStringLiteral("cursor_shape"), current().cursorShape},
        {QStringLiteral("web_enabled"), current().webEnabled},
        {QStringLiteral("web_port"), current().webPort},
        {QStringLiteral("web_read_only"), current().webReadOnly},
    };
}

} // namespace matute::client::theme
