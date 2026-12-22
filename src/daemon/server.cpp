// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/server.h"

#include "version.h"
#include "common/logging.h"
#include "common/peer_credentials.h"
#include "daemon/screen_flusher.h"
#include "protocol/messages.h"
#include "protocol/params.h"
#include "protocol/screen.h"

#include <QDir>
#include <QJsonArray>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <array>
#include <csignal>
#include <limits>
#include <optional>
#include <set>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace matute::daemon {

using protocol::ErrorCode;
using protocol::RpcError;
namespace method = protocol::method;

// The settings a GUI sends with session.attach and session.configure; every
// field is optional.
struct SessionSettings {
    std::optional<protocol::TerminalTheme> theme;
    std::optional<QString> shell;
    std::optional<std::int64_t> scrollbackLines;

    // Keep the session file and restore from it (SessionStore).
    std::optional<bool> restoreSession;

    // Also keep each pane's last lines of text with it.
    std::optional<bool> restoreScrollback;

    // The cursor of panes whose program didn't pick a shape.
    std::optional<protocol::CursorStyle> cursorStyle;

    // Whether matute-web runs, and on which port.
    std::optional<bool> webEnabled;
    std::optional<std::int64_t> webPort;

    // Whether mirrors (the web client) may only look.
    std::optional<bool> webReadOnly;

    // The GUI's desktop session variables (sent with session.attach).
    std::optional<EnvironmentOverrides> environment;
};

namespace {

// Grace period between SIGHUP and SIGKILL when killing all sessions.
constexpr int kKillGraceMs = 1000;

// Longest text accepted in a few string params (names, messages).
constexpr qsizetype kMaxShortText = 4096;

// Most panes one mirror watches at a time (session.watch).
constexpr qsizetype kMaxWatchedPanes = 64;

// Every request a mirror may make (session.attach only to attach as a
// mirror again); the rest of the protocol is the GUI's and matutectl's.
constexpr std::array kMirrorRequests = {
    method::kHello,
    method::kSessionAttach,
    method::kSessionWatch,
    method::kPaneReadRows,
};

// Lowest web_port accepted (the settings schema's limit): ports below it
// need privileges.
constexpr std::int64_t kMinWebPort = 1024;

// Upper bound of scrollback_lines (the settings schema's limit).
constexpr std::int64_t kMaxScrollbackLines = 1'000'000;

// Server::sendEffect slots: the effects of one pane that don't replace
// each other.
constexpr int kBellSlot = 0;
constexpr int kNotificationSlot = 1;
constexpr int kClipboardSlot = 2;
constexpr int kPrimarySlot = 3;

// session.attach's "environment": the variables of protocol::kSessionEnvironment,
// a string setting one and null unsetting it. Other names are ignored, and
// so is a value that can't be one (too long, a NUL): a variable must never
// keep a GUI from attaching.
std::expected<std::optional<EnvironmentOverrides>, QString> parseEnvironment(const QJsonObject& params)
{
    const QJsonValue value = params.value(QLatin1String("environment"));

    if (value.isUndefined() || value.isNull()) {
        return std::nullopt;
    }

    if (!value.isObject()) {
        return std::unexpected(QStringLiteral("'environment' must be an object"));
    }

    const QJsonObject variables = value.toObject();
    EnvironmentOverrides out;

    for (const QLatin1StringView name : protocol::kSessionEnvironment) {
        const QJsonValue entry = variables.value(name);
        const QString text = entry.toString();

        if (entry.isNull()) {
            out.emplace(name.toString(), std::nullopt);
        } else if (entry.isString() && text.size() <= kMaxShortText && !text.contains(QChar(0))) {
            out.emplace(name.toString(), text);
        } else if (!entry.isUndefined()) {
            qCWarning(lcIpc) << "ignoring the value sent for" << name;
        }
    }

    return out;
}

std::expected<SessionSettings, QString> parseSessionSettings(const QJsonObject& params)
{
    SessionSettings out;

    if (const QJsonValue value = params.value(QLatin1String("theme")); !value.isUndefined() && !value.isNull()) {
        auto parsed = protocol::TerminalTheme::fromJson(value.toObject());

        if (!parsed) {
            return std::unexpected(parsed.error());
        }

        out.theme = *parsed;
    }

    auto shell = protocol::optionalString(params, QLatin1StringView("shell"), kMaxShortText);
    auto scrollback = protocol::optionalInt(params, QLatin1StringView("scrollback_lines"), 0, kMaxScrollbackLines);
    auto webPort = protocol::optionalInt(params, QLatin1StringView("web_port"), kMinWebPort, 65535);

    if (!shell || !scrollback) {
        return std::unexpected(!shell ? shell.error() : scrollback.error());
    }

    if (!webPort) {
        return std::unexpected(webPort.error());
    }

    if (const QJsonValue value = params.value(QLatin1String("web_enabled")); !value.isUndefined() && !value.isNull()) {
        if (!value.isBool()) {
            return std::unexpected(QStringLiteral("'web_enabled' must be a boolean"));
        }

        out.webEnabled = value.toBool();
    }

    if (const QJsonValue value = params.value(QLatin1String("web_read_only")); !value.isUndefined() && !value.isNull()) {
        if (!value.isBool()) {
            return std::unexpected(QStringLiteral("'web_read_only' must be a boolean"));
        }

        out.webReadOnly = value.toBool();
    }

    // Absent leaves the session file as it is: off, until a GUI turns it on.
    if (const QJsonValue value = params.value(QLatin1String("restore_session")); !value.isUndefined() && !value.isNull()) {
        if (!value.isBool()) {
            return std::unexpected(QStringLiteral("'restore_session' must be a boolean"));
        }

        out.restoreSession = value.toBool();
    }

    if (const QJsonValue value = params.value(QLatin1String("restore_scrollback")); !value.isUndefined() && !value.isNull()) {
        if (!value.isBool()) {
            return std::unexpected(QStringLiteral("'restore_scrollback' must be a boolean"));
        }

        out.restoreScrollback = value.toBool();
    }

    if (const QJsonValue value = params.value(QLatin1String("cursor_shape")); !value.isUndefined() && !value.isNull()) {
        const QString shape = value.toString();

        if (shape == QLatin1String("block")) {
            out.cursorStyle = protocol::CursorStyle::Block;
        } else if (shape == QLatin1String("bar")) {
            out.cursorStyle = protocol::CursorStyle::Bar;
        } else if (shape == QLatin1String("underline")) {
            out.cursorStyle = protocol::CursorStyle::Underline;
        } else {
            return std::unexpected(QStringLiteral("'cursor_shape' must be \"block\", \"bar\" or \"underline\""));
        }
    }

    auto environment = parseEnvironment(params);

    if (!environment) {
        return std::unexpected(environment.error());
    }

    out.shell = *shell;
    out.scrollbackLines = *scrollback;
    out.webPort = *webPort;
    out.environment = std::move(*environment);
    return out;
}

RpcError invalidParams(const QString& message)
{
    return RpcError::make(ErrorCode::InvalidParams, message);
}

// An id that is an element of a list, checked like one that is a param.
std::expected<std::uint64_t, QString> idFromValue(const QJsonValue& value)
{
    return protocol::requireId(QJsonObject{{QStringLiteral("pane"), value}}, QLatin1StringView("pane"));
}

// True if the peer of a connected Unix socket runs as our uid.
bool peerIsSameUser(qintptr descriptor)
{
    const auto credentials = peerCredentials(static_cast<int>(descriptor));
    return credentials && credentials->uid == ::getuid();
}

} // namespace

