// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>

#include <span>

namespace matute::client {

// A font family compiled into the binary (resources/fonts/, under :/fonts/),
// so the defaults look the same on every system: JetBrains Mono (terminal),
// Inter (UI) and Symbols Nerd Font Mono (icon fallback).
struct BundledFont {
    QString family;

    // Resource paths of the family's faces.
    std::span<const char* const> files;
};

std::span<const BundledFont> bundledFonts();

// Registers the bundled fonts with Qt for this process only (nothing is
// installed on the system). A family the system already provides is left to
// the system copy. Runs once; later calls do nothing. Needs a
// QGuiApplication. theme::terminalFont() and theme::uiFont() call it.
void loadBundledFonts();

} // namespace matute::client
