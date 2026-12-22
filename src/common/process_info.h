// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>

#include <sys/types.h>

namespace matute {

// The command name of a process (/proc/<pid>/comm), empty if it's gone.
QString processName(pid_t pid);

// Target of /proc/<pid>/cwd, or empty.
QString processWorkingDirectory(pid_t pid);

} // namespace matute