Server::Server(Session& session, SessionStore* store, QObject* parent)
    : QObject(parent)
    , m_session(session)
    , m_store(store)
    , m_server(new QLocalServer(this))
    , m_socketTimer(new QTimer(this))
    , m_flusher(new ScreenFlusher(session, this))
    , m_killTimer(new QTimer(this))
    , m_effectTimer(new QTimer(this))
{
    m_killTimer->setSingleShot(true);
    m_socketTimer->setInterval(kSocketCheckMs);
    connect(m_socketTimer, &QTimer::timeout, this, &Server::checkSocket);
    connect(m_server, &QLocalServer::newConnection, this, &Server::onNewConnection);
    registerHandlers();

    connect(&m_session, &Session::layoutChanged, this, &Server::sendLayoutIfChanged);
    connect(&m_session, &Session::paneMetaChanged, this, &Server::sendPaneMetaIfChanged);

    // Screen updates: the layout first (it decides which panes are visible).
    connect(&m_session, &Session::layoutChanged, m_flusher, &ScreenFlusher::updateVisibility);
    connect(&m_session, &Session::paneOutput, m_flusher, &ScreenFlusher::paneTouched);
    connect(&m_session, &Session::paneRenderHold, m_flusher, &ScreenFlusher::setRenderHold);

    connect(&m_session, &Session::paneRemoved, this, [this](protocol::PaneId pane) {
        m_sentMeta.erase(pane);
        m_flusher->paneRemoved(pane);

        // During shutdown, finish as soon as every shell is gone instead of
        // waiting out the SIGKILL grace period.
        if (m_shuttingDown && m_killTimer->isActive() && m_session.panes().empty()) {
            m_killTimer->stop();
            QTimer::singleShot(0, this, &Server::finished);
        }
    });

    m_effectTimer->setSingleShot(true);
    m_effectTimer->setInterval(kEffectIntervalMs);
    connect(m_effectTimer, &QTimer::timeout, this, &Server::flushEffects);

    connect(&m_session, &Session::paneBell, this, [this](protocol::PaneId pane) {
        sendEffect(pane, kBellSlot, Effect{method::kPaneBell, QJsonObject{{QStringLiteral("pane"), static_cast<qint64>(pane)}}});
    });

    connect(&m_session, &Session::paneNotification, this, [this](protocol::PaneId pane, const QString& title, const QString& body) {
        // A pane whose program reports an agent state gets its notifications
        // from that; the GUI drops this one, or the agent would notify twice.
        const Pane* source = m_session.pane(pane);
        const bool fromAgent = source != nullptr && source->agentStatus().state != protocol::AgentState::None;

        const QJsonObject params{
            {QStringLiteral("pane"), static_cast<qint64>(pane)},
            {QStringLiteral("title"), title},
            {QStringLiteral("body"), body},
            {QStringLiteral("from_agent"), fromAgent},
        };

        sendEffect(pane, kNotificationSlot, Effect{method::kPaneNotification, params});
    });

    // Only to the GUI: what a program copies goes to the clipboard of the
    // desktop it runs on, not to every browser looking at the session.
    connect(&m_session, &Session::paneClipboard, this, [this](protocol::PaneId pane, bool primary, const QString& text) {
        const QJsonObject params{
            {QStringLiteral("pane"), static_cast<qint64>(pane)},
            {QStringLiteral("location"), primary ? QStringLiteral("primary") : QStringLiteral("clipboard")},
            {QStringLiteral("text"), text},
        };

        sendEffect(pane, primary ? kPrimarySlot : kClipboardSlot, Effect{method::kPaneClipboard, params, true});
    });

    connect(m_killTimer, &QTimer::timeout, this, [this] {
        m_session.signalAll(SIGKILL);
        Q_EMIT finished();
    });
}

Server::~Server()
{
    closeSocket();
}

std::expected<void, QString> Server::listen(const QString& path)
{
    // The caller holds the single-instance lock, so an existing socket file is stale.
    QLocalServer::removeServer(path);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);

    if (!m_server->listen(path)) {
        return std::unexpected(QStringLiteral("cannot listen on %1: %2").arg(path, m_server->errorString()));
    }

    // QLocalServer's user access option yields 0700 for the socket; make it exactly 0600.
    if (::chmod(path.toLocal8Bit().constData(), 0600) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("chmod %1").arg(path)).message());
    }

    struct stat info {};

    if (::stat(path.toLocal8Bit().constData(), &info) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("stat %1").arg(path)).message());
    }

    m_socketPath = path;
    m_socketDevice = info.st_dev;
    m_socketInode = info.st_ino;
    m_socketTimer->start();
    qCInfo(lcDaemon) << "listening on" << path;
    return {};
}

Server::SocketFile Server::socketFile() const
{
    struct stat info {};

    if (::stat(m_socketPath.toLocal8Bit().constData(), &info) != 0) {
        return SocketFile::Missing;
    }

    return info.st_dev == m_socketDevice && info.st_ino == m_socketInode ? SocketFile::Ours : SocketFile::Replaced;
}

void Server::checkSocket()
{
    // A client that is still connected keeps working without the file: the
    // daemon goes once the last one has left.
    if (m_shuttingDown || m_connections > 0) {
        return;
    }

    const SocketFile file = socketFile();

    if (file == SocketFile::Ours) {
        return;
    }

    qCWarning(lcDaemon) << "the socket" << m_socketPath << (file == SocketFile::Missing ? "is gone" : "belongs to another daemon now")
                        << "and no client is connected: nothing can reach this daemon, shutting down";

    // The session file and the saved scrollback are the other daemon's by now.
    if (file == SocketFile::Replaced && m_store != nullptr) {
        m_store->abandon();
    }

    shutdown();
}

void Server::closeSocket()
{
    if (m_server == nullptr || !m_server->isListening()) {
        return;
    }

    m_socketTimer->stop();

    if (socketFile() != SocketFile::Replaced) {
        m_server->close();
        return;
    }

    // Never closed, so never unlinked: the descriptor goes with the process,
    // which is exiting. Without a parent nothing deletes (and closes) it.
    m_server->disconnect(this);
    m_server->setParent(nullptr);
    m_server = nullptr;
}

void Server::shutdown()
{
    if (m_shuttingDown) {
        return;
    }

    m_shuttingDown = true;
    qCInfo(lcDaemon) << "shutting down, killing all sessions";

    // Before any pane dies: the tabs as they are now are what comes back.
    if (m_store != nullptr) {
        m_store->finish();
    }

    closeSocket();
    notifyAttached(method::kSessionDetached, QJsonObject{{QStringLiteral("reason"), QStringLiteral("shutdown")}});

    if (m_session.panes().empty()) {
        // Give queued replies one event-loop turn to be written.
        QTimer::singleShot(50, this, &Server::finished);
        return;
    }

    m_session.signalAll(SIGHUP);
    m_killTimer->start(kKillGraceMs);
}

