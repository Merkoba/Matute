// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "build_info.h"
#include "version.h"
#include "common/logging.h"
#include "common/runtime_paths.h"
#include "common/web_token.h"
#include "web/web_server.h"

#include <QByteArrayView>
#include <QCoreApplication>

#include <csignal>
#include <cstdio>
#include <exception>
#include <optional>
#include <print>
#include <span>
#include <string_view>
#include <sys/prctl.h>
#include <unistd.h>

using namespace matute;

namespace {

// config.toml's web.port default (config/settings.h).
constexpr quint16 kDefaultPort = 7717;

void printUsage()
{
    std::println("Usage: matute-web [--port N] [--with-parent] [--version]");
    std::println();
    std::println("Serves Matute's web client on 127.0.0.1 and relays it to the daemon.");
    std::println("Normally started by matuted when config.toml has web.enabled = true.");
    std::println();
    std::println("  --port N        port to listen on (default {}; 0 picks a free one)", kDefaultPort);
    std::println("  --with-parent   exit when the process that started this one does");
    std::println("  --version       print the version and exit");
    std::println();
    std::println("`matutectl web` prints the address and the access token.");
}

std::optional<quint16> parsePort(std::string_view text)
{
    bool valid = false;
    const uint value = QByteArrayView(text).toUInt(&valid);

    if (!valid || value > 65535) {
        return std::nullopt;
    }

    return static_cast<quint16>(value);
}

int run(int argc, char** argv)
{
    quint16 port = kDefaultPort;
    bool withParent = false;
    const std::span arguments = std::span(argv, static_cast<std::size_t>(argc)).subspan(1);

    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string_view option(arguments[i]);

        if (option == "--port" && i + 1 < arguments.size()) {
            const auto parsed = parsePort(arguments[++i]);

            if (!parsed) {
                std::println(stderr, "matute-web: --port takes a number from 0 to 65535");
                return 2;
            }

            port = *parsed;
        } else if (option == "--with-parent") {
            withParent = true;
        } else if (option == "--version") {
            std::println("matute-web {} ({})", MATUTE_VERSION, MATUTE_BUILD_COMMIT);
            return 0;
        } else if (option == "--help" || option == "-h") {
            printUsage();
            return 0;
        } else {
            std::println(stderr, "matute-web: unknown option {}", option);
            printUsage();
            return 2;
        }
    }

    // The daemon's sessions end with the daemon, and so does the way into
    // them: SIGTERM when the parent dies, however it does.
    if (withParent) {
        const pid_t parent = ::getppid();
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);

        // It may have died before the request was in place.
        if (::getppid() != parent) {
            return 0;
        }
    }

    installLogging();
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("matute-web"));
    QCoreApplication::setApplicationVersion(QStringLiteral(MATUTE_VERSION));

    // Before the first browser can ask: no token, no way in.
    if (const auto token = ensureWebToken(); !token) {
        qCCritical(lcWeb) << token.error();
        return 1;
    }

    web::WebServer server(daemonSocketPath());
    const auto listening = server.listen(port);

    if (!listening) {
        qCCritical(lcWeb) << listening.error();
        return 1;
    }

    // On stdout, for whoever started it by hand (and the tests, with port 0).
    std::println("matute-web {} listening on http://127.0.0.1:{}", MATUTE_VERSION, *listening);
    static_cast<void>(std::fflush(stdout));

    return QCoreApplication::exec();
}

} // namespace

int main(int argc, char** argv)
{
    // Exceptions are not used for normal errors; this only catches the
    // unexpected (e.g. std::bad_alloc) so it is reported instead of terminating silently.
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        // fputs, not println: nothing in a catch handler may throw again.
        static_cast<void>(std::fputs("matute-web: fatal: ", stderr));
        static_cast<void>(std::fputs(error.what(), stderr));
        static_cast<void>(std::fputs("\n", stderr));
    } catch (...) {
        static_cast<void>(std::fputs("matute-web: fatal: unknown exception\n", stderr));
    }

    return 1;
}
