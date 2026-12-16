// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QObject>
#include <QString>

#include <expected>

class QTcpServer;
class QTcpSocket;
class QWebSocketServer;

namespace matute::web {

struct RequestHead;
class WebSession;

// matute-web's listener (docs/web.md): plain HTTP on the loopback interface
// only. It serves the web client's files and turns a WebSocket request for
// /ws into a WebSession. Reaching it from another device is left to
// something that authenticates and encrypts, such as `tailscale serve`.
class WebServer : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(WebServer)

public:
    // Requests in progress at a time.
    static constexpr int kMaxConnections = 64;

    // Browsers attached at a time.
    static constexpr int kMaxSessions = 16;

    // A connection has this long to send its request...
    static constexpr int kRequestTimeoutMs = 10'000;

    // ...and this long to take the answer (the icon font is 2.6 MB).
    static constexpr int kResponseTimeoutMs = 120'000;

    explicit WebServer(QString daemonSocketPath, QObject* parent = nullptr);
    ~WebServer() override;

    // Listens on 127.0.0.1; port 0 picks a free one. Returns the port.
    std::expected<quint16, QString> listen(quint16 port);

private:
    void onConnection();

    // Looks at what a connection has sent so far and, once its request
    // head is complete, answers it or hands it to the WebSocket server.
    // `request` owns what belongs to the request phase (timer, connections).
    void onReadable(QTcpSocket* socket, QObject* request);

    void serve(QTcpSocket* socket, const RequestHead& head);
    void onWebSocket();

    QString m_daemonSocketPath;
    QTcpServer* m_tcp;
    QWebSocketServer* m_webSockets;
    int m_connections = 0;
    int m_sessions = 0;
};

} // namespace matute::web
