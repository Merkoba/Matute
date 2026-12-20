// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QLoggingCategory>

// Logging categories shared by all binaries. Debug output is on by default in
// debug builds and off in release builds; MATUTE_LOG overrides it (see
// installLogging()).
Q_DECLARE_LOGGING_CATEGORY(lcDaemon)
Q_DECLARE_LOGGING_CATEGORY(lcIpc)
Q_DECLARE_LOGGING_CATEGORY(lcUi)
Q_DECLARE_LOGGING_CATEGORY(lcAgent)
Q_DECLARE_LOGGING_CATEGORY(lcPty)
Q_DECLARE_LOGGING_CATEGORY(lcWeb)

namespace matute {

// Sets the message pattern and logging rules. MATUTE_LOG is a comma-separated
// list of categories whose debug output is enabled, e.g. "matute.ipc,matute.pty";
// "all" enables every matute category, "none" disables debug output.
void installLogging();

// Logs the exception being handled (call it only inside a catch block) as
// a critical message about `where`. Never throws. A handler that throws
// every time it runs would flood the log: the first few are logged, then
// one in a thousand.
void logUnexpectedException(const char* where) noexcept;

} // namespace matute
