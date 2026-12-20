// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "daemon/agent_state.h"
#include "daemon/pty.h"
#include "daemon/vt_terminal.h"
#include "protocol/messages.h"
#include "protocol/screen.h"

#include <QByteArray>
#include <QObject>
#include <QString>

class QProcessEnvironment;
class QTimer;

#include <expected>
#include <map>
#include <memory>
#include <optional>
#include <vector>

class QSocketNotifier;

namespace matute::daemon {

// Variables that replace the daemon's own in a new pane's environment: a
// value sets one, nullopt unsets it.
using EnvironmentOverrides = std::map<QString, std::optional<QString>>;

struct PaneSpawnOptions {
    protocol::PaneId id = 0;
    QString workingDirectory;

    // Where the shell starts if workingDirectory is gone (SpawnSpec).
    QString fallbackDirectory;

    QString socketPath;

    // The PtySize default (80x24) for every new pane: the GUI sends
    // pane.resize as soon as it lays the pane out.
    PtySize size;

    // From the GUI's settings: the shell (empty: the login shell) and the
    // scrollback length.
    QString shell;

    // Run this with the shell ("shell -c command") instead of an interactive
    // shell: the pane ends when the command does. Empty: a plain shell.
    QString command;

    // With a command: keep the pane once the command ended, until Enter
    // is pressed (see Pane::handleChildExit).
    bool hold = false;

    std::size_t scrollbackLines = VtTerminal::kDefaultScrollbackLines;

    // The attached GUI's desktop session variables (protocol::kSessionEnvironment).
    EnvironmentOverrides environment;
};

// One terminal: a shell on a PTY plus its libghostty-vt state. Reads PTY
// output without blocking (bounded per wakeup), buffers input, and reports
// metadata changes as signals.
class Pane : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Pane)

public:
    // Per wakeup, at most this much PTY output is processed before yielding to
    // the event loop, so one noisy pane can't starve the others.
    static constexpr qsizetype kReadBudget = qsizetype{256} * 1024;

    // Input queued for a program that isn't reading is capped here.
    static constexpr qsizetype kMaxPendingInput = qsizetype{16} * 1024 * 1024;

    static std::expected<std::unique_ptr<Pane>, QString> spawn(const PaneSpawnOptions& options);
    ~Pane() override;

    [[nodiscard]] protocol::PaneId id() const { return m_id; }
    [[nodiscard]] pid_t pid() const { return m_process.pid(); }

    // The process ended (a held pane lives on after that; its pid may be
    // reused by then).
    [[nodiscard]] bool hasExited() const { return m_exited; }

    // The command an exec pane runs in place of a shell (empty: a plain
    // shell) and whether it holds afterwards: what starts the pane again
    // when the session is restored.
    [[nodiscard]] const QString& command() const { return m_command; }
    [[nodiscard]] bool holds() const { return m_hold; }

    [[nodiscard]] VtTerminal& terminal() { return *m_terminal; }
    [[nodiscard]] PtySize size() const { return m_size; }

    // Title from OSC 0/2, falling back to the foreground process name.
    [[nodiscard]] QString title() const;

    // Directory from OSC 7 if the shell reports one, else the foreground
    // process's cwd, else the shell's cwd.
    [[nodiscard]] QString currentDirectory() const;

    // Name and pid of the foreground process (tcgetpgrp on the PTY).
    [[nodiscard]] QString foregroundCommand() const;

    // True when closing the pane loses nothing: the shell is at its prompt,
    // or a held pane's command has already ended. False for an exec pane
    // whose command still runs.
    [[nodiscard]] bool foregroundIsShell() const;

    // The foreground program unless it is the shell (PaneMeta::program).
    [[nodiscard]] QString runningProgram() const;

    [[nodiscard]] const AgentStatus& agentStatus() const { return m_agent; }
    [[nodiscard]] protocol::PaneMeta meta() const;

    // Queues bytes for the PTY (keyboard input, query replies).
    void sendInput(QByteArrayView bytes);

    // Input from the attached client, encoded for the program's current
    // modes. Key, text and paste input that produces bytes acknowledges a
    // `done` agent state.
    void handleKey(const protocol::KeyInput& key);
    void handleText(const QString& text);

    // Types a command into the shell and presses Enter (a layout's pane
    // command), once per line ("\n" separates them; blank lines are skipped).
    // Other control characters are dropped. Not user
    // input: it doesn't acknowledge agent states.
    void typeCommand(const QString& command);
    void handlePaste(const QString& text, bool primary);
    void handleMouse(const protocol::MouseInput& mouse);
    void handleFocus(bool focused);

    // Resizes the PTY and the terminal; no-op if unchanged.
    void resize(PtySize size);

    // Agent status updates; emit metaChanged when something changed.
    void reportAgentState(protocol::AgentState state, const QString& agent, const QString& message);
    void acknowledgeInput();

    // Focus arrived at the pane, or the user is in front of it.
    void acknowledgeFocus();

    // Signals the shell's process group (SIGHUP to close, SIGKILL to force).
    void signalProcessGroup(int signalNumber) const;

    // Called once waitpid() reported the shell's exit with its wait status:
    // processes remaining output, then emits exited(). A held pane instead
    // prints how the command ended and emits exited() once Enter is pressed.
    void handleChildExit(int waitStatus);