void Server::registerHandlers()
{
    m_handlers.insert(method::kHello, [this](ClientConnection& c, const QJsonObject& p) {
        return handleHello(c, p);
    });

    m_handlers.insert(method::kSessionAttach, [this](ClientConnection& c, const QJsonObject& p) {
        return handleAttach(c, p);
    });

    m_handlers.insert(method::kSessionWatch, [this](ClientConnection& c, const QJsonObject& p) {
        return handleWatch(c, p);
    });

    m_handlers.insert(method::kSessionConfigure, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto settings = parseSessionSettings(p);

        if (!settings) {
            return std::unexpected(invalidParams(settings.error()));
        }

        // New colors change cells no program touched, so the client needs
        // them without waiting for the next output. (An attach starts with
        // full snapshots anyway.)
        if (applySessionSettings(*settings)) {
            m_flusher->colorsChanged();
        }

        return QJsonObject{};
    });

    m_handlers.insert(method::kSessionList, [this](ClientConnection&, const QJsonObject& p) {
        return handleList(p);
    });

    m_handlers.insert(method::kDaemonShutdown, [this](ClientConnection&, const QJsonObject&) -> Result {
        // Reply first; the shutdown itself runs on the next event-loop turn.
        QTimer::singleShot(0, this, &Server::shutdown);
        return QJsonObject{};
    });

    m_handlers.insert(method::kTabCreate, [this](ClientConnection&, const QJsonObject& p) {
        return handleTabCreate(p);
    });

    m_handlers.insert(method::kTabCloseInfo, [this](ClientConnection&, const QJsonObject& p) {
        return handleTabCloseInfo(p);
    });

    m_handlers.insert(method::kTabClose, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));

        if (!tab) {
            return std::unexpected(invalidParams(tab.error()));
        }

        return m_session.closeTab(*tab).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabRename, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto name = protocol::requireString(p, QLatin1StringView("name"), kMaxShortText);

        if (!tab || !name) {
            return std::unexpected(invalidParams(!tab ? tab.error() : name.error()));
        }

        return m_session.renameTab(*tab, *name).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabSetColor, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto color = protocol::requireString(p, QLatin1StringView("color"), kMaxShortText);

        if (!tab || !color) {
            return std::unexpected(invalidParams(!tab ? tab.error() : color.error()));
        }

        return m_session.setTabColor(*tab, *color).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabSetIcon, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto icon = protocol::requireString(p, QLatin1StringView("icon"), kMaxShortText);

        if (!tab || !icon) {
            return std::unexpected(invalidParams(!tab ? tab.error() : icon.error()));
        }

        return m_session.setTabIcon(*tab, *icon).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabSetBackground, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto background = protocol::requireString(p, QLatin1StringView("background"), kMaxShortText);

        if (!tab || !background) {
            return std::unexpected(invalidParams(!tab ? tab.error() : background.error()));
        }

        return m_session.setTabBackground(*tab, *background).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabMove, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto index = protocol::requireInt(p, QLatin1StringView("index"), 0, 1'000'000);

        if (!tab || !index) {
            return std::unexpected(invalidParams(!tab ? tab.error() : index.error()));
        }

        return m_session.moveTab(*tab, static_cast<std::size_t>(*index)).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabSetParent, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto parent = protocol::requireInt(p, QLatin1StringView("parent"), 0, protocol::kMaxSafeInteger);

        if (!tab || !parent) {
            return std::unexpected(invalidParams(!tab ? tab.error() : parent.error()));
        }

        return m_session.setTabParent(*tab, static_cast<protocol::TabId>(*parent)).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabSetCollapsed, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));
        auto collapsed = protocol::optionalBool(p, QLatin1StringView("collapsed"), true);

        if (!tab || !collapsed) {
            return std::unexpected(invalidParams(!tab ? tab.error() : collapsed.error()));
        }

        return m_session.setTabCollapsed(*tab, *collapsed).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabPromote, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));

        if (!tab) {
            return std::unexpected(invalidParams(tab.error()));
        }

        return m_session.promoteTab(*tab).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kTabActivate, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto tab = protocol::requireId(p, QLatin1StringView("tab"));

        if (!tab) {
            return std::unexpected(invalidParams(tab.error()));
        }

        return m_session.activateTab(*tab).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kPaneSplit, [this](ClientConnection&, const QJsonObject& p) {
        return handlePaneSplit(p);
    });

    m_handlers.insert(method::kPaneMove, [this](ClientConnection&, const QJsonObject& p) {
        return handlePaneMove(p);
    });

    m_handlers.insert(method::kPaneClose, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto pane = protocol::requireId(p, QLatin1StringView("pane"));

        if (!pane) {
            return std::unexpected(invalidParams(pane.error()));
        }

        return m_session.closePane(*pane).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kPaneFocus, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto pane = protocol::requireId(p, QLatin1StringView("pane"));

        if (!pane) {
            return std::unexpected(invalidParams(pane.error()));
        }

        return m_session.focusPane(*pane).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kPaneAcknowledge, [this](ClientConnection&, const QJsonObject& p) -> Result {
        auto pane = protocol::requireId(p, QLatin1StringView("pane"));

        if (!pane) {
            return std::unexpected(invalidParams(pane.error()));
        }

        return m_session.acknowledgePane(*pane).transform([] {
            return QJsonValue(QJsonObject{});
        });
    });

    m_handlers.insert(method::kPaneInfo, [this](ClientConnection&, const QJsonObject& p) {
        return handlePaneInfo(p);
    });

    m_handlers.insert(method::kPaneResize, [this](ClientConnection&, const QJsonObject& p) {
        return handlePaneResize(p);
    });

    m_handlers.insert(method::kSplitSetRatios, [this](ClientConnection&, const QJsonObject& p) {
        return handleSetRatios(p);
    });

    m_handlers.insert(method::kPaneDump, [this](ClientConnection&, const QJsonObject& p) {
        return handleDump(p);
    });

    m_handlers.insert(method::kAgentNotify, [this](ClientConnection&, const QJsonObject& p) {
        return handleAgentNotify(p);
    });

    m_handlers.insert(method::kPaneSendText, [this](ClientConnection&, const QJsonObject& p) {
        return handleSendText(p);
    });

    m_handlers.insert(method::kPaneReadRows, [this](ClientConnection&, const QJsonObject& p) {
        return handleReadRows(p);
    });

    m_handlers.insert(method::kPaneSelectionText, [this](ClientConnection&, const QJsonObject& p) {
        return handleSelectionText(p);
    });

    m_handlers.insert(method::kPaneSearch, [this](ClientConnection&, const QJsonObject& p) {
        return handleSearch(p);
    });

    m_handlers.insert(method::kPanePromptRow, [this](ClientConnection&, const QJsonObject& p) {
        return handlePromptRow(p);
    });

    m_handlers.insert(method::kPaneCommandText, [this](ClientConnection&, const QJsonObject& p) {
        return handleCommandText(p);
    });

    m_handlers.insert(method::kPaneHyperlink, [this](ClientConnection&, const QJsonObject& p) {
        return handleHyperlink(p);
    });

    registerInputHandlers();
}

