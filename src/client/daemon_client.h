// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/frame.h"
#include "protocol/layout.h"
#include "protocol/messages.h"
#include "protocol/rpc.h"
#include "protocol/screen.h"

#include <QJsonObject>
#include <QObject>
#include <QString>

#include <expected>
#include <functional>
#include <map>

#include <sys/types.h>

class QLocalSocket;
class QProcess;
class QTimer;

namespace matute::client {

// The GUI's connection to matuted: connects (starting `matuted --detach` if
// none is running), says hello, attaches, and turns JSON-RPC traffic into
// callbacks and signals. Lives on the main thread's event loop and never
// blocks. After losing the daemon it retries every second, except after a
// takeover by another window or a version mismatch.
class DaemonClient : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(DaemonClient)

public:
    using Reply = std::expected<QJsonValue, protocol::RpcError>;
    using Callback = std::function<void(const Reply&)>;

    enum class State {
        Connecting,
        StartingDaemon,
        Attaching,
        Attached,

        // Lost the daemon; a retry is scheduled.
        Disconnected,

        // Another window attached; no retry.
        TakenOver,

        // The running daemon speaks another protocol version (or refused to
        // attach us); no retry. detail() has the message.
        Incompatible,
    };
    Q_ENUM(State)

    // Retry delay after a failed or lost connection.
    static constexpr int kRetryMs = 1000;

    // How long restartDaemon() waits for the old daemon to exit.
    static constexpr int kRestartWaitMs = 5000;

    // How long a connected daemon gets to answer hello and session.attach.
    // A daemon that took the connection but hangs (stopped, stuck) would
    // otherwise leave the window on "Connecting…" with no card and no
    // Reconnect button; past this the connection counts as lost and is retried.
    static constexpr int kAttachTimeoutMs = 10000;

    // Input (notifications) queued for a daemon that stopped reading beyond
    // this is dropped instead of growing the socket's buffer without end.
    // Requests still go out: their callbacks must run.
    static constexpr qint64 kMaxQueuedInput = qint64{64} * 1024 * 1024;

    explicit DaemonClient(QObject* parent = nullptr);
    ~DaemonClient() override;

    // Starts connecting (and keeps retrying until attached).
    void start();

    // Disconnects and stops retrying for good (the window is about to close
    // after "Quit and Kill All Sessions"); no daemon is started again.
    void stop();

    // Connects again right away, also after a takeover (the "Reconnect" and
    // "Reattach" buttons). Does nothing while attached or incompatible.
    void reconnect();

    // Incompatible state only: stops the old daemon (SIGTERM to the process
    // on the other end of the socket, which must be a `matuted`), waits for
    // it to exit and starts this build's daemon. The caller confirms first:
    // every session of the old daemon dies.
    std::expected<void, QString> restartDaemon();

    // The daemon's pid (SO_PEERCRED) of the current or last connection; 0 if unknown.
    [[nodiscard]] pid_t daemonPid() const { return m_daemonPid; }

    [[nodiscard]] State state() const { return m_state; }

    // Bytes written but not yet taken by the daemon.
    [[nodiscard]] qint64 queuedBytes() const;

    // Human-readable detail for the current state (errors, versions).
    [[nodiscard]] QString detail() const { return m_detail; }

    // Sends a request; callback (optional) gets the result or the error.
    // Requests made while not connected fail immediately.
    void request(QAnyStringView method, const QJsonObject& params, Callback callback = {});

    // How many requests have been sent so far (callback or not): two equal
    // readings mean none went out in between.
    [[nodiscard]] protocol::RpcId requestsSent() const { return m_nextId - 1; }

    // Sends a notification (input events). Dropped while not attached.
    void notify(QAnyStringView method, const QJsonObject& params);

    // The daemon binary to start: $MATUTE_DAEMON, else matuted next to this
    // executable, else ../daemon/matuted (the build tree), else $PATH.
    static QString daemonPath();

Q_SIGNALS:
    void stateChanged(matute::client::DaemonClient::State state);

    // The attach result: the full layout and every pane's metadata.
    void attached(const matute::protocol::Layout& layout, const QList<QJsonObject>& panes);

    void layoutChanged(const matute::protocol::Layout& layout);
    void screenUpdate(const matute::protocol::ScreenUpdate& update);
    void paneMeta(const QJsonObject& meta);
    void paneBell(matute::protocol::PaneId pane);
    void paneClipboard(matute::protocol::PaneId pane, bool primary, const QString& text);

    // OSC 9/777 from a pane; fromAgent: its program reports an agent state,
    // which notifies by itself (don't show this one too).
    void paneNotification(matute::protocol::PaneId pane, const QString& title, const QString& body, bool fromAgent);

private:
    void connectNow();
    void setState(State state, const QString& detail = {});
    void scheduleRetry();
    void startDaemon();

    // Polls until the daemon stopped by restartDaemon() is gone.
    void checkOldDaemonGone();

    // A version mismatch or an attach the daemon refused: stop retrying.
    void setIncompatible(const QString& detail);

    void onConnected();
    void onSocketError();
    void onDisconnected();
    void onReadyRead();

    void handleMessage(const protocol::Message& message);
    void handleNotification(const protocol::Notification& notification);
    void sendFrame(const QByteArray& json);

    // Fails every pending request (the connection is gone).
    void failPending(const QString& reason);

    QLocalSocket* m_socket;
    QProcess* m_daemonProcess;
    QTimer* m_retryTimer;
    QTimer* m_restartTimer;
    QTimer* m_attachTimer;
    protocol::FrameDecoder m_decoder;
    std::map<protocol::RpcId, Callback> m_pending;
    protocol::RpcId m_nextId = 1;
    State m_state = State::Disconnected;
    QString m_detail;
    pid_t m_daemonPid = 0;

    // Polls of the old daemon left before restartDaemon() gives up.
    int m_restartPolls = 0;

    // The daemon was already started once for this connection attempt.
    bool m_startedDaemon = false;

    // stop() was called.
    bool m_stopped = false;

    // Input is being dropped (kMaxQueuedInput); logged once per stretch.
    bool m_droppingInput = false;
};

} // namespace matute::client
