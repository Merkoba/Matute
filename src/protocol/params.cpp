// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/params.h"

#include <QJsonValue>

#include <cmath>

namespace matute::protocol {

namespace {

QString keyName(QLatin1StringView key)
{
    return key.toString();
}

std::expected<std::int64_t, QString> toInteger(const QJsonValue& value, QLatin1StringView key, std::int64_t min, std::int64_t max)
{
    if (!value.isDouble()) {
        return std::unexpected(QStringLiteral("'%1' must be an integer").arg(keyName(key)));
    }

    const double number = value.toDouble();

    if (!std::isfinite(number) || std::trunc(number) != number) {
        return std::unexpected(QStringLiteral("'%1' must be an integer").arg(keyName(key)));
    }

    // Compare as doubles first so out-of-range values never hit an undefined conversion.
    if (number < static_cast<double>(min) || number > static_cast<double>(max)) {
        return std::unexpected(QStringLiteral("'%1' is out of range").arg(keyName(key)));
    }

    return static_cast<std::int64_t>(number);
}

} // namespace

std::expected<std::int64_t, QString> requireInt(
    const QJsonObject& params,
    QLatin1StringView key,
    std::int64_t min,
    std::int64_t max
)
{
    const QJsonValue value = params.value(key);

    if (value.isUndefined() || value.isNull()) {
        return std::unexpected(QStringLiteral("missing '%1'").arg(keyName(key)));
    }

    return toInteger(value, key, min, max);
}

std::expected<std::optional<std::int64_t>, QString> optionalInt(
    const QJsonObject& params,
    QLatin1StringView key,
    std::int64_t min,
    std::int64_t max
)
{
    const QJsonValue value = params.value(key);

    if (value.isUndefined() || value.isNull()) {
        return std::nullopt;
    }

    auto number = toInteger(value, key, min, max);

    if (!number) {
        return std::unexpected(number.error());
    }

    return *number;
}

std::expected<std::uint64_t, QString> requireId(const QJsonObject& params, QLatin1StringView key)
{
    auto number = requireInt(params, key, 1, kMaxSafeInteger);

    if (!number) {
        return std::unexpected(number.error());
    }

    return static_cast<std::uint64_t>(*number);
}

std::expected<std::optional<std::uint64_t>, QString> optionalId(const QJsonObject& params, QLatin1StringView key)
{
    auto number = optionalInt(params, key, 1, kMaxSafeInteger);

    if (!number) {
        return std::unexpected(number.error());
    }

    if (!*number) {
        return std::nullopt;
    }

    return static_cast<std::uint64_t>(**number);
}

std::expected<QString, QString> requireString(const QJsonObject& params, QLatin1StringView key, qsizetype maxLength)
{
    const QJsonValue value = params.value(key);

    if (!value.isString()) {
        return std::unexpected(QStringLiteral("'%1' must be a string").arg(keyName(key)));
    }

    QString text = value.toString();

    if (text.size() > maxLength) {
        return std::unexpected(QStringLiteral("'%1' is too long").arg(keyName(key)));
    }

    return text;
}

std::expected<std::optional<QString>, QString> optionalString(
    const QJsonObject& params,
    QLatin1StringView key,
    qsizetype maxLength
)
{
    const QJsonValue value = params.value(key);

    if (value.isUndefined() || value.isNull()) {
        return std::nullopt;
    }

    auto text = requireString(params, key, maxLength);

    if (!text) {
        return std::unexpected(text.error());
    }

    return *text;
}

std::expected<std::optional<bool>, QString> optionalBool(const QJsonObject& params, QLatin1StringView key)
{
    const QJsonValue value = params.value(key);

    if (value.isUndefined() || value.isNull()) {
        return std::nullopt;
    }

    if (!value.isBool()) {
        return std::unexpected(QStringLiteral("'%1' must be a boolean").arg(keyName(key)));
    }

    return value.toBool();
}

std::expected<bool, QString> optionalBool(const QJsonObject& params, QLatin1StringView key, bool fallback)
{
    return optionalBool(params, key).transform([fallback](std::optional<bool> value) {
        return value.value_or(fallback);
    });
}

} // namespace matute::protocol