void Server::registerInputHandlers()
{
    // Input is fire-and-forget: invalid params are logged and dropped.
    const auto invalid = [](QLatin1StringView name, const QString& error) {
        qCDebug(lcIpc) << "dropping" << name << error;
    };

    m_notificationHandlers.insert(method::kPaneInputKey, [this, invalid](ClientConnection& c, const QJsonObject& p) {
        auto key = protocol::KeyInput::fromJson(p);

        if (!key) {
            invalid(method::kPaneInputKey, key.error());
        } else if (Pane* pane = inputTarget(c, key->pane)) {
            pane->handleKey(*key);
        }
    });

    m_notificationHandlers.insert(method::kPaneInputText, [this, invalid](ClientConnection& c, const QJsonObject& p) {
        auto text = protocol::TextInput::fromJson(p, false);

        if (!text) {
            invalid(method::kPaneInputText, text.error());
        } else if (Pane* pane = inputTarget(c, text->pane)) {
            pane->handleText(text->text);
        }
    });

    m_notificationHandlers.insert(method::kPaneInputPaste, [this, invalid](ClientConnection& c, const QJsonObject& p) {
        auto paste = protocol::TextInput::fromJson(p, true);

        if (!paste) {
            invalid(method::kPaneInputPaste, paste.error());
        } else if (Pane* pane = inputTarget(c, paste->pane)) {
            pane->handlePaste(paste->text, paste->primary);
        }
    });

    m_notificationHandlers.insert(method::kPaneInputMouse, [this, invalid](ClientConnection& c, const QJsonObject& p) {
        auto mouse = protocol::MouseInput::fromJson(p);

        if (!mouse) {
            invalid(method::kPaneInputMouse, mouse.error());
        } else if (isMirror(c) && !protocol::isWheelStep(*mouse)) {
            // Held here as well as in matute-web (docs/web.md): a mirror
            // scrolls, it doesn't click or drag in a program.
            qCDebug(lcIpc) << "mirror" << c.id() << "sent mouse input other than the wheel";
        } else if (Pane* pane = inputTarget(c, mouse->pane)) {
            pane->handleMouse(*mouse);
        }
    });

    m_notificationHandlers.insert(method::kPaneInputFocus, [this, invalid](ClientConnection& c, const QJsonObject& p) {
        auto focus = protocol::FocusInput::fromJson(p);

        if (!focus) {
            invalid(method::kPaneInputFocus, focus.error());
        } else if (isMirror(c)) {
            // The page doesn't send it: focus reports are the window's,
            // which knows which pane has the keyboard.
            qCDebug(lcIpc) << "mirror" << c.id() << "sent a focus report";
        } else if (Pane* pane = inputTarget(c, focus->pane)) {
            pane->handleFocus(focus->focused);
        }
    });
}

Pane* Server::inputTarget(const ClientConnection& connection, protocol::PaneId pane) const
{
    // A GUI that was taken over must not keep typing into panes.
    if (m_attached != &connection && !isMirror(connection)) {
        qCDebug(lcIpc) << "client" << connection.id() << "sent input without being attached";
        return nullptr;
    }

    // web.read_only: every kind of input (keys, text, paste, the wheel,
    // focus) comes through here, so a mirror's is dropped in one place.
    if (m_webReadOnly && isMirror(connection)) {
        qCDebug(lcIpc) << "mirror" << connection.id() << "sent input while the web client is read-only";
        return nullptr;
    }

    Pane* target = m_session.pane(pane);

    if (target == nullptr) {
        qCDebug(lcIpc) << "input for unknown pane" << pane;
    }

    return target;
}

void Server::onNewConnection()
{
    while (QLocalSocket* socket = m_server->nextPendingConnection()) {
        if (!peerIsSameUser(socket->socketDescriptor())) {
            qCWarning(lcIpc) << "rejected a connection from another user";
            socket->abort();
            socket->deleteLater();
            continue;
        }

        // Each connection may hold a frame's worth of input: a client that
        // leaks connections (a looping script) must not grow the daemon.
        if (m_connections >= kMaxConnections) {
            qCWarning(lcIpc) << "rejected a connection: already" << m_connections << "open";
            socket->abort();
            socket->deleteLater();
            continue;
        }

        auto* connection = new ClientConnection(socket, m_nextConnectionId++, this);
        m_connections += 1;
        connect(connection, &ClientConnection::requestReceived, this, &Server::onRequest);
        connect(connection, &ClientConnection::notificationReceived, this, &Server::onNotification);
        connect(connection, &ClientConnection::closed, this, &Server::onClosed);
        qCDebug(lcIpc) << "client" << connection->id() << "connected";
    }
}

void Server::onRequest(ClientConnection* connection, const protocol::Request& request)
{
    qCDebug(lcIpc) << "client" << connection->id() << "->" << request.method;

    if (!connection->greeted() && request.method != method::kHello) {
        connection->sendError(request.id, RpcError::make(ErrorCode::NotHello, QStringLiteral("send hello first")));
        connection->closeAfterFlush();
        return;
    }

    // A mirror is the web client's connection: it looks and types, and
    // matute-web lets a browser ask for nothing else. Refused here as well,
    // so that a bridge that was made to send more still gets nowhere.
    // (Notifications need no such list: the only ones taken are input.)
    const bool forMirrors = std::ranges::any_of(kMirrorRequests, [&request](QLatin1StringView allowed) {
        return request.method == allowed;
    });

    if (!forMirrors && isMirror(*connection)) {
        connection->sendError(request.id, RpcError::make(ErrorCode::MethodNotFound, QStringLiteral("%1 is not available to a mirror").arg(request.method)));
        return;
    }

    const auto handler = m_handlers.constFind(request.method);

    if (handler == m_handlers.cend()) {
        connection->sendError(request.id, RpcError::make(ErrorCode::MethodNotFound, QStringLiteral("unknown method %1").arg(request.method)));
        return;
    }

    Result result = (*handler)(*connection, request.params);

    if (result) {
        connection->sendResult(request.id, *result);
    } else {
        connection->sendError(request.id, result.error());

        if (result.error().code == static_cast<int>(ErrorCode::VersionMismatch)) {
            connection->closeAfterFlush();
        }
    }
}

void Server::onNotification(ClientConnection* connection, const protocol::Notification& notification)
{
    if (!connection->greeted()) {
        connection->closeAfterFlush();
        return;
    }

    const auto handler = m_notificationHandlers.constFind(notification.method);

    if (handler == m_notificationHandlers.cend()) {
        qCDebug(lcIpc) << "client" << connection->id() << "unknown notification" << notification.method;
        return;
    }

    (*handler)(*connection, notification.params);
}

void Server::onClosed(ClientConnection* connection)
{
    qCDebug(lcIpc) << "client" << connection->id() << "disconnected";
    m_connections -= 1;
    m_flusher->removeClient(connection);

    if (m_attached == connection) {
        m_attached = nullptr;
    }

    std::erase_if(m_mirrors, [connection](const QPointer<ClientConnection>& mirror) {
        return mirror.isNull() || mirror == connection;
    });

    // The next client to attach starts from its attach result.
    if (!hasReceivers()) {
        m_sentLayout.reset();
        m_sentMeta.clear();
    }

    connection->deleteLater();
}

Server::Result Server::handleHello(ClientConnection& connection, const QJsonObject& params)
{
    auto version = protocol::requireInt(params, QLatin1StringView("protocol_version"), 0, 1'000'000);
    const QString client = params.value(QLatin1String("client")).toString();

    if (!version) {
        return std::unexpected(invalidParams(version.error()));
    }

    if (*version != protocol::kProtocolVersion) {
        return std::unexpected(RpcError::make(
            ErrorCode::VersionMismatch,
            QStringLiteral("protocol version mismatch"),
            QJsonObject{
                {QStringLiteral("protocol_version"), protocol::kProtocolVersion},
                {QStringLiteral("daemon_version"), QStringLiteral(MATUTE_VERSION)},
            }
        ));
    }

    connection.setKind(client == QLatin1String("gui") ? ClientConnection::Kind::Gui : ClientConnection::Kind::Ctl);

    return QJsonObject{
        {QStringLiteral("protocol_version"), protocol::kProtocolVersion},
        {QStringLiteral("daemon_version"), QStringLiteral(MATUTE_VERSION)},
        {QStringLiteral("pid"), static_cast<qint64>(::getpid())},
        // session.attach knows "mirror" (a client must not send it to a
        // daemon that would ignore it and make it the GUI).
        {QStringLiteral("mirrors"), true},
    };
}

