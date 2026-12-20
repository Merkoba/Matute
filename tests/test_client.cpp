// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "test_client.h"

#include "protocol/messages.h"

#include <QDeadlineTimer>

using namespace matute::protocol;

bool TestClient::connect(const QString& socketPath, const QString& kind)
{
    m_socket.connectToServer(socketPath);

    if (!m_socket.waitForConnected(5000)) {
        return false;
    }

    const QJsonObject hello{
        {QStringLiteral("protocol_version"), kProtocolVersion},
        {QStringLiteral("client"), kind},
        {QStringLiteral("client_version"), QStringLiteral("test")},
    };

    return call(QStringLiteral("hello"), hello).has_value();
}

std::expected<QJsonValue, QJsonObject> TestClient::call(const QString& method, const QJsonObject& params, int timeoutMs)
{
    const RpcId id = m_nextId++;
    send(encodeRequest(id, method, params));
    QDeadlineTimer deadline(timeoutMs);

    while (!deadline.hasExpired()) {
        auto response = pump(static_cast<int>(deadline.remainingTime()), id);

        if (!response) {
            continue;
        }

        if (response->outcome) {
            return *response->outcome;
        }

        return std::unexpected(QJsonObject{
            {QStringLiteral("code"), response->outcome.error().code},
            {QStringLiteral("message"), response->outcome.error().message},
        });
    }

    return std::unexpected(QJsonObject{{QStringLiteral("message"), QStringLiteral("timeout")}});
}

void TestClient::notify(const QString& method, const QJsonObject& params)
{
    send(encodeNotification(method, params));
}

std::optional<QJsonObject> TestClient::waitForNotification(
    const QString& method,
    const std::function<bool(const QJsonObject&)>& predicate,
    int timeoutMs
)
{
    QDeadlineTimer deadline(timeoutMs);

    for (;;) {
        while (!m_pending.empty()) {
            Notification notification = std::move(m_pending.front());
            m_pending.pop_front();

            if (notification.method == method && (!predicate || predicate(notification.params))) {
                return notification.params;
            }
        }

        if (deadline.hasExpired()) {
            return std::nullopt;
        }

        pump(static_cast<int>(std::max<qint64>(deadline.remainingTime(), 1)), std::nullopt);
    }
}

void TestClient::receive(int timeoutMs)
{
    QDeadlineTimer deadline(timeoutMs);

    while (!deadline.hasExpired()) {
        pump(static_cast<int>(std::max<qint64>(deadline.remainingTime(), 1)), std::nullopt);
    }
}

void TestClient::disconnect()
{
    m_socket.disconnectFromServer();
}

std::optional<Response> TestClient::pump(int timeoutMs, std::optional<RpcId> id)
{
    if (m_socket.bytesAvailable() == 0 && !m_socket.waitForReadyRead(timeoutMs)) {
        return std::nullopt;
    }

    m_decoder.feed(m_socket.readAll());
    std::optional<Response> wanted;

    for (;;) {
        auto frame = m_decoder.next();

        if (!frame || !*frame) {
            break;
        }

        auto message = parseMessage((*frame)->payload);

        if (!message) {
            continue;
        }

        if (auto* notification = std::get_if<Notification>(&*message)) {
            m_pending.push_back(std::move(*notification));
        } else if (auto* response = std::get_if<Response>(&*message); response != nullptr && id && response->id == *id) {
            wanted = std::move(*response);
        }
    }

    return wanted;
}

void TestClient::send(const QByteArray& json)
{
    auto frame = encodeFrame(FrameKind::Json, json);

    if (frame) {
        m_socket.write(*frame);
        m_socket.waitForBytesWritten(5000);
    }
}
