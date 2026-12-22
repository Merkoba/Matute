// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/custom_shortcuts.h"

#include "config/keybindings.h"
#include "config/schema.h"

#include <QRegularExpression>

namespace matute::config {

QString formatCustomShortcuts(const std::vector<CustomShortcut>& shortcuts)
{
    if (shortcuts.empty()) {
        return QStringLiteral("[]");
    }

    QString out = QStringLiteral("[\n");

    for (const CustomShortcut& shortcut : shortcuts) {
        // enter is written only where it says something: a typed command
        // that waits at the prompt.
        const ButtonCommand& command = shortcut.command;
        const bool waits = command.kind == ButtonKind::Run && !command.enter;

        out += QStringLiteral("    { keys = %1, %2 = %3%4 },\n")
                   .arg(formatKeysValue(shortcut.keys), buttonKindKey(command.kind), tomlString(command.command), waits ? QStringLiteral(", enter = false") : QString());
    }

    return out + QLatin1Char(']');
}

QString describeCustomShortcut(const CustomShortcut& shortcut)
{
    const ButtonCommand& command = shortcut.command;

    if (command.kind == ButtonKind::Layout) {
        return command.command.isEmpty() ? QStringLiteral("New Tab: (no layout yet)") : QStringLiteral("New Tab: %1").arg(command.command);
    }

    // One line, short enough for a row or a message (a command may be
    // several lines and thousands of characters).
    constexpr qsizetype kLongest = 80;
    QString line = command.command.simplified();

    if (line.size() > kLongest) {
        line = line.left(kLongest - 1) + QStringLiteral("…");
    }

    return line.isEmpty() ? QStringLiteral("Nothing yet") : line;
}

std::optional<ShortcutCompletion> customShortcutCompletionAt(QStringView text, qsizetype position)
{
    if (position < 0 || position > text.size()) {
        return std::nullopt;
    }

    const qsizetype lineStart = text.left(position).lastIndexOf(QLatin1Char('\n')) + 1;
    const QString before = text.mid(lineStart, position - lineStart).toString();

    // `, layout = "typed`: a key of an inline table, then an unclosed string.
    static const QRegularExpression entry(QStringLiteral(R"([{,]\s*layout\s*=\s*"([^"\\]*)$)"));

    // The custom list: under [keybindings], or written as keybindings.custom.
    static const QRegularExpression opening(QStringLiteral(R"(^\s*(?:keybindings\s*\.\s*)?custom\s*=\s*\[)"));

    const QRegularExpressionMatch match = entry.match(before);

    if (!match.hasMatch() || !insideInlineTableList(text, lineStart, opening)) {
        return std::nullopt;
    }

    const QString typed = match.captured(1);
    return ShortcutCompletion{.start = position - typed.size(), .typed = typed};
}

QStringList layoutIdsIn(QStringView text)
{
    // [layouts.dev] or [layouts."two words"], not their [layouts.dev.panes].
    static const QRegularExpression header(QStringLiteral(R"re(^\s*\[\s*layouts\s*\.\s*(?:([A-Za-z0-9_-]+)|"([^"\\]*)")\s*\]\s*(?:#.*)?$)re"), QRegularExpression::MultilineOption);
    QStringList ids;
    QRegularExpressionMatchIterator matches = header.globalMatchView(text);

    while (matches.hasNext()) {
        const QRegularExpressionMatch match = matches.next();
        const QString id = match.captured(1).isEmpty() ? match.captured(2) : match.captured(1);

        if (!id.isEmpty() && !ids.contains(id)) {
            ids.append(id);
        }
    }

    return ids;
}

} // namespace matute::config
