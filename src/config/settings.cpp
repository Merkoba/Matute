// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/settings.h"

namespace matute::config {

std::optional<Rgba> parseColor(QStringView text)
{
    if (!text.startsWith(QLatin1Char('#')) || (text.size() != 7 && text.size() != 9)) {
        return std::nullopt;
    }

    const QStringView digits = text.mid(1);

    // toUInt would accept a sign or "0x"; only hex digits are allowed.
    for (const QChar c : digits) {
        if (!c.isDigit() && (c.toLower() < QLatin1Char('a') || c.toLower() > QLatin1Char('f'))) {
            return std::nullopt;
        }
    }

    bool ok = false;
    const std::uint32_t value = digits.toUInt(&ok, 16);

    if (!ok) {
        return std::nullopt;
    }

    // #rrggbb is opaque; #rrggbbaa moves the alpha byte to the top.
    if (digits.size() == 6) {
        return 0xFF000000U | value;
    }

    return ((value & 0xFFU) << 24U) | (value >> 8U);
}

QString formatColor(Rgba color)
{
    const std::uint32_t rgb = color & 0xFFFFFFU;
    const std::uint32_t alpha = color >> 24U;

    if (alpha == 0xFFU) {
        return QStringLiteral("#%1").arg(rgb, 6, 16, QLatin1Char('0'));
    }

    return QStringLiteral("#%1%2").arg(rgb, 6, 16, QLatin1Char('0')).arg(alpha, 2, 16, QLatin1Char('0'));
}

std::vector<QKeyCombination> Settings::keysFor(Action action) const
{
    const auto found = keyBindings.find(action);
    return found != keyBindings.end() ? found->second : defaultKeys(action);
}

} // namespace matute::config