bool Server::applySessionSettings(const SessionSettings& settings)
{
    bool redraw = settings.theme && m_session.setTheme(*settings.theme);

    if (settings.cursorStyle && m_session.setCursorStyle(*settings.cursorStyle)) {
        redraw = true;
    }

    if (settings.shell) {
        m_session.setShell(*settings.shell);
    }

    if (settings.scrollbackLines) {
        m_session.setScrollbackLines(static_cast<std::size_t>(*settings.scrollbackLines));
    }

    if (settings.environment) {
        m_session.setEnvironment(*settings.environment);
    }

    if (settings.restoreSession && m_store != nullptr) {
        m_store->setEnabled(*settings.restoreSession);
    }

    if (settings.restoreScrollback && m_store != nullptr) {
        m_store->setHistoryEnabled(*settings.restoreScrollback);
    }

    if (settings.webReadOnly && *settings.webReadOnly != m_webReadOnly) {
        m_webReadOnly = *settings.webReadOnly;
        qCInfo(lcIpc) << "mirrors are now" << (m_webReadOnly ? "read-only" : "allowed to type");

        // A mirror learns what it may do when it attaches: hang up, and the
        // web client's browsers come back and are told. (The input itself
        // is refused from this moment on, whatever they believe.)
        // (A copy: a connection that closes leaves the list.)
        const std::vector<QPointer<ClientConnection>> mirrors = m_mirrors;

        for (const QPointer<ClientConnection>& mirror : mirrors) {
            if (mirror) {
                mirror->closeAfterFlush();
            }
        }
    }

    const bool webEnabled = settings.webEnabled.value_or(m_webEnabled);
    const int webPort = settings.webPort ? static_cast<int>(*settings.webPort) : m_webPort;

    // Without a port there is nothing to start (a client that sends
    // web_enabled also sends web_port).
    if ((webEnabled != m_webEnabled || webPort != m_webPort) && webPort != 0) {
        m_webEnabled = webEnabled;
        m_webPort = webPort;
        Q_EMIT webAccessChanged(webEnabled, webPort);
    }

    return redraw;
}

Server::Result Server::handleAttach(ClientConnection& connection, const QJsonObject& params)
{
    auto createIfEmpty = protocol::optionalBool(params, QLatin1StringView("create_tab_if_empty"), true);

    if (!createIfEmpty) {
        return std::unexpected(invalidParams(createIfEmpty.error()));
    }

    // "binary" asks for screen updates as kind 0x02 frames (docs/protocol.md §5.3).
    auto encoding = protocol::optionalString(params, QLatin1StringView("screen_encoding"), 16);

    if (!encoding || (*encoding && **encoding != QLatin1String("json") && **encoding != QLatin1String("binary"))) {
        return std::unexpected(invalidParams(QStringLiteral("'screen_encoding' must be \"json\" or \"binary\"")));
    }

    const bool binary = encoding->value_or(QString()) == QLatin1String("binary");
    auto mirror = protocol::optionalBool(params, QLatin1StringView("mirror"), false);

    if (!mirror) {
        return std::unexpected(invalidParams(mirror.error()));
    }

    if (*mirror) {
        return attachMirror(connection, binary);
    }

    // The GUI may ask for everything: a mirror that could take its place
    // would not be held to the mirrors' few requests for long.
    if (isMirror(connection)) {
        return std::unexpected(invalidParams(QStringLiteral("a mirror can't attach as the GUI")));
    }

    // Theme and settings are optional (matutectl-style clients attach without them).
    auto settings = parseSessionSettings(params);

    if (!settings) {
        return std::unexpected(invalidParams(settings.error()));
    }

    // New colors reach the mirrors now: only this client starts over with
    // full snapshots, and the cells they show may never be written again.
    if (applySessionSettings(*settings)) {
        m_flusher->colorsChanged();
    }

    // The first GUI of a new daemon gets the saved tabs back; now that its
    // shell and scrollback settings are known, and before the fallback tab.
    if (m_store != nullptr) {
        m_store->restoreOnce();
    }

    // Before taking the attach slot: a failed attach leaves the previous GUI attached.
    if (*createIfEmpty && m_session.empty()) {
        if (auto created = m_session.createTab(std::nullopt); !created) {
            return std::unexpected(created.error());
        }
    }

    // The clients that stay attached must have the state this one starts from.
    syncReceivers();

    // Single GUI slot: a new GUI takes over from the previous one (mirrors stay).
    if (m_attached && m_attached != &connection) {
        qCInfo(lcIpc) << "client" << connection.id() << "takes over from client" << m_attached->id();
        m_attached->sendNotification(method::kSessionDetached, QJsonObject{{QStringLiteral("reason"), QStringLiteral("takeover")}});
        m_flusher->removeClient(m_attached);
    }

    m_attached = &connection;

    // Full snapshots of the visible panes follow the attach response.
    m_flusher->addClient(&connection, binary, ScreenFlusher::Follow::ActiveTab);

    return attachResult();
}

Server::Result Server::attachMirror(ClientConnection& connection, bool binary)
{
    // A mirror brings no settings, restores nothing and opens no tab: it
    // only looks at (and types into) what is there.
    if (m_attached == &connection) {
        return std::unexpected(invalidParams(QStringLiteral("already attached as the GUI")));
    }

    syncReceivers();

    if (!isMirror(connection)) {
        m_mirrors.emplace_back(&connection);
    }

    qCInfo(lcIpc) << "client" << connection.id() << "attached as a mirror";

    // Nothing is sent until it names panes with session.watch.
    m_flusher->addClient(&connection, binary, ScreenFlusher::Follow::Watched);

    // A mirror is also told whether its input is taken (web.read_only), so
    // that the page can leave out what would do nothing.
    QJsonObject result = attachResult();
    result.insert(QStringLiteral("read_only"), m_webReadOnly);
    return result;
}

Server::Result Server::handleWatch(ClientConnection& connection, const QJsonObject& params)
{
    // The GUI watches the pane its tab peek shows, on top of the active tab's.
    if (!isMirror(connection) && &connection != m_attached) {
        return std::unexpected(RpcError::make(ErrorCode::NotAttached, QStringLiteral("session.watch needs an attached connection")));
    }

    const QJsonValue value = params.value(QLatin1String("panes"));

    if (!value.isArray() || value.toArray().size() > kMaxWatchedPanes) {
        return std::unexpected(invalidParams(QStringLiteral("'panes' must be a list of at most %1 pane ids").arg(kMaxWatchedPanes)));
    }

    std::set<protocol::PaneId> panes;

    for (const auto& entry : value.toArray()) {
        const auto id = idFromValue(entry);

        if (!id) {
            return std::unexpected(invalidParams(id.error()));
        }

        if (m_session.pane(*id) == nullptr) {
            return std::unexpected(RpcError::make(ErrorCode::NoSuchPane, QStringLiteral("no pane %1").arg(*id)));
        }

        panes.insert(*id);
    }

    m_flusher->watch(&connection, panes);
    return QJsonObject{};
}

bool Server::isMirror(const ClientConnection& connection) const
{
    return std::ranges::any_of(m_mirrors, [&connection](const QPointer<ClientConnection>& mirror) {
        return mirror == &connection;
    });
}

bool Server::hasReceivers() const
{
    return m_attached || !m_mirrors.empty();
}

void Server::syncReceivers()
{
    if (!hasReceivers()) {
        return;
    }

    sendLayoutIfChanged();

    for (const Pane* pane : m_session.panes()) {
        sendPaneMetaIfChanged(pane->id());
    }
}

