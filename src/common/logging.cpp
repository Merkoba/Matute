// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/logging.h"

#include <QStringList>

#include <cstdint>
#include <cstdio>
#include <exception>

Q_LOGGING_CATEGORY(lcDaemon, "matute.daemon")
Q_LOGGING_CATEGORY(lcIpc, "matute.ipc")
Q_LOGGING_CATEGORY(lcUi, "matute.ui")
Q_LOGGING_CATEGORY(lcAgent, "matute.agent")
Q_LOGGING_CATEGORY(lcPty, "matute.pty")
Q_LOGGING_CATEGORY(lcWeb, "matute.web")

namespace matute {

void installLogging()
{
    // Qt sends messages to journald when stderr is not a terminal; the
    // detached daemon's stderr is its log file, so always use stderr.
    qputenv("QT_FORCE_STDERR_LOGGING", "1");

    qSetMessagePattern(QStringLiteral(
        "%{time hh:mm:ss.zzz} %{if-debug}D%{endif}%{if-info}I%{endif}%{if-warning}W%{endif}"
        "%{if-critical}C%{endif}%{if-fatal}F%{endif} %{category}: %{message}"
    ));

    const QString filter = qEnvironmentVariable("MATUTE_LOG");

#ifdef NDEBUG
    QString rules = QStringLiteral("matute.*.debug=false\n");
#else
    QString rules = QStringLiteral("matute.*.debug=true\n");
#endif

    if (filter == QLatin1String("all")) {
        rules = QStringLiteral("matute.*.debug=true\n");
    } else if (filter == QLatin1String("none")) {
        rules = QStringLiteral("matute.*.debug=false\n");
    } else if (!filter.isEmpty()) {
        rules = QStringLiteral("matute.*.debug=false\n");

        for (const QString& category : filter.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            rules += category.trimmed() + QStringLiteral(".debug=true\n");
        }
    }

    QLoggingCategory::setFilterRules(rules);
}

void logUnexpectedException(const char* where) noexcept
{
    constexpr std::uint64_t kLoggedInFull = 10;
    constexpr std::uint64_t kThenEvery = 1000;
    static std::uint64_t count = 0;
    count += 1;

    if (count > kLoggedInFull && count % kThenEvery != 0) {
        return;
    }

    try {
        const char* what = "unknown exception";

        // Rethrown to reach its message; the catch around the caller's has it.
        try {
            std::rethrow_exception(std::current_exception());
        } catch (const std::exception& error) {
            what = error.what();
        } catch (...) {
            what = "unknown exception";
        }

        qCCritical(lcDaemon).nospace() << "unexpected exception in " << where << ": " << what << " (" << count << " so far); carrying on";
    } catch (...) {
        // Logging itself failed (out of memory): stderr without allocating.
        static_cast<void>(std::fputs("matute: unexpected exception (logging it failed too)\n", stderr));
    }
}

} // namespace matute
