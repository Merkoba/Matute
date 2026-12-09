// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/rpc_client.h"

#include "build_info.h"
#include "protocol/messages.h"

#include <QFileInfo>
#include <QLocalSocket>

#include <algorithm>

namespace matute::ctl {

RpcClient::RpcClient()
    : m_socket(std::make_unique<QLocalSocket>())
{
    m_clock.start();
}

RpcClient::RpcClient(RpcClient&&) noexcept = default;
RpcClient& RpcClient::operator=(RpcClient&&) noexcept = default;
RpcClient::~RpcClient() = default;

std::expected<RpcClient, CallError> RpcClient::connect(const QString& socketPath, int timeoutMs)
{
    if (!QFileInfo::exists(socketPath)) {
        return std::unexpected(CallError{QStringLiteral("no daemon socket at %1").arg(socketPath), {}, {}});
    }

    RpcClient client;
    client.m_deadlineMs = timeoutMs;
    client.m_socket->connectToServer(socketPath);

    if (!client.m_socket->waitForConnected(client.remainingMs())) {
        return std::unexpected(CallError{QStringLiteral("cannot connect to %1: %2").arg(socketPath, client.m_socket->errorString()), {}, {}});
    }

    auto hello = client.call(
        protocol::method::kHello,
        QJsonObject{
            {QStringLiteral("protocol_version"), protocol::kProtocolVersion},
            {QStringLiteral("client"), QStringLiteral("ctl")},
            {QStringLiteral("client_version"), QStringLiteral(MATUTE_VERSION)},
        }
    );

    if (!hello) {
        return std::unexpected(hello.error());
    }

    return client;
}

void RpcClient::extendDeadline(int ms)
{
    m_deadlineMs = m_clock.elapsed() + ms;
}

int RpcClient::remainingMs() const
{
    return static_cast<int>(std::max<qint64>(0, m_deadlineMs - m_clock.elapsed()));
}

std::expected<QJsonValue, CallError> RpcClient::call(QAnyStringView method, const QJsonObject& params)
{
    const protocol::RpcId id = m_nextId++;
    auto frame = protocol::encodeFrame(protocol::FrameKind::Json, protocol::encodeRequest(id, method, params));

    if (!frame) {
        return std::unexpected(CallError{QStringLiteral("request too large"), {}, {}});
    }

    m_socket->write(*frame);

    while (m_socket->bytesToWrite() > 0) {
        if (!m_socket->waitForBytesWritten(remainingMs())) {
            return std::unexpected(CallError{QStringLiteral("timed out sending to the daemon"), {}, {}});
        }
    }

    for (;;) {
        // Drain complete frames already received before waiting for more.
        for (;;) {
            auto next = m_decoder.next();

            if (!next) {
                return std::unexpected(CallError{protocol::describe(next.error()), {}, {}});
            }

            if (!*next) {
                break;
            }

            if ((*next)->kind != protocol::FrameKind::Json) {
                continue;
            }

            auto message = protocol::parseMessage((*next)->payload);

            if (!message) {
                return std::unexpected(CallError{message.error(), {}, {}});
            }

            const auto* response = std::get_if<protocol::Response>(&*message);

            // Notifications and unrelated responses are skipped.
            if (response == nullptr || response->id != id) {
                continue;
            }

            if (!response->outcome) {
                const protocol::RpcError& error = response->outcome.error();
                return std::unexpected(CallError{error.message, error.code, error.data});
            }

            return *response->outcome;
        }

        if (m_socket->state() != QLocalSocket::ConnectedState && m_socket->bytesAvailable() == 0) {
            return std::unexpected(CallError{QStringLiteral("the daemon closed the connection"), {}, {}});
        }

        if (m_socket->bytesAvailable() == 0 && !m_socket->waitForReadyRead(remainingMs())) {
            return std::unexpected(CallError{QStringLiteral("timed out waiting for the daemon"), {}, {}});
        }

        m_decoder.feed(m_socket->read(qint64{64} * 1024));
    }
}

} // namespace matute::ctl
