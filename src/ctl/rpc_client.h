// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/frame.h"
#include "protocol/rpc.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <expected>
#include <memory>
#include <optional>

class QLocalSocket;

namespace matute::ctl {

struct CallError {
    QString message;

    // Set when the daemon answered with a JSON-RPC error.
    std::optional<int> code;
    QJsonValue data;
};

// Blocking JSON-RPC client for matutectl: short waitFor* calls with a deadline,
// no event loop. Every call shares the deadline given to connect().
class RpcClient {
public:
    // Connects and performs the hello handshake within timeoutMs.
    static std::expected<RpcClient, CallError> connect(const QString& socketPath, int timeoutMs);

    RpcClient(const RpcClient&) = delete;
    RpcClient& operator=(const RpcClient&) = delete;
    RpcClient(RpcClient&&) noexcept;
    RpcClient& operator=(RpcClient&&) noexcept;
    ~RpcClient();

    // Sends a request and waits for its response (until the deadline).
    std::expected<QJsonValue, CallError> call(QAnyStringView method, const QJsonObject& params);

    // Extends the deadline by ms from now.
    void extendDeadline(int ms);

private:
    RpcClient();
    [[nodiscard]] int remainingMs() const;

    std::unique_ptr<QLocalSocket> m_socket;
    protocol::FrameDecoder m_decoder;
    QElapsedTimer m_clock;
    qint64 m_deadlineMs = 0;
    protocol::RpcId m_nextId = 1;
};

} // namespace matute::ctl
