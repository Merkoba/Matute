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

    // Everything but screen updates (results, layout, metadata) is queued
    // whatever the backpressure; a client that lets this much pile up
    // unread (stopped, hung) is dropped instead of growing the daemon.
    static constexpr qint64 kMaxQueuedBytes = qint64{64} * 1024 * 1024;

    // A connection that hasn't said hello by then is dropped (every client
    // sends it as soon as it connects).
    static constexpr int kHelloTimeoutMs = 5000;

    // closeAfterFlush() gives a peer this long to read what is left.
    static constexpr int kCloseTimeoutMs = 5000;

    // One turn of the event loop handles this client's messages for about
    // this long, then lets the PTYs and the other clients have theirs.
    static constexpr int kReadTurnMs = 5;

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

    // Flushes pending output, then closes the socket; drops it after
    // kCloseTimeoutMs if the peer doesn't read. Input is ignored from now on.
    void closeAfterFlush();

    // Closes the connection without flushing, on the next event-loop turn
    // (safe while the caller iterates over connections). Nothing more is
    // sent or handled from now on.
    void drop(const QString& reason);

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

    // drop() was called: nothing is written anymore.
    bool m_dropped = false;

    // onReadyRead() is queued to go on with messages left from its last turn.
    bool m_readQueued = false;
};

} // namespace matute::daemon
