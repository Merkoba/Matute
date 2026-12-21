// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/daemon_client.h"

#include "version.h"
#include "client/theme.h"
#include "common/logging.h"
#include "common/peer_credentials.h"
#include "common/runtime_paths.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <cerrno>
#include <csignal>
#include <utility>

namespace matute::client {

namespace method = protocol::method;

namespace {

// How often restartDaemon() checks whether the old daemon exited.
constexpr int kRestartPollMs = 100;

protocol::RpcError connectionError(const QString& message)
{
    return protocol::RpcError::make(protocol::ErrorCode::InternalError, message);
}

// session.attach's "environment": the desktop session's variables as this
// GUI has them, null for one it doesn't have (the daemon unsets it in new
// panes rather than keep one from an earlier session).
QJsonObject sessionEnvironment()
{
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    QJsonObject out;

    for (const QLatin1StringView name : protocol::kSessionEnvironment) {
        const QString key = name.toString();
        out.insert(key, environment.contains(key) ? QJsonValue(environment.value(key)) : QJsonValue(QJsonValue::Null));
    }

    return out;
}

// The command name of a process (/proc/<pid>/comm), empty if it's gone.
QString processName(pid_t pid)
{
    QFile file(QStringLiteral("/proc/%1/comm").arg(pid));

    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    return QString::fromUtf8(file.readAll()).trimmed();
}

// Whether a /proc comm value names a Matute daemon: "matuted", or what the
// Nix package runs behind its Qt wrapper, ".matuted-wrapped" (the kernel
// keeps 15 characters of the executable's name).
bool isDaemonName(const QString& name)
{
    return name == QLatin1String("matuted") || name == QLatin1String(".matuted-wrappe");
}

} // namespace

DaemonClient::DaemonClient(QObject* parent)
    : QObject(parent)
    , m_socket(new QLocalSocket(this))
    , m_daemonProcess(new QProcess(this))
    , m_retryTimer(new QTimer(this))
    , m_restartTimer(new QTimer(this))
    , m_attachTimer(new QTimer(this))
{
    m_retryTimer->setSingleShot(true);
    m_retryTimer->setInterval(kRetryMs);
    m_restartTimer->setInterval(kRestartPollMs);
    m_attachTimer->setSingleShot(true);
    m_attachTimer->setInterval(kAttachTimeoutMs);
    connect(m_restartTimer, &QTimer::timeout, this, &DaemonClient::checkOldDaemonGone);

    // The daemon took the connection but never answered: the state (and the
    // card's text) first, then the abort, whose disconnect schedules the retry.
    connect(m_attachTimer, &QTimer::timeout, this, [this] {
        if (m_state != State::Attaching) {
            return;
        }

        qCWarning(lcIpc) << "the daemon did not answer within" << kAttachTimeoutMs << "ms";
        setState(State::Disconnected, QStringLiteral("The Matute daemon accepted the connection but did not answer."));
        m_socket->abort();
    });

    // Each retry may start the daemon again (it could have crashed).
    connect(m_retryTimer, &QTimer::timeout, this, &DaemonClient::start);

    connect(m_socket, &QLocalSocket::connected, this, &DaemonClient::onConnected);
    connect(m_socket, &QLocalSocket::errorOccurred, this, &DaemonClient::onSocketError);
    connect(m_socket, &QLocalSocket::disconnected, this, &DaemonClient::onDisconnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &DaemonClient::onReadyRead);

    // `matuted --detach` returns once the daemon accepts connections.
    connect(m_daemonProcess, &QProcess::finished, this, [this](int exitCode) {
        qCDebug(lcIpc) << "matuted --detach exited with" << exitCode;
        connectNow();
    });

    connect(m_daemonProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            qCWarning(lcIpc) << "could not start" << daemonPath();
            setState(State::Disconnected, QStringLiteral("could not start %1").arg(daemonPath()));
            scheduleRetry();
        }
    });
}

DaemonClient::~DaemonClient()
{
    // Don't call back into a half-destroyed owner.
    m_pending.clear();
    m_socket->disconnect(this);
}

void DaemonClient::start()
{
    m_startedDaemon = false;
    connectNow();
}

void DaemonClient::stop()
{
    m_stopped = true;
    m_retryTimer->stop();
    m_restartTimer->stop();
    m_socket->abort();
}

void DaemonClient::reconnect()
{
    if (m_state == State::Attached || m_state == State::Incompatible || m_restartTimer->isActive()) {
        return;
    }

    // Leaving TakenOver: connectNow() refuses to run from it.
    m_state = State::Disconnected;
    start();
}

