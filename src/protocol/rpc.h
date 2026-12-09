// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QJsonObject>
#include <QJsonValue>
#include <QAnyStringView>
#include <QString>

#include <expected>
#include <variant>

namespace matute::protocol {

// JSON-RPC 2.0 envelope (docs/protocol.md §3).

using RpcId = qint64;

// Error codes: JSON-RPC standard ones plus Matute's application codes.
enum class ErrorCode : int {
    ParseError = -32700,
    InvalidRequest = -32600,
    MethodNotFound = -32601,
    InvalidParams = -32602,
    InternalError = -32603,
    VersionMismatch = -32001,
    NotHello = -32002,
    NoSuchPane = -32003,
    NoSuchTab = -32004,
    NotAttached = -32005,
    SpawnFailed = -32006,
};

struct RpcError {
    int code = 0;
    QString message;
    QJsonValue data;

    static RpcError make(ErrorCode code, QString message, QJsonValue data = {})
    {
        return RpcError{static_cast<int>(code), std::move(message), std::move(data)};
    }
};

struct Request {
    RpcId id = 0;
    QString method;
    QJsonObject params;
};

struct Notification {
    QString method;
    QJsonObject params;
};

struct Response {
    RpcId id = 0;

    // Holds the result on success, the error otherwise.
    std::expected<QJsonValue, RpcError> outcome;
};

using Message = std::variant<Request, Notification, Response>;

// Parses one JSON-RPC message. Rejects anything that is not a well-formed
// request, notification or response. Never throws, never crashes on bad input.
std::expected<Message, QString> parseMessage(QByteArrayView json);

QByteArray encodeRequest(RpcId id, QAnyStringView method, const QJsonObject& params);
QByteArray encodeNotification(QAnyStringView method, const QJsonObject& params);
QByteArray encodeResult(RpcId id, const QJsonValue& result);
QByteArray encodeError(RpcId id, const RpcError& error);

} // namespace matute::protocol
