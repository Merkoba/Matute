// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/buttons.h"

#include "config/schema.h"

#include <QRegularExpression>

namespace matute::config {

namespace {

// True if the line starting at lineStart is inside the interface.buttons
// list: it opens the list itself, or only button lines, blank lines and
// comments lie between it and the line that does.
bool insideButtonsList(QStringView text, qsizetype lineStart)
{
    static const QRegularExpression opening(QStringLiteral(R"(^\s*(?:interface\s*\.\s*)?buttons\s*=\s*\[)"));
    qsizetype begin = lineStart;
    qsizetype end = text.indexOf(QLatin1Char('\n'), lineStart);

    while (true) {
        const QString line = text.mid(begin, (end < 0 ? text.size() : end) - begin).toString();
        const QString trimmed = line.trimmed();

        if (opening.match(line).hasMatch()) {
            return true;
        }

        const bool listLine = trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('{')) || trimmed.startsWith(QLatin1Char('#'));

        if (!listLine || begin == 0) {
            return false;
        }

        end = begin - 1;
        begin = text.left(end).lastIndexOf(QLatin1Char('\n')) + 1;
    }
}

} // namespace

QLatin1StringView buttonKindKey(ButtonDefinition::Kind kind)
{
    switch (kind) {
    case ButtonDefinition::Kind::Action:
        break;
    case ButtonDefinition::Kind::Layout:
        return QLatin1StringView("layout");
    case ButtonDefinition::Kind::Run:
        return QLatin1StringView("run");
    }

    return QLatin1StringView("action");
}

QString formatButtons(const std::vector<ButtonDefinition>& buttons)
{
    if (buttons.empty()) {
        return QStringLiteral("[]");
    }

    QString out = QStringLiteral("[\n");

    for (const ButtonDefinition& button : buttons) {
        // enter is written only where it says something: a run button that
        // leaves its command at the prompt.
        const bool waits = button.kind == ButtonDefinition::Kind::Run && !button.enter;
        const QString enter = waits ? QStringLiteral(", enter = false") : QString();
        out += QStringLiteral("    { icon = %1, %2 = %3%4 },\n").arg(tomlString(button.icon), buttonKindKey(button.kind), tomlString(button.command), enter);
    }

    return out + QLatin1Char(']');
}

std::optional<ButtonCompletion> buttonCompletionAt(QStringView text, qsizetype position)
{
    if (position < 0 || position > text.size()) {
        return std::nullopt;
    }

    const qsizetype lineStart = text.left(position).lastIndexOf(QLatin1Char('\n')) + 1;
    const QString before = text.mid(lineStart, position - lineStart).toString();

    // `{ icon = "typed` or `, action = "typed`: a key of an inline table,
    // then an unclosed string.
    static const QRegularExpression entry(QStringLiteral(R"([{,]\s*(icon|action)\s*=\s*"([^"\\]*)$)"));
    const QRegularExpressionMatch match = entry.match(before);

    if (!match.hasMatch() || !insideButtonsList(text, lineStart)) {
        return std::nullopt;
    }

    const QString typed = match.captured(2);

    return ButtonCompletion{
        .field = match.captured(1) == QLatin1String("icon") ? ButtonCompletion::Field::Icon : ButtonCompletion::Field::Action,
        .start = position - typed.size(),
        .typed = typed,
    };
}

} // namespace matute::config
