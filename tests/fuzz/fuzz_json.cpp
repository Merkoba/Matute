// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// Arbitrary bytes through the ordered JSON reader (it reads settings.json,
// which other programs write too) and the hook payload parser. Whatever
// parses must serialize, re-parse to the same value and serialize identically.

#include "ctl/hooks.h"
#include "ctl/json_document.h"

#include <QByteArrayView>

#include <cstddef>
#include <cstdint>
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const QByteArrayView input(data, static_cast<qsizetype>(size));

    static_cast<void>(matute::ctl::claudeHookReport(matute::ctl::parseClaudeHookPayload(input)));

    const auto value = matute::ctl::json::parse(input);

    if (!value) {
        return 0;
    }

    const QByteArray written = matute::ctl::json::serialize(*value);
    const auto again = matute::ctl::json::parse(written);

    if (!again || !(*again == *value) || matute::ctl::json::serialize(*again) != written) {
        std::abort();
    }

    return 0;
}
