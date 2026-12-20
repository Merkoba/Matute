// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/frame.h"
#include "protocol/rpc.h"

#include <QJsonObject>
#include <QLocalSocket>
#include <QString>

#include <deque>
#include <expected>
#include <functional>
#include <optional>

// A blocking protocol client for integration tests: speaks the framed
// JSON-RPC protocol over the daemon socket without an event loop, like a GUI
// (or matutectl) would. Notifications that arrive while waiting for a
// response are kept for later inspection.
class TestClient {
public:
    // Connects and sends hello as the given client kind ("gui" or "ctl").
    bool connect(const QString& socketPath, const QString& kind);

    // Sends a request and waits for its response; the error object on failure.
    std::expected<QJsonValue, QJsonObject> call(const QString& method, const QJsonObject& params, int timeoutMs = 5000);

    // Sends a notification and waits until it is written.
    void notify(const QString& method, const QJsonObject& params);

    // Waits for a notification with this method that satisfies predicate
    // (any, if null), consuming it and every notification before it.
    std::optional<QJsonObject> waitForNotification(
        const QString& method,
        const std::function<bool(const QJsonObject&)>& predicate = {},
        int timeoutMs = 5000
    );

    // Reads everything that arrives for timeoutMs, keeping the
    // notifications in pending().
    void receive(int timeoutMs);

    // Notifications received so far and not yet consumed.
    [[nodiscard]] const std::deque<matute::protocol::Notification>& pending() const { return m_pending; }

    void disconnect();

private:
    // Reads available frames, waiting up to timeoutMs for the first byte.
    // Returns the response with id if it arrived.
    std::optional<matute::protocol::Response> pump(int timeoutMs, std::optional<matute::protocol::RpcId> id);

    void send(const QByteArray& json);

    QLocalSocket m_socket;
    matute::protocol::FrameDecoder m_decoder;
    matute::protocol::RpcId m_nextId = 1;
    std::deque<matute::protocol::Notification> m_pending;
};
