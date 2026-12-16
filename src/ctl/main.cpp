// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "build_info.h"
#include "version.h"
#include "ctl/commands.h"

#include <QCoreApplication>
#include <QStringList>

#include <cstdio>
#include <exception>
#include <print>

namespace {

int run(int argc, char** argv)
{
    // Needed for QLocalSocket; matutectl never runs the event loop.
    QCoreApplication app(argc, argv);
    QStringList args = QCoreApplication::arguments().mid(1);

    if (args.isEmpty()) {
        matute::ctl::printUsage();
        return 2;
    }

    const QString command = args.takeFirst();

    if (command == QLatin1String("list")) {
        return matute::ctl::runList(args);
    }

    if (command == QLatin1String("dump")) {
        return matute::ctl::runDump(args);
    }

    if (command == QLatin1String("notify")) {
        return matute::ctl::runNotify(args);
    }

    if (command == QLatin1String("new-tab")) {
        return matute::ctl::runNewTab(args);
    }

    if (command == QLatin1String("send-text")) {
        return matute::ctl::runSendText(args);
    }

    if (command == QLatin1String("shutdown")) {
        return matute::ctl::runShutdown(args);
    }

    if (command == QLatin1String("install-hooks") || command == QLatin1String("uninstall-hooks")) {
        return matute::ctl::runInstallHooks(args, command == QLatin1String("install-hooks"));
    }

    if (command == QLatin1String("config")) {
        return matute::ctl::runConfig(args);
    }

    if (command == QLatin1String("web")) {
        return matute::ctl::runWeb(args);
    }

    if (command == QLatin1String("version") || command == QLatin1String("--version")) {
        std::println("matutectl {} ({})", MATUTE_VERSION, MATUTE_BUILD_COMMIT);
        return 0;
    }

    if (command == QLatin1String("help") || command == QLatin1String("--help") || command == QLatin1String("-h")) {
        matute::ctl::printUsage();
        return 0;
    }

    std::println(stderr, "matutectl: unknown command '{}'", command.toStdString());
    matute::ctl::printUsage();
    return 2;
}

} // namespace

int main(int argc, char** argv)
{
    // See matuted's main(): only unexpected exceptions end up here.
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        // fputs, not println: nothing in a catch handler may throw again.
        static_cast<void>(std::fputs("matutectl: fatal: ", stderr));
        static_cast<void>(std::fputs(error.what(), stderr));
        static_cast<void>(std::fputs("\n", stderr));
    } catch (...) {
        static_cast<void>(std::fputs("matutectl: fatal: unknown exception\n", stderr));
    }

    return 1;
}