QJsonObject Server::attachResult()
{
    // The attach result carries the full state; later changes are notifications.
    const protocol::Layout layout = m_session.layout();
    m_sentLayout = layout;
    m_sentMeta.clear();
    QJsonArray panes;

    for (const Pane* pane : m_session.panes()) {
        const protocol::PaneMeta meta = pane->meta();
        m_sentMeta[pane->id()] = meta;
        panes.append(meta.toJson());
    }

    return QJsonObject{
        {QStringLiteral("layout"), protocol::toJson(layout)},
        {QStringLiteral("panes"), panes},
    };
}

Server::Result Server::handleList(const QJsonObject& /*params*/)
{
    QJsonArray panes;

    for (const Pane* pane : m_session.panes()) {
        QJsonObject meta = pane->meta().toJson();
        meta.insert(QStringLiteral("fg_comm"), pane->foregroundCommand());
        panes.append(meta);
    }

    return QJsonObject{
        {QStringLiteral("layout"), protocol::toJson(m_session.layout())},
        {QStringLiteral("panes"), panes},
    };
}

namespace {

// What tab.create says about a tab, or one of its "subtabs": an optional
// name, color, icon and background, and an optional layout to build
// instead of a single pane.
std::expected<Session::TabSpec, RpcError> tabSpecFromJson(const QJsonObject& params)
{
    auto name = protocol::optionalString(params, QLatin1StringView("name"), kMaxShortText);
    auto color = protocol::optionalString(params, QLatin1StringView("color"), kMaxShortText);
    auto icon = protocol::optionalString(params, QLatin1StringView("icon"), kMaxShortText);
    auto background = protocol::optionalString(params, QLatin1StringView("background"), kMaxShortText);
    auto cwd = protocol::optionalString(params, QLatin1StringView("cwd"), protocol::kMaxTemplateText);

    if (!name) {
        return std::unexpected(invalidParams(name.error()));
    }

    if (!color) {
        return std::unexpected(invalidParams(color.error()));
    }

    if (color->has_value() && !(*color)->isEmpty() && !protocol::isTabColor(**color)) {
        return std::unexpected(invalidParams(QStringLiteral("unknown tab color \"%1\"").arg(**color)));
    }

    if (!icon) {
        return std::unexpected(invalidParams(icon.error()));
    }

    if (icon->has_value() && !(*icon)->isEmpty() && !protocol::isTabIcon(**icon)) {
        return std::unexpected(invalidParams(QStringLiteral("a tab icon is one character")));
    }

    if (!background) {
        return std::unexpected(invalidParams(background.error()));
    }

    if (background->has_value() && !(*background)->isEmpty() && !protocol::isTabBackground(**background)) {
        return std::unexpected(invalidParams(QStringLiteral("a tab background is a short name")));
    }

    if (!cwd) {
        return std::unexpected(invalidParams(cwd.error()));
    }

    // Not stat-ed (a dead network mount would hang the daemon): a cwd that
    // is gone is left to the child's own fallback, like a pane's.
    if (cwd->has_value() && !(*cwd)->isEmpty() && !QDir::isAbsolutePath(**cwd)) {
        return std::unexpected(invalidParams(QStringLiteral("a tab cwd must be an absolute path")));
    }

    Session::TabSpec spec{
        .layout = std::nullopt,
        .name = name->value_or(QString()),
        .color = color->value_or(QString()),
        .icon = icon->value_or(QString()),
        .background = background->value_or(QString()),
        .cwd = cwd->value_or(QString()),
    };

    if (const QJsonValue value = params.value(QLatin1String("layout")); !value.isUndefined() && !value.isNull()) {
        if (!value.isObject()) {
            return std::unexpected(invalidParams(QStringLiteral("layout must be an object")));
        }

        auto parsed = protocol::layoutTemplateFromJson(value.toObject());

        if (!parsed) {
            return std::unexpected(invalidParams(parsed.error()));
        }

        spec.layout = std::move(*parsed);
    }

    return spec;
}

} // namespace

Server::Result Server::handleTabCreate(const QJsonObject& params)
{
    auto cwdFrom = protocol::optionalId(params, QLatin1StringView("cwd_from_pane"));
    auto parent = protocol::optionalId(params, QLatin1StringView("parent"));
    const auto spec = tabSpecFromJson(params);

    if (!cwdFrom) {
        return std::unexpected(invalidParams(cwdFrom.error()));
    }

    if (!parent) {
        return std::unexpected(invalidParams(parent.error()));
    }

    if (!spec) {
        return std::unexpected(spec.error());
    }

    // Tabs opened with it, as its subtabs.
    std::vector<Session::TabSpec> subtabs;

    if (const QJsonValue value = params.value(QLatin1String("subtabs")); !value.isUndefined() && !value.isNull()) {
        const QJsonArray list = value.toArray();

        if (!value.isArray() || list.size() > protocol::kMaxTabSubtabs) {
            return std::unexpected(invalidParams(QStringLiteral("subtabs must be a list of at most %1 tabs").arg(protocol::kMaxTabSubtabs)));
        }

        for (const auto& entry : list) {
            if (!entry.isObject()) {
                return std::unexpected(invalidParams(QStringLiteral("a subtab must be an object")));
            }

            auto subtab = tabSpecFromJson(entry.toObject());

            if (!subtab) {
                return std::unexpected(subtab.error());
            }

            subtabs.push_back(std::move(*subtab));
        }
    }

    const auto added = m_session.createTab(*cwdFrom, *spec, parent->value_or(0), subtabs);

    return added.transform([](const Session::NewTab& created) {
        return QJsonValue(QJsonObject{
            {QStringLiteral("tab"), static_cast<qint64>(created.tab)},
            {QStringLiteral("pane"), static_cast<qint64>(created.pane)},
        });
    });
}

Server::Result Server::handleTabCloseInfo(const QJsonObject& params)
{
    auto tab = protocol::requireId(params, QLatin1StringView("tab"));

    if (!tab) {
        return std::unexpected(invalidParams(tab.error()));
    }

    // Every existing tab has at least one pane.
    const std::vector<protocol::PaneId> panes = m_session.panesOfTab(*tab);

    if (panes.empty()) {
        return std::unexpected(RpcError::make(ErrorCode::NoSuchTab, QStringLiteral("no tab %1").arg(*tab)));
    }

    QJsonArray running;
    QSet<QString> seen;

    for (const protocol::PaneId id : panes) {
        const Pane* pane = m_session.pane(id);

        if (pane == nullptr || pane->foregroundIsShell()) {
            continue;
        }

        const QString command = pane->foregroundCommand();

        if (!command.isEmpty() && !seen.contains(command)) {
            seen.insert(command);
            running.append(command);
        }
    }

    return QJsonObject{
        {QStringLiteral("panes"), static_cast<qint64>(panes.size())},
        {QStringLiteral("running"), running},
    };
}

