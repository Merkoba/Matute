// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/pane.h"

#include "version.h"
#include "common/logging.h"
#include "common/process_info.h"

#include <QDir>
#include <QFileInfo>
#include <QHostInfo>
#include <QProcessEnvironment>
#include <QSocketNotifier>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>

namespace matute::daemon {

namespace {

constexpr std::size_t kReadChunk = std::size_t{64} * 1024;

// How long after output the running program is looked up (checkProgram).
constexpr int kProgramCheckMs = 400;

// Environment for a new shell: the daemon's own with the GUI's session
// variables in place of its, plus Matute's variables.
QStringList shellEnvironment(protocol::PaneId id, const QString& socketPath, const EnvironmentOverrides& overrides)
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();

    for (const auto& [name, value] : overrides) {
        if (value) {
            environment.insert(name, *value);
        } else {
            environment.remove(name);
        }
    }

    environment.insert(QStringLiteral("MATUTE_SOCKET"), socketPath);
    environment.insert(QStringLiteral("MATUTE_PANE_ID"), QString::number(id));
    environment.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
    environment.insert(QStringLiteral("COLORTERM"), QStringLiteral("truecolor"));
    environment.insert(QStringLiteral("TERM_PROGRAM"), QStringLiteral("matute"));
    environment.insert(QStringLiteral("TERM_PROGRAM_VERSION"), QStringLiteral(MATUTE_VERSION));

    // Variables that only make sense for the daemon process itself.
    environment.remove(QStringLiteral("MATUTE_LOG_FILE"));
    environment.remove(QStringLiteral("MATUTE_SHELL"));

    stripWrapperEnvironment(environment);
    return environment.toStringList();
}

// A parsed OSC 7 value: the reporting host (empty or "localhost" for this
// machine) and the absolute path. Empty path for malformed values.
struct Osc7Location {
    QString host;
    QString path;
};

Osc7Location parseOsc7(const QString& raw)
{
    if (raw.startsWith(QLatin1Char('/'))) {
        return {.host = {}, .path = raw};
    }

    const QUrl url(raw, QUrl::StrictMode);

    if (raw.isEmpty() || !url.isValid() || url.scheme() != QLatin1String("file")) {
        return {};
    }

    const QString path = url.path(QUrl::FullyDecoded);

    if (!path.startsWith(QLatin1Char('/'))) {
        return {};
    }

    return {.host = url.host(), .path = path};
}

// Whether an OSC 7 host names this machine: empty, localhost or our
// hostname. Shells differ on short and qualified names ($HOSTNAME may be
// "box" while `hostname -f` says "box.lan"), so a host matches when one of
// the two is the other plus a domain; otherwise a local shell would show
// as remote.
bool isLocalHost(const QString& host)
{
    if (host.isEmpty() || host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0) {
        return true;
    }

    const QString local = QHostInfo::localHostName();

    if (local.isEmpty()) {
        return false;
    }

    const auto qualifies = [](const QString& longer, const QString& shorter) {
        return longer.size() > shorter.size() && longer.startsWith(shorter, Qt::CaseInsensitive) && longer.at(shorter.size()) == QLatin1Char('.');
    };

    return host.compare(local, Qt::CaseInsensitive) == 0 || qualifies(host, local) || qualifies(local, host);
}

} // namespace

void stripWrapperEnvironment(QProcessEnvironment& environment)
{
    const QString variable = QStringLiteral("MATUTE_WRAPPER_ENV");
    const QString wrapped = environment.value(variable);
    environment.remove(variable);

    for (const QString& entry : wrapped.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const qsizetype equals = entry.indexOf(QLatin1Char('='));
        const QString name = entry.left(equals);

        if (equals <= 0 || !environment.contains(name)) {
            continue;
        }

        const QStringList added = entry.sliced(equals + 1).split(QLatin1Char(':'), Qt::SkipEmptyParts);
        QStringList kept = environment.value(name).split(QLatin1Char(':'), Qt::SkipEmptyParts);

        kept.removeIf([&added](const QString& item) {
            return added.contains(item);
        });

        if (kept.isEmpty()) {
            environment.remove(name);
        } else {
            environment.insert(name, kept.join(QLatin1Char(':')));
        }
    }
}

QString decodeOsc7Path(const QString& raw)
{
    const Osc7Location location = parseOsc7(raw);
    return isLocalHost(location.host) ? location.path : QString();
}

