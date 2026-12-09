// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/rpc.h"

#include <QJsonDocument>
#include <QJsonParseError>

#include <cmath>

namespace matute::protocol {

namespace {

// Largest integer a JSON number (double) represents exactly.
constexpr double kMaxSafeInteger = 9007199254740991.0;

// Reads an integer id; JSON numbers are doubles, so check integrality and range.
std::expected<RpcId, QString> readId(const QJsonValue& value)
{
    if (!value.isDouble()) {
        return std::unexpected(QStringLiteral("id must be an integer"));
    }

    const double number = value.toDouble();

    if (!std::isfinite(number) || std::trunc(number) != number || std::fabs(number) > kMaxSafeInteger) {
        return std::unexpected(QStringLiteral("id must be an integer"));
    }

    return static_cast<RpcId>(number);
}

QByteArray serialize(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

} // namespace

std::expected<Message, QString> parseMessage(QByteArrayView json)
{
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(json.toByteArray(), &parseError);

    if (parseError.error != QJsonParseError::NoError) {
        return std::unexpected(QStringLiteral("invalid JSON: %1").arg(parseError.errorString()));
    }

    if (!document.isObject()) {
        return std::unexpected(QStringLiteral("message must be a JSON object"));
    }

    const QJsonObject object = document.object();

    if (object.value(QLatin1String("jsonrpc")).toString() != QLatin1String("2.0")) {
        return std::unexpected(QStringLiteral("missing jsonrpc \"2.0\""));
    }

    const QJsonValue method = object.value(QLatin1String("method"));
    const QJsonValue id = object.value(QLatin1String("id"));

    if (method.isString()) {
        const QJsonValue params = object.value(QLatin1String("params"));

        if (!params.isUndefined() && !params.isObject()) {
            return std::unexpected(QStringLiteral("params must be an object"));
        }

        if (method.toString().isEmpty()) {
            return std::unexpected(QStringLiteral("method must not be empty"));
        }

        if (id.isUndefined()) {
            return Notification{method.toString(), params.toObject()};
        }

        auto parsedId = readId(id);

        if (!parsedId) {
            return std::unexpected(parsedId.error());
        }

        return Request{*parsedId, method.toString(), params.toObject()};
    }

    if (!method.isUndefined()) {
        return std::unexpected(QStringLiteral("method must be a string"));
    }

    auto parsedId = readId(id);

    if (!parsedId) {
        return std::unexpected(parsedId.error());
    }

    const QJsonValue error = object.value(QLatin1String("error"));

    if (error.isObject()) {
        const QJsonObject errorObject = error.toObject();
        const QJsonValue code = errorObject.value(QLatin1String("code"));

        if (!code.isDouble()) {
            return std::unexpected(QStringLiteral("error.code must be a number"));
        }

        RpcError rpcError;
        rpcError.code = code.toInt();
        rpcError.message = errorObject.value(QLatin1String("message")).toString();
        rpcError.data = errorObject.value(QLatin1String("data"));
        return Response{*parsedId, std::unexpected(std::move(rpcError))};
    }

    if (!object.contains(QLatin1String("result"))) {
        return std::unexpected(QStringLiteral("response needs result or error"));
    }

    return Response{*parsedId, object.value(QLatin1String("result"))};
}

QByteArray encodeRequest(RpcId id, QAnyStringView method, const QJsonObject& params)
{
    return serialize(QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("method"), method.toString()},
        {QStringLiteral("params"), params},
    });
}

QByteArray encodeNotification(QAnyStringView method, const QJsonObject& params)
{
    return serialize(QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("method"), method.toString()},
        {QStringLiteral("params"), params},
    });
}

QByteArray encodeResult(RpcId id, const QJsonValue& result)
{
    return serialize(QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("result"), result},
    });
}

QByteArray encodeError(RpcId id, const RpcError& error)
{
    QJsonObject errorObject{
        {QStringLiteral("code"), error.code},
        {QStringLiteral("message"), error.message},
    };

    if (!error.data.isUndefined() && !error.data.isNull()) {
        errorObject.insert(QStringLiteral("data"), error.data);
    }

    return serialize(QJsonObject{
        {QStringLiteral("jsonrpc"), QStringLiteral("2.0")},
        {QStringLiteral("id"), id},
        {QStringLiteral("error"), errorObject},
    });
}

} // namespace matute::protocol
