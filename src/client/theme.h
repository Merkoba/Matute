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

// Terminal font: "JetBrains Mono" if installed, else fontconfig's monospace.
QFont terminalFont();

// The terminal colors sent to the daemon with session.attach.
protocol::TerminalTheme terminalTheme();

inline QColor color(QRgb rgba)
{
    return QColor::fromRgba(rgba);
}

} // namespace matute::client::theme