std::optional<protocol::RemoteLocation> decodeOsc7Remote(const QString& raw)
{
    Osc7Location location = parseOsc7(raw);

    if (location.path.isEmpty() || isLocalHost(location.host)) {
        return std::nullopt;
    }

    return protocol::RemoteLocation{.host = std::move(location.host), .cwd = std::move(location.path)};
}

std::expected<std::unique_ptr<Pane>, QString> Pane::spawn(const PaneSpawnOptions& options)
{
    const QString shell = resolveShell(options.shell);
    SpawnSpec spec;
    spec.program = shell;

    // A leading '-' in argv[0] makes the shell a login shell.
    spec.arguments = {QLatin1Char('-') + QFileInfo(shell).fileName()};

    // A layout's exec pane: still a login shell, so the command sees the same
    // profile environment (PATH) as one typed into a pane.
    if (!options.command.isEmpty()) {
        spec.arguments.append({QStringLiteral("-c"), options.command});
    }

    spec.environment = shellEnvironment(options.id, options.socketPath, options.environment);
    spec.workingDirectory = options.workingDirectory.isEmpty() ? QDir::homePath() : options.workingDirectory;
    spec.fallbackDirectory = options.fallbackDirectory;
    spec.size = options.size;
    auto process = PtyProcess::spawn(spec);

    if (!process) {
        return std::unexpected(process.error().message());
    }

    // make_unique can't reach the private constructor.
    std::unique_ptr<Pane> pane(new Pane(options.id, std::move(*process), options.size));
    pane->m_shellName = QFileInfo(shell).fileName();
    pane->m_runsCommand = !options.command.isEmpty();
    pane->m_command = options.command;
    pane->m_hold = pane->m_runsCommand && options.hold;
    pane->m_startDirectory = spec.workingDirectory;

    // No pane will own the shell: kill it rather than rely on the hangup from
    // ~Pane (a shell may ignore SIGHUP), as PtyProcess::spawn does.
    if (!pane->initTerminal(options.scrollbackLines)) {
        pane->signalProcessGroup(SIGKILL);
        return std::unexpected(QStringLiteral("could not create the terminal state"));
    }

    return pane;
}

Pane::Pane(protocol::PaneId id, PtyProcess process, PtySize size)
    : m_id(id)
    , m_process(std::move(process))
    , m_size(size)
    , m_readBuffer(kReadChunk)
{
}

Pane::~Pane()
{
    // Closing the master (in ~PtyProcess) hangs up the terminal; also signal
    // the group directly in case something ignores the hangup.
    if (!m_exited) {
        signalProcessGroup(SIGHUP);
    }

    // The notifiers watch the master fd, which m_process closes before
    // ~QObject would delete them (children go last): remove them first so
    // the event dispatcher never holds a closed, possibly reused, fd.
    delete m_readNotifier;
    delete m_writeNotifier;
}

bool Pane::initTerminal(std::size_t scrollbackLines)
{
    auto terminal = VtTerminal::create(m_size.cols, m_size.rows, makeCallbacks(), scrollbackLines);

    if (!terminal) {
        qCWarning(lcDaemon) << "pane" << m_id << terminal.error();
        return false;
    }

    m_terminal = std::move(*terminal);

    // The notifiers exist before anything can reach the terminal, since any
    // terminal call may write a reply through sendInput().
    m_readNotifier = new QSocketNotifier(m_process.masterFd(), QSocketNotifier::Read, this);
    m_writeNotifier = new QSocketNotifier(m_process.masterFd(), QSocketNotifier::Write, this);
    m_writeNotifier->setEnabled(false);
    m_terminal->resize(m_size.cols, m_size.rows, m_size.cellWidth, m_size.cellHeight);
    connect(m_readNotifier, &QSocketNotifier::activated, this, &Pane::onReadable);
    connect(m_writeNotifier, &QSocketNotifier::activated, this, &Pane::onWritable);

    // A program starting or ending prints something (its screen, the next
    // prompt), so output is when to look; the timer keeps that to a couple
    // of /proc reads a second however much is printed.
    m_programTimer = new QTimer(this);
    m_programTimer->setSingleShot(true);
    m_programTimer->setInterval(kProgramCheckMs);
    connect(m_programTimer, &QTimer::timeout, this, &Pane::checkProgram);

    connect(this, &Pane::outputProcessed, m_programTimer, [this] {
        if (!m_programTimer->isActive()) {
            m_programTimer->start();
        }
    });
    return true;
}

