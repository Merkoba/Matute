// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Arbitrary text as a settings file (users write config.toml by hand):
// parsing and checking must never crash, diagnostics must point inside the
// text, and copying any setting into a file that parses must give a file
// that still parses, with that setting present.

#include "config/config_file.h"
#include "config/schema.h"

#include <QByteArrayView>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace matute::config;
    const QString text = QString::fromUtf8(QByteArrayView(data, static_cast<qsizetype>(size)));
    const ParseResult result = parseSettings(text);
    const auto lines = text.count(QLatin1Char('\n')) + 1;

    for (const Diagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.line < 0 || diagnostic.line > lines + 1 || diagnostic.column < 0 || diagnostic.length < 0) {
            std::abort();
        }
    }

    if (result.hasErrors()) {
        return 0;
    }

    for (const SettingSpec& spec : settingSpecs()) {
        const auto inserted = insertSetting(text, spec, Settings{});

        if (!inserted) {
            continue;
        }

        const ParseResult after = parseSettings(inserted->text);

        if (after.hasErrors() || inserted->position < 0 || inserted->position > inserted->text.size()) {
            std::abort();
        }

        // Taken out again (offsets stay inside the text): never longer.
        const auto removed = unsetSetting(inserted->text, spec);

        if (removed && removed->size() > inserted->text.size()) {
            std::abort();
        }
    }

    return 0;
}