std::expected<void, QString> DaemonClient::restartDaemon()
{
    if (m_state != State::Incompatible || m_restartTimer->isActive()) {
        return std::unexpected(QStringLiteral("there is no incompatible daemon to restart"));
    }

    if (m_daemonPid <= 0) {
        return std::unexpected(QStringLiteral("the old daemon's process id is unknown"));
    }

    // Only ever signal a matuted (the pid could in theory have been reused).
    const QString name = processName(m_daemonPid);

    if (!isDaemonName(name)) {
        return std::unexpected(QStringLiteral("process %1 is not matuted (it is \"%2\")").arg(m_daemonPid).arg(name));
    }

    if (::kill(m_daemonPid, SIGTERM) != 0) {
        return std::unexpected(SysError::fromErrno(QStringLiteral("kill(%1)").arg(m_daemonPid)).message());
    }

    qCInfo(lcIpc) << "stopping the incompatible daemon" << m_daemonPid;
    m_socket->abort();
    m_restartPolls = kRestartWaitMs / kRestartPollMs;
    setState(State::StartingDaemon, QStringLiteral("Stopping the old daemon…"));
    m_restartTimer->start();
    return {};
}

void DaemonClient::checkOldDaemonGone()
{
    // kill(pid, 0) fails with ESRCH once the process is gone (it's not our
    // child, so there is no zombie to reap).
    const bool gone = ::kill(m_daemonPid, 0) != 0 && errno == ESRCH;

    if (gone) {
        m_restartTimer->stop();
        m_daemonPid = 0;
        start();
        return;
    }

    if (--m_restartPolls <= 0) {
        m_restartTimer->stop();
        setState(State::Incompatible, QStringLiteral("The old Matute daemon (pid %1) did not exit.").arg(m_daemonPid));
    }
}

void DaemonClient::setIncompatible(const QString& detail)
{
    qCWarning(lcIpc) << "incompatible daemon:" << detail;
    m_retryTimer->stop();
    setState(State::Incompatible, detail);
    m_socket->abort();
}

QString DaemonClient::daemonPath()
{
    QString overridden = qEnvironmentVariable("MATUTE_DAEMON");

    if (!overridden.isEmpty()) {
        return overridden;
    }

    const QString dir = QCoreApplication::applicationDirPath();

    for (const QString& candidate : {dir + QStringLiteral("/matuted"), dir + QStringLiteral("/../daemon/matuted")}) {
        if (QFileInfo(candidate).isExecutable()) {
            return QFileInfo(candidate).canonicalFilePath();
        }
    }

    const QString found = QStandardPaths::findExecutable(QStringLiteral("matuted"));
    return found.isEmpty() ? QStringLiteral("matuted") : found;
}

void DaemonClient::request(QAnyStringView methodName, const QJsonObject& params, Callback callback)
{
    if (m_socket->state() != QLocalSocket::ConnectedState) {
        if (callback) {
            callback(std::unexpected(connectionError(QStringLiteral("not connected"))));
        }

        return;
    }

    const protocol::RpcId id = m_nextId++;

    if (callback) {
        m_pending.emplace(id, std::move(callback));
    }

    sendFrame(protocol::encodeRequest(id, methodName, params));
}

void DaemonClient::notify(QAnyStringView methodName, const QJsonObject& params)
{
    if (m_state != State::Attached) {
        return;
    }

    // A daemon that stopped reading (stopped, hung) while keys, mouse moves
    // and pastes keep coming.
    if (m_socket->bytesToWrite() > kMaxQueuedInput) {
        if (!std::exchange(m_droppingInput, true)) {
            qCWarning(lcIpc) << "the daemon is not reading its input:" << m_socket->bytesToWrite() << "bytes queued; dropping input";
        }

        return;
    }

    m_droppingInput = false;
    sendFrame(protocol::encodeNotification(methodName, params));
}

qint64 DaemonClient::queuedBytes() const
{
    return m_socket->bytesToWrite();
}

void DaemonClient::connectNow()
{
    if (m_stopped || m_state == State::TakenOver || m_state == State::Incompatible) {
        return;
    }

    // Aborting a live socket emits disconnected(), which schedules a retry;
    // this attempt replaces it.
    m_socket->abort();
    m_retryTimer->stop();
    m_decoder = protocol::FrameDecoder();
    setState(m_startedDaemon ? State::StartingDaemon : State::Connecting);
    m_socket->connectToServer(clientSocketPath());
}

