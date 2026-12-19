// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "web/web_session.h"

#include "version.h"
#include "common/logging.h"
#include "common/web_token.h"
#include "config/config_file.h"
#include "config/tab_symbols.h"
#include "protocol/messages.h"
#include "protocol/screen.h"

#include <QDir>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QTimer>
#include <QWebSocket>

#include <algorithm>
#include <array>

namespace matute::web {

namespace method = protocol::method;

namespace {

// What the browser and the bridge say to each other before the relay starts.
constexpr QLatin1StringView kWebAuth{"web.auth"};
constexpr QLatin1StringView kWebReady{"web.ready"};
constexpr QLatin1StringView kWebDenied{"web.denied"};

// A request the bridge answers itself once the relay runs.
constexpr QLatin1StringView kWebPing{"web.ping"};

// Ids of the bridge's own requests, made before the browser can send any.
constexpr protocol::RpcId kHelloId = 1;
constexpr protocol::RpcId kAttachId = 2;

// Longest token text looked at (a token is 23 characters with its dashes).
constexpr qsizetype kMaxTokenText = 64;

// Read in bounded chunks so the decoder never holds more than one frame plus a chunk.
constexpr qint64 kReadChunk = qint64{64} * 1024;

constexpr std::array kAllowedRequests = {
    method::kSessionWatch,
    method::kPaneReadRows,
};

constexpr std::array kAllowedNotifications = {
    method::kPaneInputKey,
    method::kPaneInputText,
    method::kPaneInputPaste,
};

// The buttons a pane.input.mouse from a browser may carry.
constexpr std::array kWheelButtons = {
    protocol::MouseButton::WheelUp,
    protocol::MouseButton::WheelDown,
    protocol::MouseButton::WheelLeft,
    protocol::MouseButton::WheelRight,
};

// A glyph by name as text; empty if the font has no such glyph.
QString glyphText(QStringView name)
{
    const auto codePoint = config::nerdFontGlyph(name);
    return codePoint ? QString::fromUcs4(&*codePoint, 1) : QString();
}

} // namespace

QJsonObject tabIconsJson(const config::Settings& settings, const QString& home)
{
    QJsonObject words;

    for (const config::TabSymbolWord& entry : config::builtinTabSymbolWords()) {
        const QString word = QString::fromLatin1(entry.word);

        if (const auto codePoint = config::builtinTabSymbol(word)) {
            words.insert(word, QString::fromUcs4(&*codePoint, 1));
        }
    }

    QJsonObject mine;

    for (const auto& [word, text] : settings.tabSymbols) {
        mine.insert(word, text);
    }

    QJsonObject colors;

    for (const auto& [word, color] : settings.tabColors) {
        colors.insert(word, color);
    }

    return QJsonObject{
        {QStringLiteral("enabled"), settings.tabIcons},
        {QStringLiteral("home"), QDir::cleanPath(home)},
        {QStringLiteral("home_symbol"), glyphText(u"fa-house")},
        {QStringLiteral("root_symbol"), glyphText(u"fa-hdd_o")},
        {QStringLiteral("no_letter_symbol"), glyphText(u"fa-terminal")},
        {QStringLiteral("words"), words},
        {QStringLiteral("mine"), mine},
        {QStringLiteral("colors"), colors},
    };
}

bool requestAllowed(QStringView name)
{
    return std::ranges::any_of(kAllowedRequests, [name](QLatin1StringView allowed) {
        return name == allowed;
    });
}

bool notificationAllowed(QStringView name, const QJsonObject& params)
{
    // Of the mouse, only the wheel: scrolling inside a program is reading,
    // clicking in it is not what the page is for.
    if (name == method::kPaneInputMouse) {
        const auto mouse = protocol::MouseInput::fromJson(params);

        if (!mouse || mouse->action != protocol::MouseAction::Press) {
            return false;
        }

        return std::ranges::contains(kWheelButtons, mouse->button);
    }

    return std::ranges::any_of(kAllowedNotifications, [name](QLatin1StringView allowed) {
        return name == allowed;
    });
}

WebSession::WebSession(QWebSocket* socket, QString daemonSocketPath, QObject* parent)
    : QObject(parent)
    , m_socket(socket)
    , m_daemon(new QLocalSocket(this))
    , m_timer(new QTimer(this))
    , m_keepalive(new QTimer(this))
    , m_daemonSocketPath(std::move(daemonSocketPath))
{
    m_socket->setParent(this);
    m_socket->setMaxAllowedIncomingMessageSize(kMaxMessageBytes);
    m_socket->setMaxAllowedIncomingFrameSize(kMaxMessageBytes);

    // Unread daemon output stays in the kernel's buffer (and then in the
    // daemon's), which is what tells the daemon this client is behind.
    m_daemon->setReadBufferSize(kReadChunk);

    connect(m_socket, &QWebSocket::textMessageReceived, this, &WebSession::onBrowserMessage);
    connect(m_socket, &QWebSocket::binaryMessageReceived, this, &WebSession::close);
    connect(m_socket, &QWebSocket::disconnected, this, &WebSession::close);

    connect(m_socket, &QWebSocket::bytesWritten, this, [this] {
        if (m_paused && m_socket->bytesToWrite() < kBackpressureLow) {
            m_paused = false;
            pump();
        }
    });

    connect(m_daemon, &QLocalSocket::readyRead, this, &WebSession::pump);

    connect(m_daemon, &QLocalSocket::connected, this, [this] {
        m_state = State::Greeting;

        sendToDaemon(protocol::encodeRequest(
            kHelloId,
            method::kHello,
            QJsonObject{
                {QStringLiteral("protocol_version"), protocol::kProtocolVersion},
                {QStringLiteral("client"), QStringLiteral("web")},
                {QStringLiteral("client_version"), QStringLiteral(MATUTE_VERSION)},
            }
        ));
    });

    connect(m_daemon, &QLocalSocket::errorOccurred, this, &WebSession::onDaemonGone);
    connect(m_daemon, &QLocalSocket::disconnected, this, &WebSession::onDaemonGone);

    connect(m_socket, &QWebSocket::pong, this, [this] {
        m_silence.start();
    });

    connect(m_keepalive, &QTimer::timeout, this, [this] {
        // A new token is for locking browsers out: the ones that are in
        // too, not only the next to come. The page then asks for the token.
        const auto stored = readWebToken();

        if (!stored || !webTokenMatches(m_token, *stored)) {
            qCInfo(lcWeb) << "the token changed: closing a browser that has the old one";
            close();
        } else if (m_silence.elapsed() > kSilenceLimitMs) {
            qCInfo(lcWeb) << "browser stopped answering";
            close();
        } else {
            m_socket->ping();
        }
    });

    // A browser that connects and says nothing doesn't keep its slot.
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &WebSession::close);
    m_timer->start(kAuthTimeoutMs);
}

