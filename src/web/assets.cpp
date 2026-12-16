// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "web/assets.h"

#include <QFile>

#include <array>

namespace matute::web {

namespace {

struct Entry {
    QByteArrayView path;
    QLatin1StringView resource;
    QByteArrayView contentType;
    bool cacheable = false;
};

constexpr QByteArrayView kFont{"font/ttf"};

// Every path the server answers. The fonts are the GUI's (resources/fonts).
constexpr std::array kEntries = {
    Entry{"/", QLatin1StringView(":/web/index.html"), "text/html; charset=utf-8"},
    Entry{"/app.css", QLatin1StringView(":/web/app.css"), "text/css; charset=utf-8"},
    Entry{"/app.js", QLatin1StringView(":/web/app.js"), "text/javascript; charset=utf-8"},
    Entry{"/icon.svg", QLatin1StringView(":/web/icon.svg"), "image/svg+xml"},
    Entry{"/fonts/mono-regular.ttf", QLatin1StringView(":/web-fonts/JetBrainsMono-Regular.ttf"), kFont, true},
    Entry{"/fonts/mono-bold.ttf", QLatin1StringView(":/web-fonts/JetBrainsMono-Bold.ttf"), kFont, true},
    Entry{"/fonts/mono-italic.ttf", QLatin1StringView(":/web-fonts/JetBrainsMono-Italic.ttf"), kFont, true},
    Entry{"/fonts/mono-bold-italic.ttf", QLatin1StringView(":/web-fonts/JetBrainsMono-BoldItalic.ttf"), kFont, true},
    Entry{"/fonts/symbols.ttf", QLatin1StringView(":/web-fonts/SymbolsNerdFontMono-Regular.ttf"), kFont, true},
    Entry{"/fonts/ui-regular.ttf", QLatin1StringView(":/web-fonts/Inter-Regular.ttf"), kFont, true},
    Entry{"/fonts/ui-medium.ttf", QLatin1StringView(":/web-fonts/Inter-Medium.ttf"), kFont, true},
    Entry{"/fonts/ui-semibold.ttf", QLatin1StringView(":/web-fonts/Inter-SemiBold.ttf"), kFont, true},
};

} // namespace

std::optional<Asset> findAsset(QByteArrayView path)
{
    for (const Entry& entry : kEntries) {
        if (entry.path != path) {
            continue;
        }

        QFile file{QString(entry.resource)};

        if (!file.open(QIODevice::ReadOnly)) {
            return std::nullopt;
        }

        return Asset{file.readAll(), entry.contentType, entry.cacheable};
    }

    return std::nullopt;
}

} // namespace matute::web