Server::Result Server::handlePaneMove(const QJsonObject& params)
{
    auto pane = protocol::requireId(params, QLatin1StringView("pane"));
    auto target = protocol::optionalId(params, QLatin1StringView("target"));
    auto tab = protocol::optionalId(params, QLatin1StringView("tab"));
    auto newTab = protocol::optionalBool(params, QLatin1StringView("new_tab"), false);
    auto subtab = protocol::optionalBool(params, QLatin1StringView("subtab"), false);

    if (!pane) {
        return std::unexpected(invalidParams(pane.error()));
    }

    if (!target) {
        return std::unexpected(invalidParams(target.error()));
    }

    if (!tab) {
        return std::unexpected(invalidParams(tab.error()));
    }

    if (!newTab) {
        return std::unexpected(invalidParams(newTab.error()));
    }

    if (!subtab) {
        return std::unexpected(invalidParams(subtab.error()));
    }

    // Exactly one destination: beside a pane, into a tab, or a tab of its own.
    if ((target->has_value() ? 1 : 0) + (tab->has_value() ? 1 : 0) + (*newTab ? 1 : 0) != 1) {
        return std::unexpected(invalidParams(QStringLiteral("one of 'target', 'tab' or 'new_tab' is needed")));
    }

    const auto done = [] {
        return QJsonValue(QJsonObject{});
    };

    if (*newTab) {
        return m_session.movePaneToNewTab(*pane, *subtab).transform([](protocol::TabId created) {
            return QJsonValue(QJsonObject{{QStringLiteral("tab"), static_cast<qint64>(created)}});
        });
    }

    if (const std::optional<std::uint64_t> destination = *tab; destination) {
        return m_session.movePaneToTab(*pane, *destination).transform(done);
    }

    // The one destination left (checked above); the lookup keeps that plain.
    const std::optional<std::uint64_t> beside = *target;

    if (!beside) {
        return std::unexpected(invalidParams(QStringLiteral("one of 'target', 'tab' or 'new_tab' is needed")));
    }

    static constexpr std::array<std::pair<QLatin1StringView, Session::PanePlace>, 5> kPlaces = {{
        {QLatin1StringView("left"), Session::PanePlace::Left},
        {QLatin1StringView("right"), Session::PanePlace::Right},
        {QLatin1StringView("up"), Session::PanePlace::Up},
        {QLatin1StringView("down"), Session::PanePlace::Down},
        {QLatin1StringView("swap"), Session::PanePlace::Swap},
    }};

    const QString place = params.value(QLatin1String("place")).toString();
    const auto* found = std::ranges::find(kPlaces, place, &std::pair<QLatin1StringView, Session::PanePlace>::first);

    if (found == kPlaces.end()) {
        return std::unexpected(invalidParams(QStringLiteral("'place' must be \"left\", \"right\", \"up\", \"down\" or \"swap\"")));
    }

    return m_session.movePane(*pane, *beside, found->second).transform(done);
}

Server::Result Server::handlePaneSplit(const QJsonObject& params)
{
    auto pane = protocol::requireId(params, QLatin1StringView("pane"));
    const QString direction = params.value(QLatin1String("direction")).toString();

    if (!pane) {
        return std::unexpected(invalidParams(pane.error()));
    }

    // right/down put the new pane after this one, left/up before it.
    const bool vertical = direction == QLatin1String("down") || direction == QLatin1String("up");
    const bool before = direction == QLatin1String("left") || direction == QLatin1String("up");

    if (!vertical && !before && direction != QLatin1String("right")) {
        return std::unexpected(invalidParams(QStringLiteral("'direction' must be \"right\", \"down\", \"left\" or \"up\"")));
    }

    const protocol::Orientation orientation = vertical ? protocol::Orientation::Vertical : protocol::Orientation::Horizontal;

    return m_session.splitPane(*pane, orientation, before).transform([](protocol::PaneId created) {
        return QJsonValue(QJsonObject{{QStringLiteral("pane"), static_cast<qint64>(created)}});
    });
}

Server::Result Server::handlePaneInfo(const QJsonObject& params)
{
    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    const Pane& target = **pane;
    const auto foreground = target.foregroundCommand();

    return QJsonObject{
        {QStringLiteral("shell_pid"), static_cast<qint64>(target.pid())},
        {QStringLiteral("fg_comm"), foreground},
        {QStringLiteral("fg_is_shell"), target.foregroundIsShell()},
        {QStringLiteral("cwd"), target.currentDirectory()},
        {QStringLiteral("title"), target.title()},
    };
}

Server::Result Server::handlePaneResize(const QJsonObject& params)
{
    auto pane = paneFromParams(params);

    // Within the grid the screen.update decoders accept.
    auto cols = protocol::requireInt(params, QLatin1StringView("cols"), 1, protocol::kMaxGridCols);
    auto rows = protocol::requireInt(params, QLatin1StringView("rows"), 1, protocol::kMaxGridRows);
    auto cellWidth = protocol::optionalInt(params, QLatin1StringView("cell_width"), 0, 1024);
    auto cellHeight = protocol::optionalInt(params, QLatin1StringView("cell_height"), 0, 1024);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    if (!cols || !rows || !cellWidth || !cellHeight) {
        return std::unexpected(invalidParams(QStringLiteral("invalid size")));
    }

    PtySize size;
    size.cols = static_cast<std::uint16_t>(*cols);
    size.rows = static_cast<std::uint16_t>(*rows);
    size.cellWidth = static_cast<std::uint16_t>(cellWidth->value_or(0));
    size.cellHeight = static_cast<std::uint16_t>(cellHeight->value_or(0));
    (*pane)->resize(size);
    return QJsonObject{};
}

Server::Result Server::handleSetRatios(const QJsonObject& params)
{
    auto node = protocol::requireId(params, QLatin1StringView("node"));
    const QJsonArray values = params.value(QLatin1String("ratios")).toArray();

    if (!node || values.size() < 2 || values.size() > protocol::kMaxSplitChildren) {
        return std::unexpected(invalidParams(QStringLiteral("invalid ratios")));
    }

    std::vector<double> ratios;

    for (const auto& value : values) {
        if (!value.isDouble()) {
            return std::unexpected(invalidParams(QStringLiteral("ratios must be numbers")));
        }

        ratios.push_back(value.toDouble());
    }

    return m_session.setRatios(*node, ratios).transform([] {
        return QJsonValue(QJsonObject{});
    });
}

Server::Result Server::handleDump(const QJsonObject& params)
{
    auto pane = paneFromParams(params);
    auto scrollback = protocol::optionalBool(params, QLatin1StringView("scrollback"), false);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    if (!scrollback) {
        return std::unexpected(invalidParams(scrollback.error()));
    }

    const std::optional<QString> text = (*pane)->terminal().plainText(*scrollback);

    // Stopped while it was produced: it couldn't be sent anyway.
    if (!text) {
        return std::unexpected(RpcError::make(ErrorCode::InternalError, QStringLiteral("result too large")));
    }

    return QJsonObject{{QStringLiteral("text"), *text}};
}

Server::Result Server::handleAgentNotify(const QJsonObject& params)
{
    auto pane = paneFromParams(params);
    auto stateName = protocol::requireString(params, QLatin1StringView("state"), 32);
    auto agent = protocol::optionalString(params, QLatin1StringView("agent"), protocol::kMaxAgentName);
    auto message = protocol::optionalString(params, QLatin1StringView("message"), protocol::kMaxAgentMessage);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    if (!stateName || !agent || !message) {
        return std::unexpected(invalidParams(QStringLiteral("invalid agent report")));
    }

    const auto state = protocol::agentStateFromString(*stateName);

    if (!state) {
        return std::unexpected(invalidParams(QStringLiteral("unknown state '%1'").arg(*stateName)));
    }

    (*pane)->reportAgentState(*state, agent->value_or(QString()), message->value_or(QString()));
    return QJsonObject{};
}

Server::Result Server::handleSendText(const QJsonObject& params)
{
    auto pane = paneFromParams(params);

    // Up to 1 MiB of text per request (UTF-16 code units).
    auto text = protocol::requireString(params, QLatin1StringView("text"), qsizetype{1024} * 1024);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    if (!text) {
        return std::unexpected(invalidParams(text.error()));
    }

    // Raw bytes, as if typed; no bracketed-paste framing.
    (*pane)->sendInput(text->toUtf8());
    return QJsonObject{};
}

