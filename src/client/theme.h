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

// Every color, size and font the GUI uses, in one place (dark only). Widgets
// read these tokens; nothing else hard-codes a color. The terminal's own
// font, colors and spacing are user settings (settings() below).
namespace matute::client::theme {

// UI colors.
inline constexpr QRgb kBgTerminal = 0xFF0E1014;
inline constexpr QRgb kBgSidebar = 0xFF13151A;
inline constexpr QRgb kBgHover = 0xFF1B1E25;
inline constexpr QRgb kBgActive = 0xFF20242C;
inline constexpr QRgb kBgOverlay = 0x8C000000;
inline constexpr QRgb kBgCard = 0xFF181B21;
inline constexpr QRgb kBorder = 0xFF24272F;
inline constexpr QRgb kText = 0xFFE4E6EB;
inline constexpr QRgb kTextMuted = 0xFF8B909C;
inline constexpr QRgb kAccent = 0xFF8A93FF;
inline constexpr QRgb kStateAttention = 0xFFF0B45E;
inline constexpr QRgb kStateDone = 0xFF74D39A;
inline constexpr QRgb kDanger = 0xFFF07178;

// UI selection highlight (inline editors). Terminals use the user's
// colors.selection.
inline constexpr QRgb kSelection = 0x668A93FF;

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
inline constexpr QRgb kShadow = 0x66000000;

// Window: invisible resize margin along the edges of the frameless window.
inline constexpr int kResizeMargin = 6;

// Sidebar geometry.
inline constexpr int kSidebarWidth = 232;
inline constexpr int kSidebarMinWidth = 180;
inline constexpr int kSidebarMaxWidth = 420;
inline constexpr int kSidebarHeaderHeight = 52;
inline constexpr int kTitleBarHeight = 40;
inline constexpr int kWindowButtonWidth = 46;
inline constexpr int kSidebarPadding = 10;
inline constexpr int kActionRowHeight = 32;
inline constexpr int kTabRowHeight = 40;

// Dividers: the sidebar's edge is a 1px line; panes side by side get a
// double line (two 1px lines, kPaneDividerWidth apart edge to edge), easy to
// grab. Stacked panes get none (0px): the pane header below is the handle.
// Each visible divider has a wider invisible grab area.
inline constexpr int kDividerWidth = 1;
inline constexpr int kDividerGrab = 6;
inline constexpr int kPaneDividerWidth = 4;
inline constexpr int kPaneDividerGrab = 10;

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

// An animated background is drawn behind the terminals (background.animation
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

// Application style sheet: only what QSS does more simply than painting
// (tooltips, scroll bars). Everything else is custom painted.
QString applicationStyleSheet();

// The tooltip look as QSS declarations (no selector), shared by QToolTip and
// TipAbove's label.
QString toolTipStyle();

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