Q_SIGNALS:
    // Terminal contents changed (output was processed).
    void outputProcessed(protocol::PaneId pane);

    // Title, cwd or agent status changed.
    void metaChanged(protocol::PaneId pane);

    void bellRang(protocol::PaneId pane);
    void desktopNotification(protocol::PaneId pane, const QString& title, const QString& body);
    void clipboardWrite(protocol::PaneId pane, bool primary, const QString& text);

    // Synchronized output started (true) or ended (false).
    void renderHoldChanged(protocol::PaneId pane, bool held);

    // The shell exited; the pane should be removed.
    void exited(protocol::PaneId pane);

private:
    Pane(protocol::PaneId id, PtyProcess process, PtySize size);
    bool initTerminal(std::size_t scrollbackLines);
    VtCallbacks makeCallbacks();

    void onReadable();
    void onWritable();

    // Reads until EAGAIN/EOF or the budget runs out. Returns false on EOF/EIO.
    bool readAvailable(qsizetype budget);

    // After output, at most every kProgramCheckMs: emits metaChanged when the
    // running program or the directory changed (nothing else tells: starting
    // one needn't change the title, and a shell without OSC 7 doesn't report a cd).
    void checkProgram();

    protocol::PaneId m_id;
    PtyProcess m_process;
    PtySize m_size;
    std::unique_ptr<VtTerminal> m_terminal;
    QSocketNotifier* m_readNotifier = nullptr;
    QSocketNotifier* m_writeNotifier = nullptr;

    // checkProgram's delay, and the program and directory it last saw.
    QTimer* m_programTimer = nullptr;
    QString m_program;
    QString m_directory;

    // Input not yet written to the PTY: bytes before m_pendingOffset are
    // written already (dropped in bulk, not per partial write).
    QByteArray m_pendingInput;
    qsizetype m_pendingOffset = 0;

    // Set while handlePaste runs: the paste's bytes, gathered so that it is
    // queued whole or not at all.
    std::optional<QByteArray> m_pasteBytes;

    std::vector<char> m_readBuffer;
    AgentStatus m_agent;
    QString m_shellName;

    // Spawned with a command instead of an interactive shell (a layout's
    // exec pane): its process is never an idle shell.
    bool m_runsCommand = false;
    QString m_command;

    // Where the pane started: its directory once the process is gone.
    QString m_startDirectory;

    // m_hold: stay after the command ended. m_held: it ended, and the pane
    // now waits for Enter to close.
    bool m_hold = false;
    bool m_held = false;

    bool m_exited = false;
};

// Decodes an OSC 7 value ("file://host/path", percent-encoded) to a local path.
// Returns empty for other hosts or malformed values. Bare paths pass through.
// The host is local when empty, localhost, or this machine's name with or
// without a domain ("box" and "box.lan" both match a machine named either).
QString decodeOsc7Path(const QString& raw);

// Takes out of the environment what a packaging wrapper put in for Matute's
// own programs, so that panes get the environment Matute was started from.
// MATUTE_WRAPPER_ENV lists it as "NAME=value;NAME=value" (the Nix package's
// wrapper sets it, flake.nix): each value's ':'-separated entries are removed
// from that variable's list, a list left empty goes away, and so does
// MATUTE_WRAPPER_ENV itself. Without that, programs run in a pane would load
// Matute's Qt plugins (QT_PLUGIN_PATH), which may not match their own Qt.
void stripWrapperEnvironment(QProcessEnvironment& environment);

// The host and path of an OSC 7 value that names another machine (the shell
// is inside ssh), or nullopt for local or malformed values.
std::optional<protocol::RemoteLocation> decodeOsc7Remote(const QString& raw);

} // namespace matute::daemon
