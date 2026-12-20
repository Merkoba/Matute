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
#include <utility>
#include <vector>

class QLocalServer;
class QTimer;

namespace matute::daemon {

class ScreenFlusher;
class SessionStore;
struct SessionSettings;

// Accepts clients on the Unix socket, answers requests against the Session and
// pushes notifications to the attached clients (docs/protocol.md): one GUI,
// which owns the panes' sizes and the session's settings, and any number of
// mirrors (the web bridge), which see and type into the same panes.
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
    // the attached clients, and emits finished() when done.
    void shutdown();

    // How often the socket file is looked at (see checkSocket()).
    static constexpr int kSocketCheckMs = 5000;

    // Most connections open at once; more are refused.
    static constexpr int kMaxConnections = 256;

    // Bells, desktop notifications and clipboard writes come from programs,
    // which can send them in a loop. The first goes out at once; after it,
    // each pane's are sent at most once per this interval: the last one of
    // each kind, the ones in between are dropped.
    static constexpr int kEffectIntervalMs = 100;

Q_SIGNALS:
    // Shutdown finished; the daemon should exit.
    void finished();

    // The GUI's settings turned the web client on or off, or moved its port.
    void webAccessChanged(bool enabled, int port);

private:
    using Result = std::expected<QJsonValue, protocol::RpcError>;
    using Handler = std::function<Result(ClientConnection&, const QJsonObject&)>;
    using NotificationHandler = std::function<void(ClientConnection&, const QJsonObject&)>;

    // What is at the socket's path: the file this server listens on, nothing,
    // or another file (a newer daemon's socket).
    enum class SocketFile { Ours, Missing, Replaced };

    [[nodiscard]] SocketFile socketFile() const;

    // Shuts the daemon down once nothing can reach it anymore: its socket
    // file is gone (the runtime directory was removed, say at logout) or is
    // another daemon's, and no client is still connected. Otherwise it would
    // run on, shells and all, where no client finds it.
    void checkSocket();

    // Stops listening. QLocalServer removes the file at its path when it
    // closes, so a path that now holds another daemon's socket is left alone.
    void closeSocket();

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
    Result handleWatch(ClientConnection& connection, const QJsonObject& params);
    Result handleList(const QJsonObject& params);
    Result handleTabCreate(const QJsonObject& params);
    Result handleTabCloseInfo(const QJsonObject& params);
    Result handlePaneSplit(const QJsonObject& params);
    Result handlePaneMove(const QJsonObject& params);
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
    Result handlePromptRow(const QJsonObject& params);
    Result handleCommandText(const QJsonObject& params);

    // Notification handlers for pane.input.* (see registerHandlers()).
    void registerInputHandlers();

    // The pane input from this connection goes to, or nullptr (and a debug
    // log) if the connection isn't attached or the pane is gone.
    Pane* inputTarget(const ClientConnection& connection, protocol::PaneId pane) const;

    // Attaches a connection as a mirror: next to the GUI, without its role.
    Result attachMirror(ClientConnection& connection, bool binary);

    [[nodiscard]] bool isMirror(const ClientConnection& connection) const;

    // True while a GUI or a mirror is attached.
    [[nodiscard]] bool hasReceivers() const;

    // Sends the attached clients whatever layout or pane metadata they
    // haven't been sent yet, so that all of them (and a client attaching
    // now, whose result carries the current state) have the same.
    void syncReceivers();

    // The current layout and every pane's metadata as an attach result,
    // remembered as what the attached clients have.
    QJsonObject attachResult();

    // Pane lookup that turns a bad id into an RPC error.
    std::expected<Pane*, protocol::RpcError> paneFromParams(const QJsonObject& params) const;

    // Notifications to every attached client.
    void notifyAttached(QAnyStringView method, const QJsonObject& params);

    // A program's effect (pane.bell, pane.notification, pane.clipboard),
    // to every attached client or only to the GUI, held back as
    // kEffectIntervalMs says. `slot` tells the kinds of one pane apart: a
    // pending effect is replaced by a newer one of the same pane and slot.
    struct Effect {
        QLatin1StringView method;
        QJsonObject params;
        bool guiOnly = false;
    };

    void sendEffect(protocol::PaneId pane, int slot, Effect effect);
    void deliverEffect(const Effect& effect);
    void flushEffects();
    void sendLayoutIfChanged();
    void sendPaneMetaIfChanged(protocol::PaneId pane);

    Session& m_session;
    SessionStore* m_store = nullptr;
    QLocalServer* m_server = nullptr;
    QString m_socketPath;

    // The socket file as it was when listen() made it, to tell it from a
    // later one at the same path.
    quint64 m_socketDevice = 0;
    quint64 m_socketInode = 0;
    QTimer* m_socketTimer = nullptr;

    // Connections that are open, attached or not.
    int m_connections = 0;

    QHash<QString, Handler> m_handlers;
    QHash<QString, NotificationHandler> m_notificationHandlers;
    quint64 m_nextConnectionId = 1;

    // The GUI: a single slot, a second one takes over.
    QPointer<ClientConnection> m_attached;

    // Clients attached with "mirror".
    std::vector<QPointer<ClientConnection>> m_mirrors;

    // What the attached clients last received (all of them the same), to
    // avoid redundant notifications.
    std::optional<protocol::Layout> m_sentLayout;
    std::map<protocol::PaneId, protocol::PaneMeta> m_sentMeta;

    ScreenFlusher* m_flusher = nullptr;
    QTimer* m_killTimer = nullptr;

    // Effects held back by sendEffect(), by pane and slot; the timer runs
    // for kEffectIntervalMs after each effect that went out.
    std::map<std::pair<protocol::PaneId, int>, Effect> m_pendingEffects;
    QTimer* m_effectTimer = nullptr;
    bool m_shuttingDown = false;

    // The web settings last received (off until a GUI says otherwise).
    bool m_webEnabled = false;
    int m_webPort = 0;

    // web.read_only: mirrors (the web client's browsers) look but don't type.
    bool m_webReadOnly = false;
};

} // namespace matute::daemon
