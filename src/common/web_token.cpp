// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "common/web_token.h"

#include "common/runtime_paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QSaveFile>

#include <algorithm>

namespace matute {

namespace {

// Letters and digits that are hard to mistake for one another when read
// off a screen and typed on a phone (no i, l, o, 0, 1).
constexpr QLatin1StringView kAlphabet{"abcdefghjkmnpqrstuvwxyz23456789"};

// 20 characters of a 31-letter alphabet: 99 bits.
constexpr int kGroups = 4;
constexpr int kGroupSize = 5;

// Far more than a token file ever holds.
constexpr qint64 kMaxTokenFileBytes = 256;

// The token without what doesn't count: grouping and letter case.
QString normalized(const QString& token)
{
    QString out;

    for (const QChar c : token) {
        if (c != QLatin1Char('-') && !c.isSpace()) {
            out.append(c.toLower());
        }
    }

    return out;
}

// True if the text is a token this version writes.
bool wellFormed(const QString& token)
{
    const QString plain = normalized(token);

    if (plain.size() != qsizetype{kGroups} * kGroupSize) {
        return false;
    }

    return std::ranges::all_of(plain, [](QChar c) {
        return kAlphabet.contains(c);
    });
}

} // namespace

QString webTokenPath()
{
    return QFileInfo(sessionFilePath()).absolutePath() + QStringLiteral("/web-token");
}

std::expected<QString, QString> readWebToken()
{
    QFile file(webTokenPath());

    if (!file.exists()) {
        return std::unexpected(QStringLiteral("there is no token yet"));
    }

    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(QStringLiteral("cannot read %1: %2").arg(file.fileName(), file.errorString()));
    }

    QString token = QString::fromUtf8(file.read(kMaxTokenFileBytes)).trimmed();

    if (!wellFormed(token)) {
        return std::unexpected(QStringLiteral("%1 does not hold a token").arg(file.fileName()));
    }

    return token;
}

std::expected<QString, QString> createWebToken()
{
    QString token;

    for (int group = 0; group < kGroups; ++group) {
        if (group > 0) {
            token.append(QLatin1Char('-'));
        }

        for (int i = 0; i < kGroupSize; ++i) {
            // The system generator: the operating system's cryptographic source.
            token.append(kAlphabet.at(QRandomGenerator::system()->bounded(kAlphabet.size())));
        }
    }

    const QString path = webTokenPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    const QByteArray bytes = token.toUtf8() + '\n';

    const bool written = file.open(QIODevice::WriteOnly)
        && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(bytes) == bytes.size()
        && file.commit();

    if (!written) {
        return std::unexpected(QStringLiteral("cannot write %1: %2").arg(path, file.errorString()));
    }

    return token;
}

std::expected<QString, QString> ensureWebToken()
{
    if (auto token = readWebToken()) {
        return token;
    }

    return createWebToken();
}

bool webTokenMatches(const QString& given, const QString& token)
{
    const QString a = normalized(given);
    const QString b = normalized(token);

    // An unusable stored token matches nothing, an empty one least of all.
    if (!wellFormed(token) || a.size() != b.size()) {
        return false;
    }

    unsigned difference = 0;

    for (qsizetype i = 0; i < a.size(); ++i) {
        difference |= static_cast<unsigned>(a[i].unicode() ^ b[i].unicode());
    }

    return difference == 0;
}

} // namespace matute
