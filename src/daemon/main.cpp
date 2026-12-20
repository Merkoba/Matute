// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "build_info.h"
#include "version.h"
#include "common/logging.h"
#include "common/runtime_paths.h"
#include "daemon/lifecycle.h"
#include "daemon/server.h"
#include "daemon/session.h"
#include "daemon/session_store.h"
#include "daemon/signal_pipe.h"
#include "daemon/web_bridge.h"

#include <QCoreApplication>

#include <cstdio>
#include <cstring>
#include <exception>
#include <optional>
#include <print>
#include <span>
#include <string_view>
#include <sys/wait.h>

using namespace matute;

namespace {

void printUsage()
{
    std::println("Usage: matuted [--detach] [--version]");
    std::println();
    std::println("Matute daemon: owns all terminal sessions. Normally started by the matute GUI.");
    std::println();
    std::println("  --detach    run in the background (new session, stdio closed)");
    std::println("  --version   print the version and exit");
    std::println();
    std::println("Environment: MATUTE_RUNTIME_DIR, MATUTE_STATE_DIR, MATUTE_LOG, MATUTE_LOG_FILE (see README).");
}

// Everything the daemon does after startup runs from an event (a readable
// socket or PTY, a timer, a queued call), and every event goes through
// notify(). An exception that gets this far (a bug's std::out_of_range, a
// failed allocation) would otherwise leave the event loop and end the
// daemon, and every shell with it. It is logged and the event dropped
// instead: one broken request or pane beats losing the whole session.
// (Qt's documented place for this: it doesn't support exceptions thrown
// through its event loop.)
class DaemonApplication : public QCoreApplication {
public:
    using QCoreApplication::QCoreApplication;

    bool notify(QObject* receiver, QEvent* event) override
    {
        try {
            return QCoreApplication::notify(receiver, event);
        } catch (...) {
            logUnexpectedException("an event handler");
            return false;
        }
    }
};

// Reaps every exited child and hands shell exits to the session (the web
// bridge's own to the bridge).
void reapChildren(daemon::Session& session, daemon::WebBridge& bridge)
{
    for (;;) {
        int status = 0;
        const pid_t pid = ::waitpid(-1, &status, WNOHANG);

        if (pid <= 0) {
            break;
        }

        if (!bridge.handleChildExit(pid, status)) {
            session.handleChildExit(pid, status);
        }
    }
}

int run(int argc, char** argv)
{
    bool detachRequested = false;

    // Parsed by hand (before QCoreApplication) because detaching must happen
    // before Qt starts any threads.
    for (const char* arg : std::span(argv, static_cast<std::size_t>(argc)).subspan(1)) {
        const std::string_view option(arg);

        if (option == "--detach") {
            detachRequested = true;
        } else if (option == "--version") {
            std::println("matuted {} ({})", MATUTE_VERSION, MATUTE_BUILD_COMMIT);
            return 0;
        } else if (option == "--help" || option == "-h") {
            printUsage();
            return 0;
        } else {
            std::println(stderr, "matuted: unknown option {}", option);
            printUsage();
            return 2;
        }
    }

    UniqueFd readyFd;

    if (detachRequested) {
        auto detached = daemon::detach();

        if (!detached) {
            std::println(stderr, "matuted: {}", detached.error().message().toStdString());
            return 1;
        }

        if (detached->parentExitCode) {
            return *detached->parentExitCode;
        }

        readyFd = std::move(detached->readyFd);
    }

    installLogging();

    if (auto dir = ensureRuntimeDir(); !dir) {
        qCCritical(lcDaemon) << dir.error();
        daemon::reportReady(readyFd, false);
        return 1;
    }

    auto lock = daemon::acquireInstanceLock(lockFilePath());

    if (!lock) {
        qCCritical(lcDaemon) << lock.error().message();
        daemon::reportReady(readyFd, false);
        return 1;
    }

    if (!lock->has_value()) {
        // Another daemon owns the runtime directory; that's what the caller wanted.
        qCInfo(lcDaemon) << "another matuted is already running for" << runtimeDir();
        daemon::reportReady(readyFd, true);
        return 0;
    }

    DaemonApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("matuted"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MATUTE_VERSION));
    auto signalPipe = daemon::SignalPipe::install(&app);

    if (!signalPipe) {
        qCCritical(lcDaemon) << signalPipe.error().message();
        daemon::reportReady(readyFd, false);
        return 1;
    }

    const QString socketPath = daemonSocketPath();
    daemon::Session session(socketPath);

    // MATUTE_SESSION_RESTORE=0 keeps this daemon away from the session file
    // whatever the GUI's settings say (tests that restart their daemon).
    std::optional<daemon::SessionStore> store;

    if (qEnvironmentVariable("MATUTE_SESSION_RESTORE") != QLatin1String("0")) {
        store.emplace(session, sessionFilePath());
    }

    daemon::Server server(session, store ? &*store : nullptr);

    if (auto listening = server.listen(socketPath); !listening) {
        qCCritical(lcDaemon) << listening.error();
        daemon::reportReady(readyFd, false);
        return 1;
    }

    // After the server, so it goes first: the bridge stops before the
    // sessions it shows are torn down.
    daemon::WebBridge bridge;
    QObject::connect(&server, &daemon::Server::webAccessChanged, &bridge, &daemon::WebBridge::configure);

    QObject::connect(*signalPipe, &daemon::SignalPipe::childStateChanged, &app, [&session, &bridge] {
        reapChildren(session, bridge);
    });

    QObject::connect(*signalPipe, &daemon::SignalPipe::terminationRequested, &server, &daemon::Server::shutdown);
    QObject::connect(&server, &daemon::Server::finished, &app, &QCoreApplication::quit);
    qCInfo(lcDaemon) << "matuted" << MATUTE_VERSION << MATUTE_BUILD_COMMIT << "pid" << QCoreApplication::applicationPid();
    daemon::reportReady(readyFd, true);
    const int code = QCoreApplication::exec();
    qCInfo(lcDaemon) << "exiting";
    return code;
}

} // namespace

int main(int argc, char** argv)
{
    // Exceptions are not used for normal errors; this only catches the
    // unexpected (e.g. std::bad_alloc) so it is reported instead of terminating
    // silently. After startup, DaemonApplication::notify() catches them first.
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        // fputs, not println: nothing in a catch handler may throw again.
        static_cast<void>(std::fputs("matuted: fatal: ", stderr));
        static_cast<void>(std::fputs(error.what(), stderr));
        static_cast<void>(std::fputs("\n", stderr));
    } catch (...) {
        static_cast<void>(std::fputs("matuted: fatal: unknown exception\n", stderr));
    }

    return 1;
}