void DaemonClient::setState(State state, const QString& detail)
{
    const bool changed = state != m_state || detail != m_detail;
    m_state = state;
    m_detail = detail;

    // Only the wait for hello and session.attach is timed.
    if (state != State::Attaching) {
        m_attachTimer->stop();
    }

    if (changed) {
        Q_EMIT stateChanged(state);
    }
}

void DaemonClient::scheduleRetry()
{
    if (!m_stopped && m_state != State::TakenOver && m_state != State::Incompatible && !m_retryTimer->isActive()) {
        m_retryTimer->start();
    }
}

void DaemonClient::startDaemon()
{
    m_startedDaemon = true;
    setState(State::StartingDaemon);
    qCInfo(lcIpc) << "starting" << daemonPath();
    m_daemonProcess->start(daemonPath(), {QStringLiteral("--detach")});
}

void DaemonClient::onConnected()
{
    setState(State::Attaching);
    m_attachTimer->start();

    // Remember who we talk to, so an incompatible daemon can be restarted
    // even if it is too old to tell us its pid.
    const auto peer = peerCredentials(static_cast<int>(m_socket->socketDescriptor()));
    m_daemonPid = peer ? peer->pid : 0;

    const QJsonObject hello{
        {QStringLiteral("protocol_version"), protocol::kProtocolVersion},
        {QStringLiteral("client"), QStringLiteral("gui")},
        {QStringLiteral("client_version"), QStringLiteral(MATUTE_VERSION)},
    };

    request(method::kHello, hello, [this](const Reply& reply) {
        if (!reply) {
            if (reply.error().code == static_cast<int>(protocol::ErrorCode::VersionMismatch)) {
                const QJsonObject data = reply.error().data.toObject();

                const QString detail = QStringLiteral("The running Matute daemon (version %1, protocol %2) is not compatible with this Matute "
                                                      "(version %3, protocol %4).")
                                           .arg(data.value(QLatin1String("daemon_version")).toString())
                                           .arg(data.value(QLatin1String("protocol_version")).toInt())
                                           .arg(QStringLiteral(MATUTE_VERSION))
                                           .arg(protocol::kProtocolVersion);

                setIncompatible(detail);
            }

            return;
        }

        QJsonObject attach = theme::sessionSettings();
        attach.insert(QStringLiteral("create_tab_if_empty"), true);
        attach.insert(QStringLiteral("screen_encoding"), QStringLiteral("binary"));
        attach.insert(QStringLiteral("environment"), sessionEnvironment());

        request(method::kSessionAttach, attach, [this](const Reply& attachReply) {
            // The daemon accepted our protocol version but not the attach
            // (or the connection dropped meanwhile, which just retries).
            if (!attachReply) {
                if (m_state == State::Attaching && m_socket->state() == QLocalSocket::ConnectedState) {
                    setIncompatible(
                        QStringLiteral("The running Matute daemon refused to attach this window (%1). It may be from another version of Matute.")
                            .arg(attachReply.error().message)
                    );
                }

                return;
            }

            const QJsonObject result = attachReply->toObject();
            auto layout = protocol::layoutFromJson(result.value(QLatin1String("layout")).toObject());

            if (!layout) {
                setIncompatible(QStringLiteral("The running Matute daemon sent a layout this window can't read (%1).").arg(layout.error()));
                return;
            }

            QList<QJsonObject> panes;

            for (const auto& pane : result.value(QLatin1String("panes")).toArray()) {
                panes.append(pane.toObject());
            }

            m_startedDaemon = false;
            setState(State::Attached);
            Q_EMIT attached(*layout, panes);
        });
    });
}

void DaemonClient::onSocketError()
{
    const QLocalSocket::LocalSocketError error = m_socket->error();
    qCDebug(lcIpc) << "socket error" << error << m_socket->errorString();

    // Not yet connected: no daemon, or a stale socket. Start one (once).
    const bool connecting = m_state == State::Connecting || m_state == State::StartingDaemon;
    const bool noDaemon = error == QLocalSocket::ServerNotFoundError || error == QLocalSocket::ConnectionRefusedError;

    if (connecting && noDaemon && !m_startedDaemon) {
        startDaemon();
        return;
    }

    if (connecting) {
        setState(State::Disconnected, m_socket->errorString());
        scheduleRetry();
    }
}

void DaemonClient::onDisconnected()
{
    failPending(QStringLiteral("disconnected"));

    if (m_state == State::TakenOver || m_state == State::Incompatible) {
        return;
    }

    qCInfo(lcIpc) << "lost the daemon connection";

    // A daemon that went away may need starting again. Already disconnected
    // (the attach timeout aborts after saying why): that reason stays.
    m_startedDaemon = false;
    setState(State::Disconnected, m_state == State::Disconnected ? m_detail : QString());
    scheduleRetry();
}