VtCallbacks Pane::makeCallbacks()
{
    // All callbacks run inside VtTerminal::write(). Nothing they reach may
    // write to the terminal again (libghostty-vt isn't reentrant): replies go
    // to our PTY buffer. The signals' direct handlers do read it (meta():
    // title, pwd), which libghostty-vt allows during callbacks.
    VtCallbacks callbacks;

    callbacks.writeToPty = [this](QByteArrayView bytes) {
        sendInput(bytes);
    };

    callbacks.titleChanged = [this] {
        Q_EMIT metaChanged(m_id);
    };

    callbacks.pwdChanged = [this] {
        Q_EMIT metaChanged(m_id);
    };

    callbacks.fullReset = [this] {
        Q_EMIT metaChanged(m_id);
    };

    callbacks.bell = [this] {
        Q_EMIT bellRang(m_id);
    };

    callbacks.desktopNotification = [this](const QString& title, const QString& body) {
        Q_EMIT desktopNotification(m_id, sanitizeAgentText(title), sanitizeAgentText(body));
    };

    callbacks.clipboardWrite = [this](bool primary, const QString& text) {
        Q_EMIT clipboardWrite(m_id, primary, text);
    };

    callbacks.programStatus = [this](const ProgramStatusReport& report) {
        if (applyProgramStatus(m_agent, report)) {
            qCDebug(lcAgent) << "pane" << m_id << "OSC 7501 ->" << protocol::agentStateName(m_agent.state);
            Q_EMIT metaChanged(m_id);
        }
    };

    callbacks.promptStart = [this] {
        if (applyPromptStart(m_agent)) {
            Q_EMIT metaChanged(m_id);
        }
    };

    callbacks.renderHold = [this](bool held) {
        Q_EMIT renderHoldChanged(m_id, held);
    };

    return callbacks;
}

QString Pane::title() const
{
    QString fromTerminal = m_terminal->title();

    if (!fromTerminal.isEmpty()) {
        return fromTerminal;
    }

    const QString command = foregroundCommand();
    return command.isEmpty() ? m_shellName : command;
}

QString Pane::currentDirectory() const
{
    QString fromOsc7 = decodeOsc7Path(m_terminal->rawPwd());

    if (!fromOsc7.isEmpty()) {
        return fromOsc7;
    }

    // A held pane's process is gone, and its pid may belong to another by now.
    if (m_exited) {
        return m_startDirectory;
    }

    if (const auto group = m_process.foregroundProcessGroup()) {
        const QString cwd = processWorkingDirectory(*group);

        if (!cwd.isEmpty()) {
            return cwd;
        }
    }

    return processWorkingDirectory(m_process.pid());
}

QString Pane::foregroundCommand() const
{
    if (m_exited) {
        return {};
    }

    const auto group = m_process.foregroundProcessGroup();
    return processName(group.value_or(m_process.pid()));
}

bool Pane::foregroundIsShell() const
{
    // A held pane's command has ended: closing it loses nothing (and its
    // pid may belong to another process by now).
    if (m_exited) {
        return true;
    }

    const auto group = m_process.foregroundProcessGroup();
    return !m_runsCommand && (!group || *group == m_process.pid());
}

QString Pane::runningProgram() const
{
    return foregroundIsShell() ? QString() : foregroundCommand();
}

void Pane::checkProgram()
{
    QString program = runningProgram();

    // A shell that sends no OSC 7 doesn't say when it changes directory;
    // the prompt it prints after a cd brings us here, and /proc tells.
    QString directory = currentDirectory();

    if (program != m_program || directory != m_directory) {
        m_program = std::move(program);
        m_directory = std::move(directory);
        Q_EMIT metaChanged(m_id);
    }
}

protocol::PaneMeta Pane::meta() const
{
    protocol::PaneMeta meta;
    meta.pane = m_id;
    meta.title = title();
    meta.cwd = currentDirectory();
    meta.remote = decodeOsc7Remote(m_terminal->rawPwd());
    meta.program = runningProgram();
    meta.agentState = m_agent.state;
    meta.agentName = m_agent.agent;
    meta.agentMessage = m_agent.message;
    return meta;
}

