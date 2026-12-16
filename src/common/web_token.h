// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArrayView>
#include <QString>

#include <expected>

namespace matute {

// The secret a browser must present to matute-web before it is shown a
// pane (docs/web.md). It lives in a file only its owner can read, next to
// the session file, and is the same until `matutectl web --new-token`.

// Where the token is kept: the session file's directory + "/web-token".
QString webTokenPath();

// The stored token, or an error that says why there is none.
std::expected<QString, QString> readWebToken();

// Replaces the stored token with a new random one (mode 0600) and returns it.
std::expected<QString, QString> createWebToken();

// The stored token, created first if there is none (or it is unusable).
std::expected<QString, QString> ensureWebToken();

// Whether what a browser sent is the token. Dashes and spaces (the token is
// shown in groups) and letter case don't count; the comparison takes the same
// time wherever the two differ.
bool webTokenMatches(const QString& given, const QString& token);

} // namespace matute
