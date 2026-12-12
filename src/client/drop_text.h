// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QStringView>

class QMimeData;

namespace matute::client {

// Quotes a word for a POSIX shell the way Konsole does for drops: returned
// as is when it has only safe characters, otherwise in single quotes, or
// with each unsafe character backslash-escaped when it contains a ' (the
// form Claude Code's pasted-path detection reads back correctly).
[[nodiscard]] QString shellQuote(QStringView word);

// The text a drop onto a terminal pastes: dropped files and URLs as
// shell-quoted paths (local files) or URLs, each followed by a space, so
// tools like Claude Code pick up dropped images; otherwise the dropped plain
// text. Empty when the drop carries neither.
[[nodiscard]] QString dropPasteText(const QMimeData& mime);

} // namespace matute::client