void Pane::sendInput(QByteArrayView bytes)
{
    if (bytes.isEmpty() || m_exited) {
        return;
    }

    if (m_pasteBytes) {
        m_pasteBytes->append(bytes);
        return;
    }

    if (m_pendingInput.size() - m_pendingOffset + bytes.size() > kMaxPendingInput) {
        qCWarning(lcPty) << "pane" << m_id << "input buffer full, dropping" << bytes.size() << "bytes";
        return;
    }

    m_pendingInput.append(bytes);
    m_writeNotifier->setEnabled(true);
}

void Pane::handleKey(const protocol::KeyInput& key)
{
    // A held pane closes on Enter only, so keys typed at the program as it
    // ended (or the release of the one that quit it) can't dismiss it unseen.
    if (m_held) {
        if (key.action == protocol::KeyAction::Press && (key.code == QLatin1String("Enter") || key.code == QLatin1String("NumpadEnter"))) {
            m_held = false;
            Q_EMIT exited(m_id);
        }

        return;
    }

    const QByteArray bytes = m_terminal->encodeKey(key);

    // Modifier-only presses and releases encode to nothing; they aren't typing.
    if (!bytes.isEmpty()) {
        sendInput(bytes);
        acknowledgeInput();
    }
}

void Pane::handleText(const QString& text)
{
    // An IME commit is typed text: written as is, never paste-bracketed
    // (libghostty's "text" paste source would still bracket it under 2004).
    // Control characters have no business in a commit and are dropped.
    QString typed = text;

    typed.removeIf([](QChar c) {
        return c.unicode() < 0x20 || c.unicode() == 0x7F;
    });

    if (!typed.isEmpty()) {
        sendInput(typed.toUtf8());
        acknowledgeInput();
    }
}

void Pane::typeCommand(const QString& command)
{
    for (QString line : command.split(QLatin1Char('\n'))) {
        line.removeIf([](QChar c) {
            return c.unicode() < 0x20 || c.unicode() == 0x7F;
        });

        if (!line.trimmed().isEmpty()) {
            sendInput((line + QLatin1Char('\r')).toUtf8());
        }
    }
}

void Pane::handlePaste(const QString& text, bool primary)
{
    if (text.isEmpty()) {
        return;
    }

    // libghostty-vt writes a paste in chunks (the bracketed-paste markers,
    // the text in pieces). Gathered and queued as one, a paste that doesn't
    // fit the input buffer is dropped whole: dropping only the chunks that
    // don't fit would cut it in the middle, or lose its end marker and leave
    // the program waiting in paste mode.
    m_pasteBytes.emplace();

    // Never left gathering: a paste() that throws (out of memory, caught by
    // DaemonApplication::notify) would otherwise send every later key of
    // this pane into m_pasteBytes for good.
    try {
        m_terminal->paste(text, primary ? PasteSource::Primary : PasteSource::Clipboard);
    } catch (...) {
        m_pasteBytes.reset();
        throw;
    }

    const QByteArray bytes = std::move(*m_pasteBytes);
    m_pasteBytes.reset();
    sendInput(bytes);
    acknowledgeInput();
}

void Pane::handleMouse(const protocol::MouseInput& mouse)
{
    if (!mouse.cells) {
        sendInput(m_terminal->encodeMouse(mouse, m_size.cellWidth, m_size.cellHeight));
        return;
    }

    // A position in cells becomes one in this pane's pixels; a pane sized
    // without a cell size counts one pixel per cell, as the encoder does.
    protocol::MouseInput scaled = mouse;
    scaled.cells = false;
    scaled.x = mouse.x * std::max<std::uint32_t>(m_size.cellWidth, 1);
    scaled.y = mouse.y * std::max<std::uint32_t>(m_size.cellHeight, 1);
    sendInput(m_terminal->encodeMouse(scaled, m_size.cellWidth, m_size.cellHeight));
}

void Pane::handleFocus(bool focused)
{
    sendInput(m_terminal->encodeFocus(focused));
}

void Pane::resize(PtySize size)
{
    if (size.cols == 0 || size.rows == 0) {
        return;
    }

    const bool same = size.cols == m_size.cols && size.rows == m_size.rows && size.cellWidth == m_size.cellWidth
        && size.cellHeight == m_size.cellHeight;

    if (same) {
        return;
    }

    // The PTY follows the terminal, never the other way: a program told a
    // size the terminal doesn't have would draw for the wrong grid.
    if (!m_terminal->resize(size.cols, size.rows, size.cellWidth, size.cellHeight)) {
        qCWarning(lcPty) << "pane" << m_id << "could not be resized to" << size.cols << "x" << size.rows;
        return;
    }

    m_size = size;

    if (m_exited) {
        // A held pane: only the terminal state is left to resize.
    } else if (auto result = m_process.resize(size); !result) {
        qCWarning(lcPty) << "pane" << m_id << result.error().message();
    }

    Q_EMIT outputProcessed(m_id);
}

