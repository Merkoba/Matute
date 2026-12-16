// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/logging.h"

#include <QStringList>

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

} // namespace matute
