// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/settings.h"
#include "protocol/screen.h"

#include <QColor>
#include <QFont>
#include <QJsonObject>
#include <QRgb>

#include <array>
#include <cstddef>
#include <cstdint>

// Every color, size and font the GUI uses, in one place. Widgets read these
// tokens; nothing else hard-codes a color. The terminal's own font, colors
// and spacing are user settings (settings() below).
namespace matute::client::theme {

// The interface's color set (interface.theme), fixed when the GUI starts.
enum class InterfaceTheme {
    Dark,
    Light,
};

[[nodiscard]] InterfaceTheme interfaceTheme();

// Call before any widget is built: widgets read their colors as they are
// constructed and painted, and nothing repaints them for a new theme.
void setInterfaceTheme(InterfaceTheme theme);

// The theme an interface.theme value means: "dark", "light", or "auto" for
// the desktop's preference (needs the QGuiApplication; dark if unknown).
[[nodiscard]] InterfaceTheme resolveInterfaceTheme(QStringView setting);

// A UI color by role. It reads as a QRgb (0xAARRGGBB) of the current
// interface theme wherever one is used, so `color(kText)` and
// `QRgb c = kText` both follow the theme. Never read one in a static
// initializer: the theme isn't chosen yet.
struct Token {
    std::uint8_t index = 0;

