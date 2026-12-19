// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/frame.h"
#include "protocol/rpc.h"
#include "config/settings.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>

class QLocalSocket;
class QTimer;
class QWebSocket;

namespace matute::web {

// True for the daemon requests a browser may make, and for the
// notifications it may send: watching panes, reading their history, typing
// and turning the wheel (pane.input.mouse with a wheel button; clicks and
// motion are refused). Everything else the protocol has (closing tabs,
// shutting the daemon down, session settings...) stays out of reach of the
// web client.
bool requestAllowed(QStringView method);
bool notificationAllowed(QStringView method, const QJsonObject& params);

// What the page needs to draw the same tab icons as the window (web.ready's
// "icons"): whether tabs.icons is on, the home directory, the symbols of
// home, the root and a name without letters, every built-in word's symbol
// and the user's [tabs.symbols]. Only sent to a browser that gave the token.
QJsonObject tabIconsJson(const config::Settings& settings, const QString& home);

// One browser: a WebSocket on one side and a connection of its own to the
// daemon on the other (docs/web.md). The browser first proves it has the
// token; the session then attaches to the daemon as a mirror and relays
// JSON-RPC messages between the two, letting through only the methods above.
// When the browser is slow to take what it is sent, the daemon socket is left
// unread, so the daemon sees a congested client and holds its screen updates.
class WebSession : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(WebSession)

public:
    // A browser has this long to send its token. Short, because the page
    // sends it as soon as the socket opens, and a connection that says
    // nothing holds one of the server's few places until then.
    static constexpr int kAuthTimeoutMs = 3000;

    // The daemon has this long to let the session in after that.
    static constexpr int kDaemonTimeoutMs = 10'000;

    // A wrong token is answered after this delay, which bounds how fast
    // tokens can be tried.
    static constexpr int kDenyDelayMs = 1500;

    // Largest message accepted from a browser (a paste is the biggest).
    static constexpr quint64 kMaxMessageBytes = quint64{2} * 1024 * 1024;

    // A browser is pinged this often once it is in, and dropped when it
    // hasn't answered for kSilenceLimitMs: a phone that went out of reach
    // closes nothing, and would keep its place (and its daemon connection)
    // for good.
    static constexpr int kPingIntervalMs = 30'000;
    static constexpr int kSilenceLimitMs = 100'000;

    // The daemon socket is left unread while more than this is queued for
    // the browser...
    static constexpr qint64 kBackpressureHigh = qint64{1024} * 1024;

    // ...and read again once it drops below this.
    static constexpr qint64 kBackpressureLow = qint64{256} * 1024;

    // Takes ownership of the socket.
    WebSession(QWebSocket* socket, QString daemonSocketPath, QObject* parent);
    ~WebSession() override;

Q_SIGNALS:
    // The browser is gone; the session can be deleted.
    void finished(matute::web::WebSession* session);

private:
    enum class State {
        AwaitingToken,
        Denying,
        Greeting,
        Attaching,
        Ready,
        Closed,
    };

    void onBrowserMessage(const QString& message);
    void authenticate(const QString& message);
    void connectToDaemon();

    // The daemon closed the connection, or it never opened.
    void onDaemonGone();
    void relayToDaemon(const QString& message);

    // Reads the daemon socket while the browser keeps up.
    void pump();

    // One frame from the daemon. False if the session ended.
    bool handleDaemonFrame(const protocol::Frame& frame);

    void sendToDaemon(const QByteArray& json);
    void sendToBrowser(QAnyStringView method, const QJsonObject& params);

    // Tells the browser why it can't come in ("token", "daemon",
    // "version"), then closes.
    void deny(const QString& reason);

    void close();

    QWebSocket* m_socket;
    QLocalSocket* m_daemon;
    QTimer* m_timer;
    QTimer* m_keepalive;

    // Since the browser last answered a ping.
    QElapsedTimer m_silence;
    QString m_daemonSocketPath;

    // The token the browser came in with: a session ends when it stops
    // being the token (`matutectl web --new-token`).
    QString m_token;
    protocol::FrameDecoder m_decoder;
    State m_state = State::AwaitingToken;
    bool m_paused = false;
};

} // namespace matute::web