WebSession::~WebSession() = default;

void WebSession::onBrowserMessage(const QString& message)
{
    if (m_state == State::AwaitingToken) {
        authenticate(message);
    } else if (m_state == State::Ready) {
        relayToDaemon(message);
    }

    // Anything sent while the session is being set up or torn down is dropped.
}

void WebSession::authenticate(const QString& message)
{
    const QJsonObject object = QJsonDocument::fromJson(message.toUtf8()).object();
    const QString token = object.value(QLatin1String("params")).toObject().value(QLatin1String("token")).toString();
    const auto stored = readWebToken();
    m_timer->stop();

    const bool accepted = object.value(QLatin1String("method")).toString() == kWebAuth
        && token.size() <= kMaxTokenText
        && stored
        && webTokenMatches(token, *stored);

    if (accepted) {
        m_token = token;
        connectToDaemon();
        return;
    }

    if (!stored) {
        qCWarning(lcWeb) << "no usable token:" << stored.error();
    }

    // Answered late, so that guessing tokens is slow.
    m_state = State::Denying;
    disconnect(m_timer, &QTimer::timeout, this, nullptr);

    connect(m_timer, &QTimer::timeout, this, [this] {
        deny(QStringLiteral("token"));
    });

    m_timer->start(kDenyDelayMs);
}

void WebSession::onDaemonGone()
{
    if (m_state == State::Closed) {
        return;
    }

    qCInfo(lcWeb) << "daemon connection ended:" << m_daemon->errorString();

    // What the daemon said last (why it refuses, that it shuts down) is
    // still to be read when it hangs up; reading it may end the session.
    pump();

    // Before the relay started the browser is still waiting for an answer.
    if (m_state == State::Ready) {
        close();
    } else {
        deny(QStringLiteral("daemon"));
    }
}

void WebSession::connectToDaemon()
{
    // The timer (still set to close the session) now bounds the handshake
    // with the daemon: one that doesn't answer doesn't keep the slot either.
    m_state = State::Greeting;
    m_timer->start(kDaemonTimeoutMs);
    m_daemon->connectToServer(m_daemonSocketPath);
}

void WebSession::relayToDaemon(const QString& message)
{
    const QByteArray json = message.toUtf8();
    const auto parsed = protocol::parseMessage(json);

    if (!parsed) {
        qCDebug(lcWeb) << "dropping a malformed message:" << parsed.error();
        return;
    }

    if (const auto* request = std::get_if<protocol::Request>(&*parsed)) {
        // The page asking whether anyone is still there: answered here.
        if (request->method == kWebPing) {
            m_socket->sendTextMessage(QString::fromUtf8(protocol::encodeResult(request->id, QJsonObject{})));
            return;
        }

        if (requestAllowed(request->method)) {
            sendToDaemon(json);
        } else {
            // Answered here, so the page isn't left waiting.
            const auto error = protocol::RpcError::make(protocol::ErrorCode::MethodNotFound, QStringLiteral("not available to the web client"));
            m_socket->sendTextMessage(QString::fromUtf8(protocol::encodeError(request->id, error)));
        }
    } else if (const auto* notification = std::get_if<protocol::Notification>(&*parsed)) {
        if (notificationAllowed(notification->method, notification->params)) {
            sendToDaemon(json);
        }
    }
}

