// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>

#include <sys/types.h>
#include <vector>

class QTimer;

namespace matute::daemon {

// Runs matute-web, the process that serves the web client (docs/web.md),
// for as long as the GUI's settings ask for it. It is a child of the daemon
// so that it lives exactly as long as the sessions it shows, and a process
// of its own so that nothing that parses what a network sends runs in the
// one that owns the shells. Started with posix_spawn and reaped by the
// daemon's own SIGCHLD handling (handleChildExit), like the panes' shells.
class WebBridge : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(WebBridge)

public:
    // A bridge that keeps exiting is started again this many times, each
    // after a longer wait; one that ran for kStableMs starts the count anew.
    static constexpr int kMaxRestarts = 5;
    static constexpr int kStableMs = 30'000;

    explicit WebBridge(QObject* parent = nullptr);
    ~WebBridge() override;

    // matute-web next to this binary, in the build tree, or in $PATH;
    // empty if there is none.
    static QString findProgram();

    // Starts, stops or restarts the bridge so that it runs (on that port)
    // exactly when enabled.
    void configure(bool enabled, int port);

    // A child the daemon reaped. True if it was a bridge (the caller then
    // doesn't look for a pane with that pid).
    bool handleChildExit(pid_t pid, int waitStatus);

private:
    void start();
    void stop();

    bool m_enabled = false;
    int m_port = 0;
    pid_t m_pid = -1;

    // Bridges told to exit that haven't been reaped yet.
    std::vector<pid_t> m_stopping;

    QTimer* m_retry;
    int m_restarts = 0;
    QElapsedTimer m_running;
};

} // namespace matute::daemon