void DaemonClient::onReadyRead()
{
    m_decoder.feed(m_socket->readAll());

    // A handler may drop the connection (takeover, incompatible attach);
    // frames still buffered from it must not reach the window.
    while (m_socket->state() == QLocalSocket::ConnectedState) {
        auto frame = m_decoder.next();

        if (!frame) {
            qCWarning(lcIpc) << "protocol error from the daemon:" << protocol::describe(frame.error());
            m_socket->abort();
            return;
        }

        if (!*frame) {
            return;
        }

        // Binary frames carry screen updates (we asked for them at attach).
        if ((*frame)->kind == protocol::FrameKind::Binary) {
            auto update = protocol::ScreenUpdate::fromBinary((*frame)->payload);

            if (update) {
                Q_EMIT screenUpdate(*update);
            } else {
                qCWarning(lcIpc) << "dropping an invalid screen update:" << update.error();
            }

            continue;
        }

        auto message = protocol::parseMessage((*frame)->payload);

        if (!message) {
            qCWarning(lcIpc) << "malformed message from the daemon:" << message.error();
            continue;
        }

        handleMessage(*message);
    }
}

void DaemonClient::handleMessage(const protocol::Message& message)
{
    if (const auto* notification = std::get_if<protocol::Notification>(&message)) {
        handleNotification(*notification);
        return;
    }

    const auto* response = std::get_if<protocol::Response>(&message);

    if (response == nullptr) {
        return;
    }

    const auto pending = m_pending.find(response->id);

    if (pending == m_pending.end()) {
        return;
    }

    // The callback may send new requests; take it out first.
    Callback callback = std::move(pending->second);
    m_pending.erase(pending);
    callback(response->outcome);
}

void DaemonClient::handleNotification(const protocol::Notification& notification)
{
    const QString& name = notification.method;
    const QJsonObject& params = notification.params;

    if (name == method::kScreenUpdate) {
        auto update = protocol::ScreenUpdate::fromJson(params);

        if (update) {
            Q_EMIT screenUpdate(*update);
        } else {
            qCWarning(lcIpc) << "dropping an invalid screen update:" << update.error();
        }
    } else if (name == method::kLayoutChanged) {
        auto layout = protocol::layoutFromJson(params);

        if (layout) {
            Q_EMIT layoutChanged(*layout);
        } else {
            qCWarning(lcIpc) << "dropping an invalid layout:" << layout.error();
        }
    } else if (name == method::kPaneMeta) {
        Q_EMIT paneMeta(params);
    } else if (name == method::kPaneBell) {
        Q_EMIT paneBell(static_cast<protocol::PaneId>(params.value(QLatin1String("pane")).toInteger()));
    } else if (name == method::kPaneClipboard) {
        const bool primary = params.value(QLatin1String("location")).toString() == QLatin1String("primary");

        Q_EMIT paneClipboard(
            static_cast<protocol::PaneId>(params.value(QLatin1String("pane")).toInteger()),
            primary,
            params.value(QLatin1String("text")).toString()
        );
    } else if (name == method::kPaneNotification) {
        Q_EMIT paneNotification(
            static_cast<protocol::PaneId>(params.value(QLatin1String("pane")).toInteger()),
            params.value(QLatin1String("title")).toString(),
            params.value(QLatin1String("body")).toString(),
            params.value(QLatin1String("from_agent")).toBool()
        );
    } else if (name == method::kSessionDetached) {
        const QString reason = params.value(QLatin1String("reason")).toString();
        qCInfo(lcIpc) << "detached by the daemon:" << reason;

        if (reason == QLatin1String("takeover")) {
            setState(State::TakenOver);
            m_socket->disconnectFromServer();
        }
    }
}

void DaemonClient::sendFrame(const QByteArray& json)
{
    auto frame = protocol::encodeFrame(protocol::FrameKind::Json, json);

    if (!frame) {
        qCWarning(lcIpc) << "message too large to send:" << json.size() << "bytes";
        return;
    }

    m_socket->write(*frame);
}

void DaemonClient::failPending(const QString& reason)
{
    // Callbacks may issue requests (which fail immediately); move them out first.
    std::map<protocol::RpcId, Callback> pending;
    pending.swap(m_pending);

    for (auto& [id, callback] : pending) {
        callback(std::unexpected(connectionError(reason)));
    }
}

} // namespace matute::client
