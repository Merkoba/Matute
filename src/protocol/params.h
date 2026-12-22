// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QJsonObject>
#include <QLatin1StringView>
#include <QString>

#include <cstdint>
#include <expected>
#include <optional>

namespace matute::protocol {

// Largest integer a JSON number (a double) holds exactly: 2^53 - 1.
inline constexpr std::int64_t kMaxSafeInteger = 9007199254740991;

// Validated readers for JSON-RPC params. Every value that comes off the socket
// goes through one of these, so type and range checks live in one place. Errors
// are human-readable and end up in an InvalidParams response.

// Integer in [min, max]. JSON numbers are doubles, so non-integral values fail.
std::expected<std::int64_t, QString> requireInt(
    const QJsonObject& params,
    QLatin1StringView key,
    std::int64_t min,
    std::int64_t max
);

// Like requireInt, but a missing (or null) key yields std::nullopt.
std::expected<std::optional<std::int64_t>, QString> optionalInt(
    const QJsonObject& params,
    QLatin1StringView key,
    std::int64_t min,
    std::int64_t max
);

// A positive object id (pane, tab, node): 1 .. 2^53-1.
std::expected<std::uint64_t, QString> requireId(const QJsonObject& params, QLatin1StringView key);
std::expected<std::optional<std::uint64_t>, QString> optionalId(const QJsonObject& params, QLatin1StringView key);

// String of at most maxLength UTF-16 code units.
std::expected<QString, QString> requireString(const QJsonObject& params, QLatin1StringView key, qsizetype maxLength);

std::expected<std::optional<QString>, QString> optionalString(
    const QJsonObject& params,
    QLatin1StringView key,
    qsizetype maxLength
);

// A boolean; a missing (or null) key yields std::nullopt.
std::expected<std::optional<bool>, QString> optionalBool(const QJsonObject& params, QLatin1StringView key);

// Like the above, but a missing (or null) key yields `fallback`.
std::expected<bool, QString> optionalBool(const QJsonObject& params, QLatin1StringView key, bool fallback);

} // namespace matute::protocol
