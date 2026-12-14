// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/fonts.h"

#include <QFile>
#include <QFontDatabase>

#include <array>

namespace matute::client {

namespace {

// Static faces only: the terminal renderer asks for bold/italic by style and
// the UI uses three weights (Normal, Medium, DemiBold).
constexpr std::array kJetBrainsMonoFiles = {
    ":/fonts/JetBrainsMono-Regular.ttf",
    ":/fonts/JetBrainsMono-Bold.ttf",
    ":/fonts/JetBrainsMono-Italic.ttf",
    ":/fonts/JetBrainsMono-BoldItalic.ttf",
};

constexpr std::array kInterFiles = {
    ":/fonts/Inter-Regular.ttf",
    ":/fonts/Inter-Medium.ttf",
    ":/fonts/Inter-SemiBold.ttf",
};

constexpr std::array kSymbolsFiles = {":/fonts/SymbolsNerdFontMono-Regular.ttf"};

} // namespace

std::span<const BundledFont> bundledFonts()
{
    static const std::array fonts = {
        BundledFont{QStringLiteral("JetBrains Mono"), kJetBrainsMonoFiles},
        BundledFont{QStringLiteral("Inter"), kInterFiles},
        BundledFont{QStringLiteral("Symbols Nerd Font Mono"), kSymbolsFiles},
    };

    return fonts;
}

void loadBundledFonts()
{
    static bool loaded = false;

    if (loaded) {
        return;
    }

    loaded = true;

    for (const BundledFont& font : bundledFonts()) {
        // An installed copy wins: it may be newer, or patched by the user.
        if (QFontDatabase::hasFamily(font.family)) {
            continue;
        }

        for (const char* path : font.files) {
            QFile file(QString::fromLatin1(path));

            if (!file.open(QIODevice::ReadOnly) || QFontDatabase::addApplicationFontFromData(file.readAll()) < 0) {
                qWarning("could not load bundled font %s", path);
            }
        }
    }
}

} // namespace matute::client
