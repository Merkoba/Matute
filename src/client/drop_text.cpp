// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/drop_text.h"

#include <QMimeData>
#include <QUrl>

#include <algorithm>

namespace matute::client {

namespace {

// Characters a shell never treats specially inside a word (letters and
// digits from any script count too).
bool isShellSafe(QChar c)
{
    static constexpr QStringView kSafePunctuation = u"_-+=@%:,./";
    return c.isLetterOrNumber() || kSafePunctuation.contains(c);
}

} // namespace

QString shellQuote(QStringView word)
{
    if (!word.isEmpty() && std::ranges::all_of(word, isShellSafe)) {
        return word.toString();
    }

    if (!word.contains(u'\'')) {
        return u'\'' + word.toString() + u'\'';
    }

    // Claude Code strips the outer quotes and then backslash escapes, so the
    // usual 'it'\''s' would reach it as it''s; escaping each unsafe character
    // reads the same in a shell and in Claude Code. Surrogate halves (emoji
    // and other non-BMP characters) are never special, and a backslash
    // between the two would split the pair.
    QString escaped;
    escaped.reserve(word.size() * 2);

    for (const QChar c : word) {
        if (!isShellSafe(c) && !c.isSurrogate()) {
            escaped += u'\\';
        }

        escaped += c;
    }

    return escaped;
}

QString dropPasteText(const QMimeData& mime)
{
    if (mime.hasUrls()) {
        QString text;

        for (const QUrl& url : mime.urls()) {
            if (!url.isValid() || url.isEmpty()) {
                continue;
            }

            const QString word = url.isLocalFile() ? url.toLocalFile() : url.toString();

            if (!word.isEmpty()) {
                text += shellQuote(word) + u' ';
            }
        }

        if (!text.isEmpty()) {
            return text;
        }
    }

    return mime.hasText() ? mime.text() : QString();
}

} // namespace matute::client
