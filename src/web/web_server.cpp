// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "web/web_server.h"

#include "common/logging.h"
#include "web/assets.h"
#include "web/http_request.h"
#include "web/web_session.h"

#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>

namespace matute::web {

namespace {

// Sent with every response. The page loads nothing from anywhere else, runs
// no inline script, can't be framed, and talks only to its own server
// (the WebSocket included: 'self' covers ws/wss on the same host and port).
constexpr QByteArrayView kSecurityHeaders{
    "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; font-src 'self'; "
    "img-src 'self' data:; connect-src 'self'; manifest-src 'self'; base-uri 'none'; form-action 'none'; "
    "frame-ancestors 'none'\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "X-Frame-Options: DENY\r\n"
    "Referrer-Policy: no-referrer\r\n"
    "Cross-Origin-Opener-Policy: same-origin\r\n"
    "Cross-Origin-Resource-Policy: same-origin\r\n"
};

// Writes a whole response and closes the connection once it is sent.
void respond(QTcpSocket* socket, QByteArrayView status, QByteArrayView contentType, const QByteArray& body, bool withBody, QByteArrayView cache)
{
    QByteArray response;
    response.reserve(1024 + (withBody ? body.size() : 0));
    response += "HTTP/1.1 ";
    response += status;
    response += "\r\nContent-Type: ";
    response += contentType;
    response += "\r\nContent-Length: ";
    response += QByteArray::number(body.size());
    response += "\r\nCache-Control: ";
    response += cache;
    response += "\r\nConnection: close\r\n";
    response += kSecurityHeaders;
    response += "\r\n";

    if (withBody) {
        response += body;
    }

    // Bodies are never read: what a client keeps sending while the answer
    // goes out (up to kResponseTimeoutMs) is thrown away instead of piling
    // up in the socket's buffer. Read and dropped rather than left in the
    // kernel, where unread bytes would turn the close into a reset that can
    // cost the client its answer.
    socket->skip(socket->bytesAvailable());

    QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
        socket->skip(socket->bytesAvailable());
    });

    socket->write(response);
    socket->disconnectFromHost();
}

void respondError(QTcpSocket* socket, QByteArrayView status)
{
    respond(socket, status, "text/plain; charset=utf-8", status.toByteArray() + '\n', true, "no-store");
}

} // namespace

WebServer::WebServer(QString daemonSocketPath, QObject* parent)
    : QObject(parent)
    , m_daemonSocketPath(std::move(daemonSocketPath))
    , m_tcp(new QTcpServer(this))
    , m_webSockets(new QWebSocketServer(QStringLiteral("matute-web"), QWebSocketServer::NonSecureMode, this))
{
    // The WebSocket server never listens itself: it is handed the
    // connections whose request asks for the upgrade.
    m_webSockets->setHandshakeTimeout(kRequestTimeoutMs);
    m_webSockets->setMaxPendingConnections(kMaxSessions);
    connect(m_tcp, &QTcpServer::newConnection, this, &WebServer::onConnection);
    connect(m_webSockets, &QWebSocketServer::newConnection, this, &WebServer::onWebSocket);
}

WebServer::~WebServer() = default;

std::expected<quint16, QString> WebServer::listen(quint16 port)
{
    // Loopback only: nothing on the network reaches this without a proxy
    // the user set up on purpose.
    if (!m_tcp->listen(QHostAddress::LocalHost, port)) {
        return std::unexpected(QStringLiteral("cannot listen on 127.0.0.1:%1: %2").arg(port).arg(m_tcp->errorString()));
    }

    return m_tcp->serverPort();
}

void WebServer::onConnection()
{
    while (QTcpSocket* socket = m_tcp->nextPendingConnection()) {
        if (m_connections >= kMaxConnections) {
            socket->abort();
            socket->deleteLater();
            continue;
        }

        // Deleted with the socket, or when the connection becomes a
        // WebSocket, which ends everything set up here in one go.
        auto* request = new QObject(socket);

        // Counted while it is a request; WebSockets have their own limit.
        ++m_connections;

        connect(request, &QObject::destroyed, this, [this] {
            --m_connections;
        });

        auto* timer = new QTimer(request);
        timer->setSingleShot(true);
        timer->start(kRequestTimeoutMs);

        connect(timer, &QTimer::timeout, request, [socket] {
            socket->abort();
        });

        connect(socket, &QTcpSocket::disconnected, request, [socket] {
            socket->deleteLater();
        });

        connect(socket, &QTcpSocket::readyRead, request, [this, socket, request] {
            onReadable(socket, request);
        });

        if (socket->bytesAvailable() > 0) {
            onReadable(socket, request);
        }
    }
}

void WebServer::onReadable(QTcpSocket* socket, QObject* request)
{
    // Looked at without taking it off the socket: the WebSocket server
    // reads an upgrade request itself.
    const QByteArray received = socket->peek(kMaxHeadBytes);
    const qsizetype length = headLength(received);

    // From here on (answered or still waiting), new bytes change nothing
    // unless the head is still incomplete.
    if (length < 0) {
        if (received.size() >= kMaxHeadBytes) {
            disconnect(socket, &QTcpSocket::readyRead, request, nullptr);
            respondError(socket, "431 Request Header Fields Too Large");
        }

        return;
    }

    disconnect(socket, &QTcpSocket::readyRead, request, nullptr);
    const auto head = parseRequestHead(QByteArrayView(received).first(length));

    if (!head) {
        qCDebug(lcWeb) << "bad request:" << head.error();
        respondError(socket, "400 Bad Request");
        return;
    }

    if (isWebSocketUpgrade(*head)) {
        if (head->path != "/ws" || !sameOrigin(*head)) {
            qCInfo(lcWeb) << "refused a WebSocket for" << head->path << "from origin" << head->header("origin");
            respondError(socket, "403 Forbidden");
        } else if (m_sessions >= kMaxSessions) {
            respondError(socket, "503 Service Unavailable");
        } else {
            // Ours no longer: the WebSocket server owns the socket from here.
            delete request;
            m_webSockets->handleConnection(socket);
        }

        return;
    }

    // The request's timer now bounds how long the answer may take.
    if (auto* timer = request->findChild<QTimer*>()) {
        timer->start(kResponseTimeoutMs);
    }

    serve(socket, *head);
}

void WebServer::serve(QTcpSocket* socket, const RequestHead& head)
{
    const bool isHead = head.method == "HEAD";

    if (head.method != "GET" && !isHead) {
        respondError(socket, "405 Method Not Allowed");
        return;
    }

    const auto asset = findAsset(head.path);

    if (!asset) {
        respondError(socket, "404 Not Found");
        return;
    }

    // The page and its script change with every build; "no-cache" makes
    // the browser ask each time, so an updated Matute never runs an old page.
    respond(socket, "200 OK", asset->contentType, asset->body, !isHead, asset->cacheable ? "private, max-age=86400" : "no-cache");
}

void WebServer::onWebSocket()
{
    while (QWebSocket* socket = m_webSockets->nextPendingConnection()) {
        // Checked again: requests that came in together were each let
        // through (onReadable) before any of them counted as a session.
        if (m_sessions >= kMaxSessions) {
            socket->abort();
            socket->deleteLater();
            continue;
        }

        ++m_sessions;
        auto* session = new WebSession(socket, m_daemonSocketPath, this);
        qCInfo(lcWeb) << "browser connected," << m_sessions << "attached";

        connect(session, &WebSession::finished, this, [this](WebSession* finished) {
            --m_sessions;
            qCInfo(lcWeb) << "browser disconnected," << m_sessions << "attached";
            finished->deleteLater();
        });
    }
}

} // namespace matute::web