    // Implicit on purpose: every call site that took the old QRgb constants
    // keeps working, now with the theme's value.
    operator QRgb() const; // NOLINT(google-explicit-constructor)
};

// UI colors.
inline constexpr Token kBgTerminal{0};
inline constexpr Token kBgSidebar{1};
inline constexpr Token kBgHover{2};
inline constexpr Token kBgActive{3};
inline constexpr Token kBgOverlay{4};
inline constexpr Token kBgCard{5};
inline constexpr Token kBorder{6};
inline constexpr Token kText{7};
inline constexpr Token kTextMuted{8};
inline constexpr Token kAccent{9};
inline constexpr Token kStateAttention{10};
inline constexpr Token kStateDone{11};
inline constexpr Token kDanger{12};

// UI selection highlight (inline editors). Terminals use the user's
// colors.selection.
inline constexpr Token kSelection{13};

// Card and menu shadow color.
inline constexpr Token kShadow{14};

// Text and icons on top of an accent or danger fill (primary buttons).
inline constexpr Token kOnAccent{15};

inline constexpr std::size_t kTokenCount = 16;

// Faint text is drawn at this opacity.
inline constexpr double kFaintOpacity = 0.55;

// Cursor blink half-period.
inline constexpr int kCursorBlinkMs = 600;

// Shape and motion.
inline constexpr int kRadiusButton = 6;
inline constexpr int kRadiusCard = 10;
inline constexpr int kHoverMs = 130;
inline constexpr int kFadeMs = 150;

// Slide distance of a menu opening, in logical pixels.
inline constexpr int kMenuSlide = 4;

// Card and menu shadow: blur radius and vertical offset (logical pixels).
inline constexpr int kShadowRadius = 18;
inline constexpr int kShadowOffset = 6;

// Window: invisible resize margin along the edges of the frameless window.
inline constexpr int kResizeMargin = 6;

// Sidebar geometry.
inline constexpr int kSidebarWidth = 232;
inline constexpr int kSidebarMinWidth = 180;
inline constexpr int kSidebarMaxWidth = 420;
inline constexpr int kTitleBarHeight = 40;
inline constexpr int kWindowButtonWidth = 46;
inline constexpr int kSidebarPadding = 10;
inline constexpr int kActionRowHeight = 32;
inline constexpr int kTabRowHeight = 40;

// Dividers: the sidebar's edge is a 1px line; panes side by side get a
// double line (two 1px lines, kPaneDividerWidth apart edge to edge), easy to
// grab. Stacked panes get none (0px) under pane headers. Each divider has a
// wider invisible grab area; the 0px one's lies along the header's top edge.
inline constexpr int kDividerWidth = 1;
inline constexpr int kDividerGrab = 6;
inline constexpr int kPaneDividerWidth = 4;
inline constexpr int kPaneDividerGrab = 10;

// The grab strip of the 0px divider between stacked panes with headers: how
// far it reaches into the pane above and into the header below.
inline constexpr int kHeaderDividerGrabAbove = 3;
inline constexpr int kHeaderDividerGrabBelow = 5;

// The bar over each pane of a split tab (title + close button).
inline constexpr int kPaneHeaderHeight = 24;

// A bell flashes the tab row for this long.
inline constexpr int kBellFlashMs = 600;

// Agent state indicators: one spinner turn (working), one attention pulse
// (needs_input), and the line along the top of a needs_input pane in a split.
inline constexpr int kSpinnerTurnMs = 900;
inline constexpr int kAttentionPulseMs = 1600;
inline constexpr int kAttentionLineWidth = 2;

// Typography (pixel sizes).
inline constexpr int kUiTextPx = 13;
inline constexpr int kUiSmallPx = 11;
inline constexpr int kUiTitlePx = 15;

// Icons: the line icon size inside buttons (logical pixels).
inline constexpr int kIconSize = 16;

// The user's settings (config.toml, see config/settings.h): terminal font,
// colors, padding, dimming, ... The defaults until MainWindow loads the file;
// widgets read them when they paint, and MainWindow tells the terminals to
// re-render when they change.
const config::Settings& settings();
void setSettings(const config::Settings& settings);

// The active tab's own background (tab.set_background; a subtab's may be
// its parent's): a background.animation value that stands in for the
// setting while that tab shows. Empty for none. MainWindow keeps it.
const QString& tabBackground();
void setTabBackground(const QString& animation);

// The background.animation in effect: tabBackground(), else the setting.
const QString& backgroundAnimation();

// An animated background is drawn behind the terminals (backgroundAnimation()
// isn't "off").
bool backgroundAnimated();

// Alpha of the terminals' default background: background.opacity while an
// animation shows through it, else 1 (opaque).
double terminalBackgroundAlpha();

// The interface.scale this process started with (main.cpp, as
// QT_SCALE_FACTOR). Terminal fonts are divided by it so font.size stays the
// on-screen size whatever the zoom.
double interfaceScale();
void setInterfaceScale(double scale);

// The font size range (font.size's limits in config/schema.cpp).
inline constexpr double kMinFontSize = 4;
inline constexpr double kMaxFontSize = 96;

// Points added to font.size for this session only (Ctrl+= / Ctrl+- /
// Ctrl+0); never saved.
int fontZoom();
void setFontZoom(int points);

// font.size plus the session zoom, within the font size range.
double terminalFontSize();

// Terminal font: the font.family setting if available, else the bundled
// JetBrains Mono (also the default), at terminalFontSize() points. An empty
// font.family gives fontconfig's monospace. Nerd Font icons fall back to the bundled
// Symbols Nerd Font Mono.
QFont terminalFont();

// UI font: Inter (bundled, see fonts.h) at a pixel size.
QFont uiFont(int pixelSize, QFont::Weight weight = QFont::Normal);

// The bundled Symbols Nerd Font Mono at a pixel size, for icon glyphs.
QFont symbolFont(int pixelSize);

// A tab color (one of protocol::kTabColors) in the interface theme's shade:
// bright on the dark theme, deeper on the light one. Invalid for any other
// name.
QColor tabColor(const QString& name);

// Application style sheet: only what QSS does more simply than painting
// (tooltips, scroll bars). Everything else is custom painted.
QString applicationStyleSheet();

// The tooltip look as QSS declarations (no selector), shared by QToolTip and
// TipAbove's label.
QString toolTipStyle();

// The style sheet of the GUI's text fields: a card-like box with an accent
// border while focused. `padding` is QSS padding, `background` the fill.
// `widgets` names the classes it applies to ("QLineEdit, QPlainTextEdit").
QString fieldStyle(
    const QString& padding = QStringLiteral("5px 8px"),
    QRgb background = kBgCard,
    const QString& widgets = QStringLiteral("QLineEdit")
);

// The terminal colors sent to the daemon with session.attach.
protocol::TerminalTheme terminalTheme();

// What the daemon needs from the settings (theme, shell, scrollback, session restore), as
// session.attach / session.configure params.
QJsonObject sessionSettings();

inline QColor color(QRgb rgba)
{
    return QColor::fromRgba(rgba);
}

} // namespace matute::client::theme