void WebSession::pump()
{
    while (!m_paused && m_state != State::Closed && m_daemon->bytesAvailable() > 0) {
        const QByteArray chunk = m_daemon->read(kReadChunk);

        if (chunk.isEmpty()) {
            break;
        }

        m_decoder.feed(chunk);

        for (;;) {
            auto frame = m_decoder.next();

            if (!frame) {
                qCWarning(lcWeb) << "daemon protocol error:" << protocol::describe(frame.error());
                close();
                return;
            }

            if (!*frame) {
                break;
            }

            if (!handleDaemonFrame(**frame)) {
                return;
            }
        }
    }
}

bool WebSession::handleDaemonFrame(const protocol::Frame& frame)
{
    // The bridge asks for JSON screen updates, so nothing else is expected.
    if (frame.kind != protocol::FrameKind::Json) {
        close();
        return false;
    }

    if (m_state == State::Ready) {
        // Relayed as they are: the daemon's JSON is the web client's protocol.
        m_socket->sendTextMessage(QString::fromUtf8(frame.payload));

        if (m_socket->bytesToWrite() > kBackpressureHigh) {
            m_paused = true;
        }

        return true;
    }

    const auto message = protocol::parseMessage(frame.payload);
    const auto* response = message ? std::get_if<protocol::Response>(&*message) : nullptr;

    // Nothing but the answers to hello and attach comes before the relay.
    if (response == nullptr) {
        return true;
    }

    if (m_state == State::Greeting && response->id == kHelloId) {
        if (!response->outcome) {
            const bool mismatch = response->outcome.error().code == static_cast<int>(protocol::ErrorCode::VersionMismatch);
            deny(mismatch ? QStringLiteral("version") : QStringLiteral("daemon"));
            return false;
        }

        // A daemon from before mirrors would ignore the field and make this
        // connection the GUI, taking the window's place: never attach to one.
        if (!response->outcome->toObject().value(QLatin1String("mirrors")).toBool()) {
            deny(QStringLiteral("version"));
            return false;
        }

        m_state = State::Attaching;

        sendToDaemon(protocol::encodeRequest(
            kAttachId,
            method::kSessionAttach,
            QJsonObject{
                {QStringLiteral("mirror"), true},
                {QStringLiteral("screen_encoding"), QStringLiteral("json")},
            }
        ));
    } else if (m_state == State::Attaching && response->id == kAttachId) {
        if (!response->outcome) {
            deny(QStringLiteral("daemon"));
            return false;
        }

        QJsonObject ready = response->outcome->toObject();
        ready.insert(QStringLiteral("version"), QStringLiteral(MATUTE_VERSION));

        // Read now, so a browser that connects again sees the file's
        // current [tabs.symbols] and [tabs.colors]; a file that can't be
        // read gives defaults.
        const auto text = config::readConfigText(config::configFilePath());
        config::Settings settings;

        // Assigned rather than picked with a ternary: GCC 16 at -O3 reports
        // -Wdangling-pointer on the ternary's Settings temporaries.
        if (text) {
            settings = config::parseSettings(*text).settings;
        }

        ready.insert(QStringLiteral("icons"), tabIconsJson(settings, QDir::homePath()));
        m_state = State::Ready;
        m_timer->stop();
        m_silence.start();
        m_keepalive->start(kPingIntervalMs);
        sendToBrowser(kWebReady, ready);
    }

    return true;
}

void WebSession::sendToDaemon(const QByteArray& json)
{
    if (m_daemon->state() != QLocalSocket::ConnectedState) {
        return;
    }

    if (const auto frame = protocol::encodeFrame(protocol::FrameKind::Json, json)) {
        m_daemon->write(*frame);
    }
}

void WebSession::sendToBrowser(QAnyStringView name, const QJsonObject& params)
{
    m_socket->sendTextMessage(QString::fromUtf8(protocol::encodeNotification(name, params)));
}

void WebSession::deny(const QString& reason)
{
    if (m_state == State::Closed) {
        return;
    }

    sendToBrowser(kWebDenied, QJsonObject{{QStringLiteral("reason"), reason}});
    close();
}

void WebSession::close()
{
    if (m_state == State::Closed) {
        return;
    }

    m_state = State::Closed;
    m_timer->stop();
    m_keepalive->stop();
    m_daemon->abort();

    // Sends what is queued (a denial) before the closing handshake.
    m_socket->close();

    Q_EMIT finished(this);
}

} // namespace matute::web