Server::Result Server::handleReadRows(const QJsonObject& params)
{
    auto request = protocol::ReadRowsRequest::fromJson(params);

    if (!request) {
        return std::unexpected(invalidParams(request.error()));
    }

    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    return (*pane)->terminal().readRows(request->from, request->count).toJson();
}

Server::Result Server::handleSelectionText(const QJsonObject& params)
{
    auto request = protocol::SelectionRequest::fromJson(params);

    if (!request) {
        return std::unexpected(invalidParams(request.error()));
    }

    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    const std::optional<QString> text = (*pane)->terminal().selectionText(request->start, request->end, request->rectangle, request->historyDropped);

    // As in handleDump.
    if (!text) {
        return std::unexpected(RpcError::make(ErrorCode::InternalError, QStringLiteral("result too large")));
    }

    return QJsonObject{{QStringLiteral("text"), *text}};
}

Server::Result Server::handleSearch(const QJsonObject& params)
{
    auto text = protocol::requireString(params, QLatin1StringView("text"), protocol::kMaxSearchText);

    if (!text) {
        return std::unexpected(invalidParams(text.error()));
    }

    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    return (*pane)->terminal().search(*text).toJson();
}

Server::Result Server::handlePromptRow(const QJsonObject& params)
{
    auto from = protocol::optionalInt(params, QLatin1StringView("row"), 0, std::numeric_limits<std::uint32_t>::max());
    auto dropped = protocol::optionalInt(params, QLatin1StringView("history_dropped"), 0, protocol::kMaxSafeInteger);
    const QString direction = params.value(QLatin1String("direction")).toString();
    const bool backward = direction == QLatin1String("previous");

    if (!from) {
        return std::unexpected(invalidParams(from.error()));
    }

    if (!dropped) {
        return std::unexpected(invalidParams(dropped.error()));
    }

    if (!backward && direction != QLatin1String("next")) {
        return std::unexpected(invalidParams(QStringLiteral("'direction' must be \"previous\" or \"next\"")));
    }

    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    const std::optional<std::uint64_t> numbering = dropped->transform([](qint64 value) {
        return static_cast<std::uint64_t>(value);
    });

    const std::optional<std::uint32_t> start = from->transform([](qint64 value) {
        return static_cast<std::uint32_t>(value);
    });

    const VtTerminal::PromptRow found = (*pane)->terminal().promptRow(start, backward, numbering);
    QJsonObject result{{QStringLiteral("history_dropped"), static_cast<qint64>(found.historyDropped)}};

    if (found.row) {
        result.insert(QStringLiteral("row"), static_cast<qint64>(*found.row));
    }

    return result;
}

Server::Result Server::handleCommandText(const QJsonObject& params)
{
    auto row = protocol::optionalInt(params, QLatin1StringView("row"), 0, std::numeric_limits<std::uint32_t>::max());
    auto dropped = protocol::optionalInt(params, QLatin1StringView("history_dropped"), 0, protocol::kMaxSafeInteger);
    const QString part = params.value(QLatin1String("part")).toString();
    const bool output = part == QLatin1String("output");

    if (!row) {
        return std::unexpected(invalidParams(row.error()));
    }

    if (!dropped) {
        return std::unexpected(invalidParams(dropped.error()));
    }

    if (!output && part != QLatin1String("command")) {
        return std::unexpected(invalidParams(QStringLiteral("'part' must be \"command\" or \"output\"")));
    }

    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    const std::optional<std::uint32_t> from = row->transform([](qint64 value) {
        return static_cast<std::uint32_t>(value);
    });

    const std::optional<std::uint64_t> numbering = dropped->transform([](qint64 value) {
        return static_cast<std::uint64_t>(value);
    });

    const auto wanted = output ? VtTerminal::CommandPart::Output : VtTerminal::CommandPart::Command;
    return QJsonObject{{QStringLiteral("text"), (*pane)->terminal().commandText(wanted, from, numbering)}};
}

Server::Result Server::handleHyperlink(const QJsonObject& params)
{
    auto request = protocol::CellRequest::fromJson(params);

    if (!request) {
        return std::unexpected(invalidParams(request.error()));
    }

    auto pane = paneFromParams(params);

    if (!pane) {
        return std::unexpected(pane.error());
    }

    return (*pane)->terminal().hyperlinkAt(request->cell, request->historyDropped).toJson();
}

std::expected<Pane*, RpcError> Server::paneFromParams(const QJsonObject& params) const
{
    auto id = protocol::requireId(params, QLatin1StringView("pane"));

    if (!id) {
        return std::unexpected(invalidParams(id.error()));
    }

    Pane* pane = m_session.pane(*id);

    if (pane == nullptr) {
        return std::unexpected(RpcError::make(ErrorCode::NoSuchPane, QStringLiteral("no pane %1").arg(*id)));
    }

    return pane;
}

void Server::notifyAttached(QAnyStringView methodName, const QJsonObject& params)
{
    if (m_attached) {
        m_attached->sendNotification(methodName, params);
    }

    for (const QPointer<ClientConnection>& mirror : m_mirrors) {
        if (mirror) {
            mirror->sendNotification(methodName, params);
        }
    }
}

void Server::sendEffect(protocol::PaneId pane, int slot, Effect effect)
{
    if (m_effectTimer->isActive()) {
        m_pendingEffects.insert_or_assign(std::pair{pane, slot}, std::move(effect));
        return;
    }

    deliverEffect(effect);
    m_effectTimer->start();
}

void Server::deliverEffect(const Effect& effect)
{
    if (!effect.guiOnly) {
        notifyAttached(effect.method, effect.params);
    } else if (m_attached) {
        m_attached->sendNotification(effect.method, effect.params);
    }
}

void Server::flushEffects()
{
    const std::map<std::pair<protocol::PaneId, int>, Effect> pending = std::exchange(m_pendingEffects, {});

    // Nothing came in since the last one went out: the next goes out at once.
    if (pending.empty() || m_shuttingDown) {
        return;
    }

    for (const auto& [key, effect] : pending) {
        // A pane that closed in the meantime is no longer the clients' concern.
        if (m_session.pane(key.first) != nullptr) {
            deliverEffect(effect);
        }
    }

    m_effectTimer->start();
}

void Server::sendLayoutIfChanged()
{
    if (!hasReceivers()) {
        return;
    }

    protocol::Layout layout = m_session.layout();

    if (m_sentLayout && *m_sentLayout == layout) {
        return;
    }

    notifyAttached(method::kLayoutChanged, protocol::toJson(layout));
    m_sentLayout = std::move(layout);

    // A pane the clients have never been told about (a new tab, split or
    // subtab) gets its first pane.meta now: nothing else may change for it
    // (a shell that sets no title), and without one the clients don't know
    // its directory.
    for (const Pane* pane : m_session.panes()) {
        if (!m_sentMeta.contains(pane->id())) {
            sendPaneMetaIfChanged(pane->id());
        }
    }
}

void Server::sendPaneMetaIfChanged(protocol::PaneId paneId)
{
    const Pane* pane = m_session.pane(paneId);

    if (!hasReceivers() || pane == nullptr) {
        return;
    }

    protocol::PaneMeta meta = pane->meta();
    const auto sent = m_sentMeta.find(paneId);

    if (sent != m_sentMeta.end() && sent->second == meta) {
        return;
    }

    notifyAttached(method::kPaneMeta, meta.toJson());
    m_sentMeta[paneId] = std::move(meta);
}

} // namespace matute::daemon