void Pane::reportAgentState(protocol::AgentState state, const QString& agent, const QString& message)
{
    if (applyNotify(m_agent, state, agent, message)) {
        qCDebug(lcAgent) << "pane" << m_id << "notify ->" << protocol::agentStateName(state) << message;
        Q_EMIT metaChanged(m_id);
    }
}

void Pane::acknowledgeInput()
{
    if (applyUserInput(m_agent)) {
        Q_EMIT metaChanged(m_id);
    }
}

void Pane::acknowledgeFocus()
{
    if (applyFocusArrived(m_agent)) {
        Q_EMIT metaChanged(m_id);
    }
}

void Pane::signalProcessGroup(int signalNumber) const
{
    // Once reaped, the pid may be another process's.
    if (!m_exited) {
        m_process.signalGroup(signalNumber);
    }
}

void Pane::handleChildExit(int waitStatus)
{
    if (m_exited) {
        return;
    }

    // Whatever the shell printed last should still reach the terminal state.
    readAvailable(Pane::kReadBudget * 4);
    m_exited = true;
    m_readNotifier->setEnabled(false);
    m_writeNotifier->setEnabled(false);
    qCDebug(lcPty) << "pane" << m_id << "shell exited";

    if (!m_hold) {
        Q_EMIT exited(m_id);
        return;
    }

    // Held: say how the command ended under its last output (on a fresh line,
    // dim, cursor hidden) and wait for Enter.
    const QString outcome = WIFSIGNALED(waitStatus) ? QStringLiteral("Command killed by signal %1").arg(WTERMSIG(waitStatus))
                                                    : QStringLiteral("Command exited with status %1").arg(WEXITSTATUS(waitStatus));

    m_held = true;
    m_terminal->write(QStringLiteral("\r\n\x1b[0;2m[%1. Press Enter to close.]\x1b[0m\x1b[?25l").arg(outcome).toUtf8());
    Q_EMIT outputProcessed(m_id);
    Q_EMIT metaChanged(m_id);
}

void Pane::onReadable()
{
    if (!readAvailable(kReadBudget)) {
        // EOF/EIO: the slave side is closed. The pane goes away once waitpid()
        // reports the shell's exit; stop polling the dead descriptor meanwhile.
        m_readNotifier->setEnabled(false);
    }
}

bool Pane::readAvailable(qsizetype budget)
{
    qsizetype total = 0;
    bool alive = true;

    while (total < budget) {
        const ssize_t count = ::read(m_process.masterFd(), m_readBuffer.data(), m_readBuffer.size());

        if (count > 0) {
            m_terminal->write(QByteArrayView(m_readBuffer.data(), static_cast<qsizetype>(count)));
            total += count;
            continue;
        }

        if (count < 0 && errno == EINTR) {
            continue;
        }

        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }

        // 0 or EIO: the other side hung up.
        alive = false;
        break;
    }

    if (total > 0) {
        Q_EMIT outputProcessed(m_id);
    }

    return alive;
}

void Pane::onWritable()
{
    while (m_pendingOffset < m_pendingInput.size()) {
        const QByteArrayView rest = QByteArrayView(m_pendingInput).sliced(m_pendingOffset);
        const ssize_t count = ::write(m_process.masterFd(), rest.data(), static_cast<std::size_t>(rest.size()));

        if (count > 0) {
            m_pendingOffset += count;
            continue;
        }

        if (count < 0 && errno == EINTR) {
            continue;
        }

        if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            // A big paste drains a few KiB per call; moving the rest down
            // each time would be quadratic, so compact only once half is done.
            if (m_pendingOffset > m_pendingInput.size() / 2) {
                m_pendingInput.remove(0, m_pendingOffset);
                m_pendingOffset = 0;
            }

            return;
        }

        qCDebug(lcPty) << "pane" << m_id << "write failed, dropping pending input";
        break;
    }

    m_pendingInput.clear();
    m_pendingOffset = 0;
    m_writeNotifier->setEnabled(false);
}

} // namespace matute::daemon
