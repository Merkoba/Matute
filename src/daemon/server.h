// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "daemon/client_connection.h"
#include "daemon/session.h"
#include "protocol/layout.h"
#include "protocol/rpc.h"

#include <QHash>
#include <QObject>
#include <QPointer>

#include <expected>
#include <functional>
#include <map>
#include <optional>

class QLocalServer;
class QTimer;

namespace matute::daemon {

class ScreenFlusher;
class SessionStore;
struct SessionSettings;

// Accepts clients on the Unix socket, answers requests against the Session and
// pushes notifications to the attached GUI (docs/protocol.md).
class Server : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Server)

public:
    // `store` (optional, not owned, must outlive the server) saves and
    // restores the session's tabs when the GUI's settings ask for it.
    explicit Server(Session& session, SessionStore* store = nullptr, QObject* parent = nullptr);
    ~Server() override;

    // Removes a stale socket file, listens, and restricts it to mode 0600.
    std::expected<void, QString> listen(const QString& path);

    // Kills every session (SIGHUP, then SIGKILL after a grace period), tells
    // the attached client, and emits finished() when done.
    void shutdown();

Q_SIGNALS:
    // Shutdown finished; the daemon should exit.
    void finished();

private:
    using Result = std::expected<QJsonValue, protocol::RpcError>;
    using Handler = std::function<Result(ClientConnection&, const QJsonObject&)>;
    using NotificationHandler = std::function<void(ClientConnection&, const QJsonObject&)>;

    void registerHandlers();
    void onNewConnection();
    void onRequest(ClientConnection* connection, const protocol::Request& request);
    void onNotification(ClientConnection* connection, const protocol::Notification& notification);
    void onClosed(ClientConnection* connection);

    // Theme, shell, scrollback and session saving from session.attach /
    // session.configure. True if the panes look different now (colors, cursor shape).
    bool applySessionSettings(const SessionSettings& settings);

    // Request handlers (one per method, see registerHandlers()).
    Result handleHello(ClientConnection& connection, const QJsonObject& params);
    Result handleAttach(ClientConnection& connection, const QJsonObject& params);
    Result handleList(const QJsonObject& params);
    Result handleTabCreate(const QJsonObject& params);
    Result handleTabCloseInfo(const QJsonObject& params);
    Result handlePaneSplit(const QJsonObject& params);
    Result handlePaneInfo(const QJsonObject& params);
    Result handlePaneResize(const QJsonObject& params);
    Result handleSetRatios(const QJsonObject& params);
    Result handleDump(const QJsonObject& params);
    Result handleAgentNotify(const QJsonObject& params);
    Result handleSendText(const QJsonObject& params);
    Result handleReadRows(const QJsonObject& params);
    Result handleSelectionText(const QJsonObject& params);
    Result handleSearch(const QJsonObject& params);
    Result handleHyperlink(const QJsonObject& params);

    // Notification handlers for pane.input.* (see registerHandlers()).
    void registerInputHandlers();

    // The pane input from this connection goes to, or nullptr (and a debug
    // log) if the connection isn't the attached client or the pane is gone.
    Pane* inputTarget(const ClientConnection& connection, protocol::PaneId pane) const;

    // Pane lookup that turns a bad id into an RPC error.
    std::expected<Pane*, protocol::RpcError> paneFromParams(const QJsonObject& params) const;

    // Notifications to the attached client.
    void notifyAttached(QAnyStringView method, const QJsonObject& params);
    void sendLayoutIfChanged();
    void sendPaneMetaIfChanged(protocol::PaneId pane);

    Session& m_session;
    SessionStore* m_store = nullptr;
    QLocalServer* m_server = nullptr;
    QString m_socketPath;
    QHash<QString, Handler> m_handlers;
    QHash<QString, NotificationHandler> m_notificationHandlers;
    quint64 m_nextConnectionId = 1;
    QPointer<ClientConnection> m_attached;

    // What the attached client last received, to avoid redundant notifications.
    std::optional<protocol::Layout> m_sentLayout;
    std::map<protocol::PaneId, protocol::PaneMeta> m_sentMeta;

    ScreenFlusher* m_flusher = nullptr;
    QTimer* m_killTimer = nullptr;
    bool m_shuttingDown = false;
};

} // namespace matute::daemon
