// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QByteArray>
#include <QByteArrayView>

#include <optional>

namespace matute::web {

// A file of the web client, compiled into matute-web (:/web/...).
struct Asset {
    QByteArray body;
    QByteArrayView contentType;

    // True for files that never change between two builds of the same
    // version in a way that matters (fonts): browsers may keep them.
    bool cacheable = false;
};

// The asset served at a request path ("/" is the page), or nullopt. Only the
// paths in the table inside are ever looked up: a request path never
// becomes a file name.
std::optional<Asset> findAsset(QByteArrayView path);

} // namespace matute::web
