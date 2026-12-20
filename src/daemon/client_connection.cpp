// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/client_connection.h"

#include "common/logging.h"

#include <QElapsedTimer>
#include <QLocalSocket>
#include <QTimer>

namespace matute::daemon {

namespace {

// Read in bounded chunks so the decoder never holds more than one frame plus a chunk.
constexpr qint64 kReadChunk = qint64{64} * 1024;

} // namespace

ClientConnection::ClientConnection(QLocalSocket* socket, quint64 id, QObject* parent)
    : QObject(parent)
    , m_socket(socket)
    , m_id(id)
{
    m_socket->setParent(this);
    connect(m_socket, &QLocalSocket::readyRead, this, &ClientConnection::onReadyRead);
    connect(m_socket, &QLocalSocket::bytesWritten, this, &ClientConnection::onBytesWritten);

    connect(m_socket, &QLocalSocket::disconnected, this, [this] {
        Q_EMIT closed(this);
    });

    // A stuck or leaked client that never says hello doesn't keep its
    // connection (and up to a frame of input) for good.
    QTimer::singleShot(kHelloTimeoutMs, this, [this] {
        // Its hello may be waiting in the socket, behind this timer.
        onReadyRead();

        if (!greeted() && !m_closing) {
            drop(QStringLiteral("no hello"));
        }
    });
}

bool ClientConnection::congested() const
{
    return m_socket->bytesToWrite() > kBackpressureHigh;
}

void ClientConnection::sendResult(protocol::RpcId id, const QJsonValue& result)
{
    const QByteArray json = protocol::encodeResult(id, result);

    // Too large for one frame (e.g. copying a huge selection): answer with an
    // error rather than dropping it, so the caller isn't left waiting.
    if (static_cast<std::size_t>(json.size()) + 1 > protocol::kMaxFrameSize) {
        sendError(id, protocol::RpcError::make(protocol::ErrorCode::InternalError, QStringLiteral("result too large")));
        return;
    }

    sendFrame(json);
}

void ClientConnection::sendError(protocol::RpcId id, const protocol::RpcError& error)
{
    sendFrame(protocol::encodeError(id, error));
}

void ClientConnection::sendNotification(QAnyStringView method, const QJsonObject& params)
{
    sendFrame(protocol::encodeNotification(method, params));
}

void ClientConnection::closeAfterFlush()
{
    if (m_closing) {
        return;
    }

    m_closing = true;

    if (m_socket->bytesToWrite() == 0) {
        m_socket->disconnectFromServer();
    }

    // A peer that never reads would keep the connection, and what is
    // queued for it, forever.
    QTimer::singleShot(kCloseTimeoutMs, this, [this] {
        if (m_socket->state() != QLocalSocket::UnconnectedState) {
            qCWarning(lcIpc) << "client" << m_id << "didn't read its last messages in time, dropping it";
            m_socket->abort();
        }
    });
}

void ClientConnection::drop(const QString& reason)
{
    if (m_dropped) {
        return;
    }

    qCWarning(lcIpc) << "client" << m_id << "dropped:" << reason;
    m_dropped = true;
    m_closing = true;

    // Not now: aborting emits closed() at once, and the caller may be in the
    // middle of a loop over the clients (notifyAttached) that closed() edits.
    QMetaObject::invokeMethod(
        this,
        [this] {
            m_socket->abort();
        },
        Qt::QueuedConnection
    );
}

void ClientConnection::sendFrame(const QByteArray& json)
{
    writeFrame(protocol::FrameKind::Json, json);
}

void ClientConnection::sendBinary(const QByteArray& payload)
{
    writeFrame(protocol::FrameKind::Binary, payload);
}

void ClientConnection::writeFrame(protocol::FrameKind kind, const QByteArray& payload)
{
    if (m_dropped || m_socket->state() != QLocalSocket::ConnectedState) {
        return;
    }

    auto frame = protocol::encodeFrame(kind, payload);

    if (!frame) {
        qCWarning(lcIpc) << "client" << m_id << "outgoing message too large, dropped";
        return;
    }

    if (m_socket->bytesToWrite() + frame->size() > kMaxQueuedBytes) {
        drop(QStringLiteral("more than %1 bytes queued and not read").arg(kMaxQueuedBytes));
        return;
    }

    m_socket->write(*frame);

    if (congested()) {
        m_wasCongested = true;
    }
}

void ClientConnection::onReadyRead()
{
    m_readQueued = false;

    // A closing connection takes nothing more: what it still sends is thrown
    // away instead of piling up in the socket's read buffer.
    if (m_closing || m_socket->state() != QLocalSocket::ConnectedState) {
        m_socket->skip(m_socket->bytesAvailable());
        return;
    }

    QElapsedTimer turn;
    turn.start();

    for (;;) {
        auto frame = m_decoder.next();

        if (!frame) {
            fail(protocol::describe(frame.error()));
            return;
        }

        if (!*frame) {
            const QByteArray chunk = m_socket->bytesAvailable() > 0 ? m_socket->read(kReadChunk) : QByteArray();

            if (chunk.isEmpty()) {
                return;
            }

            m_decoder.feed(chunk);
            continue;
        }

        if ((*frame)->kind != protocol::FrameKind::Json) {
            fail(QStringLiteral("unexpected binary frame"));
            return;
        }

        auto message = protocol::parseMessage((*frame)->payload);

        if (!message) {
            fail(message.error());
            return;
        }

        if (const auto* request = std::get_if<protocol::Request>(&*message)) {
            Q_EMIT requestReceived(this, *request);
        } else if (const auto* notification = std::get_if<protocol::Notification>(&*message)) {
            Q_EMIT notificationReceived(this, *notification);
        }

        // Responses from clients are not expected; ignore them.

        if (m_closing) {
            return;
        }

        // A client sending requests as fast as it can (each of which may
        // read a whole scrollback) must not keep the loop from the PTYs and
        // the other clients: the rest waits for the next turn. readyRead
        // only comes for new bytes, so the next turn is queued here.
        if (turn.elapsed() >= kReadTurnMs) {
            if (!m_readQueued) {
                m_readQueued = true;
                QMetaObject::invokeMethod(this, &ClientConnection::onReadyRead, Qt::QueuedConnection);
            }

            return;
        }
    }
}

void ClientConnection::onBytesWritten()
{
    if (m_closing && m_socket->bytesToWrite() == 0) {
        m_socket->disconnectFromServer();
        return;
    }

    if (m_wasCongested && m_socket->bytesToWrite() < kBackpressureLow) {
        m_wasCongested = false;
        Q_EMIT drained(this);
    }
}

void ClientConnection::fail(const QString& reason)
{
    qCWarning(lcIpc) << "client" << m_id << "protocol error:" << reason;
    m_closing = true;
    m_socket->abort();
}

} // namespace matute::daemon
