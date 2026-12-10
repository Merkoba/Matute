// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/screen.h"

#include <QColor>
#include <QFont>
#include <QRgb>

#include <array>

// Every color, size and font the GUI uses, in one place (dark only). Widgets
// read these tokens; nothing else hard-codes a color.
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

// Terminal defaults. Programs can change them (OSC 4/10/11/12); the daemon
// resolves everything to RGB, so these only matter as defaults.
inline constexpr QRgb kTerminalForeground = 0xFFD7DAE0;
inline constexpr QRgb kTerminalBackground = kBgTerminal;
inline constexpr QRgb kTerminalCursor = 0xFFC8CCFF;

// Text under the cursor block.
inline constexpr QRgb kTerminalCursorText = kBgTerminal;

// Selection highlight, drawn over the cell background.
inline constexpr QRgb kSelection = 0x668A93FF;

// Matute's own ANSI palette, tuned for kBgTerminal: 0-7 normal, 8-15 bright.
inline constexpr std::array<QRgb, 16> kAnsiPalette = {
    0xFF1C1F26, // black
    0xFFE26D75, // red
    0xFF7FC98F, // green
    0xFFE0B866, // yellow
    0xFF6F9BF0, // blue
    0xFFB98EF0, // magenta
    0xFF5FC4C9, // cyan
    0xFFC9CCD4, // white
    0xFF4A4F5C, // bright black
    0xFFF2858C, // bright red
    0xFF98DDA6, // bright green
    0xFFF0CC80, // bright yellow
    0xFF8DB2FA, // bright blue
    0xFFC9A3F5, // bright magenta
    0xFF7DD6DA, // bright cyan
    0xFFEEF0F4, // bright white
};

// Inner padding of a terminal, in logical pixels, painted in its background.
inline constexpr int kTerminalPadding = 8;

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
inline constexpr int kSidebarPadding = 10;
inline constexpr int kActionRowHeight = 32;
inline constexpr int kTabRowHeight = 40;

// Splits: visible divider width and the wider invisible grab area.
inline constexpr int kDividerWidth = 1;
inline constexpr int kDividerGrab = 6;

// The bar over each pane of a split tab (title + close button).
inline constexpr int kPaneHeaderHeight = 24;

// Unfocused panes are dimmed by this much (translucent black overlay).
inline constexpr double kUnfocusedDim = 0.12;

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

// Terminal font: "JetBrains Mono" if installed, else fontconfig's monospace.
QFont terminalFont();

// UI font: "Inter" if installed, else the system sans-serif, at a pixel size.
QFont uiFont(int pixelSize, QFont::Weight weight = QFont::Normal);

// Application style sheet: only what QSS does more simply than painting
// (tooltips, scroll bars). Everything else is custom painted.
QString applicationStyleSheet();

// The terminal colors sent to the daemon with session.attach.
protocol::TerminalTheme terminalTheme();

inline QColor color(QRgb rgba)
{
    return QColor::fromRgba(rgba);
}

} // namespace matute::client::theme
