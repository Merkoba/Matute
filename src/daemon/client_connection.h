// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/frame.h"
#include "protocol/rpc.h"

#include <QObject>

class QLocalSocket;

namespace matute::daemon {

// One accepted client socket: frames in, JSON-RPC messages out as signals.
// Any protocol violation closes the connection.
class ClientConnection : public QObject {
    Q_OBJECT

public:
    enum class Kind {
        Unknown,
        Gui,
        Ctl,
    };

    // Screen updates are skipped while more than this much output is queued.
    static constexpr qint64 kBackpressureHigh = qint64{4} * 1024 * 1024;

    // ...and resume once it drops below this.
    static constexpr qint64 kBackpressureLow = qint64{1024} * 1024;

    // Takes ownership of the socket (re-parents it).
    ClientConnection(QLocalSocket* socket, quint64 id, QObject* parent);

    [[nodiscard]] quint64 id() const { return m_id; }
    [[nodiscard]] bool greeted() const { return m_kind != Kind::Unknown; }
    [[nodiscard]] Kind kind() const { return m_kind; }
    void setKind(Kind kind) { m_kind = kind; }

    // True while the socket's write buffer is above the high-water mark.
    [[nodiscard]] bool congested() const;

    void sendResult(protocol::RpcId id, const QJsonValue& result);
    void sendError(protocol::RpcId id, const protocol::RpcError& error);
    void sendNotification(QAnyStringView method, const QJsonObject& params);

    // Sends a binary (kind 0x02) frame, e.g. a binary screen update.
    void sendBinary(const QByteArray& payload);

    // Flushes pending output, then closes the socket.
    void closeAfterFlush();

Q_SIGNALS:
    void requestReceived(matute::daemon::ClientConnection* connection, const matute::protocol::Request& request);
    void notificationReceived(matute::daemon::ClientConnection* connection, const matute::protocol::Notification& notification);

    // The write buffer fell below kBackpressureLow after being congested.
    void drained(matute::daemon::ClientConnection* connection);

    void closed(matute::daemon::ClientConnection* connection);

private:
    void onReadyRead();
    void onBytesWritten();
    void sendFrame(const QByteArray& json);
    void writeFrame(protocol::FrameKind kind, const QByteArray& payload);
    void fail(const QString& reason);

    QLocalSocket* m_socket;
    quint64 m_id;
    protocol::FrameDecoder m_decoder;
    Kind m_kind = Kind::Unknown;
    bool m_wasCongested = false;
    bool m_closing = false;
};

} // namespace matute::daemon
