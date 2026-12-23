// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/combo.h"

#include "config/buttons.h"
#include "config/keybindings.h"
#include "config/schema.h"

#include <QLatin1StringView>
#include <QRegularExpression>

#include <array>
#include <cmath>

namespace matute::config {

namespace {

constexpr QLatin1StringView kSeparator("=>");

// The text of a step after its keyword ("run claude" -> "claude"), or
// nullopt when the step doesn't start with that keyword and a space.
std::optional<QString> afterKeyword(const QString& step, QLatin1StringView keyword)
{
    if (!step.startsWith(keyword) || step.size() <= keyword.size() || !step.at(keyword.size()).isSpace()) {
        return std::nullopt;
    }

    return step.mid(keyword.size() + 1);
}

// "500ms", "2s", "1.5s" in milliseconds, or what is wrong with it.
std::expected<int, QString> parseWait(const QString& text)
{
    static const QRegularExpression pattern(QStringLiteral(R"(^(\d{1,6}(?:\.\d{1,3})?)\s*(ms|s)$)"));
    const QRegularExpressionMatch match = pattern.match(text.trimmed());

    if (!match.hasMatch()) {
        return std::unexpected(QStringLiteral("a wait is written like “wait 500ms” or “wait 2s”"));
    }

    const double amount = match.captured(1).toDouble();
    const double ms = match.captured(2) == QLatin1String("s") ? amount * 1000.0 : amount;

    if (ms < 1.0 || ms > kMaxComboWaitMs) {
        return std::unexpected(QStringLiteral("a wait is between 1ms and %1s").arg(kMaxComboWaitMs / 1000));
    }

    return static_cast<int>(std::lround(ms));
}

// One step, as written between two separators (leading space already gone).
std::expected<ComboStep, QString> parseStep(const QString& written)
{
    const QString name = written.trimmed();

    if (name.isEmpty()) {
        return std::unexpected(QStringLiteral("it is empty"));
    }

    // Actions first: "layouts" is one, "layout dev" is not.
    if (findAction(name) != nullptr) {
        return ComboStep{.kind = ComboStep::Kind::Action, .text = name, .waitMs = 0};
    }

    if (const std::optional<QString> found = afterKeyword(written, QLatin1StringView("run"))) {
        const QString& command = *found;

        if (command.trimmed().isEmpty()) {
            return std::unexpected(QStringLiteral("“run” needs a command"));
        }

        return ComboStep{.kind = ComboStep::Kind::Run, .text = command.trimmed(), .waitMs = 0};
    }

    // What is typed keeps its trailing spaces ("type nano " waits for a name).
    if (const std::optional<QString> found = afterKeyword(written, QLatin1StringView("type"))) {
        const QString& typed = *found;

        if (typed.trimmed().isEmpty()) {
            return std::unexpected(QStringLiteral("“type” needs the text to type"));
        }

        return ComboStep{.kind = ComboStep::Kind::Type, .text = typed, .waitMs = 0};
    }

    if (const std::optional<QString> found = afterKeyword(written, QLatin1StringView("layout"))) {
        const QString& id = *found;

        if (id.trimmed().isEmpty()) {
            return std::unexpected(QStringLiteral("“layout” needs a layout's name"));
        }

        return ComboStep{.kind = ComboStep::Kind::Layout, .text = id.trimmed(), .waitMs = 0};
    }

    if (const std::optional<QString> found = afterKeyword(written, QLatin1StringView("wait"))) {
        const QString& time = *found;
        const std::expected<int, QString> ms = parseWait(time);

        if (!ms) {
            return std::unexpected(ms.error());
        }

        return ComboStep{.kind = ComboStep::Kind::Wait, .text = {}, .waitMs = *ms};
    }

    if (name == QLatin1String("run") || name == QLatin1String("type") || name == QLatin1String("layout") || name == QLatin1String("wait")) {
        return std::unexpected(QStringLiteral("“%1” needs something after it").arg(name));
    }

    QStringList names;

    for (const ActionSpec& action : actionSpecs()) {
        names.append(action.name);
    }

    const QString guess = closestMatch(name, names);
    const QString hint = guess.isEmpty() ? QStringLiteral(" (a step is an action's name, or starts with run, type, layout or wait)") : QStringLiteral(". Did you mean “%1”?").arg(guess);
    return std::unexpected(QStringLiteral("there is no action “%1”%2").arg(name, hint));
}

} // namespace

std::expected<std::vector<ComboStep>, QString> parseCombo(QStringView text)
{
    const QStringList parts = text.toString().split(kSeparator);

    if (parts.size() > kMaxComboSteps) {
        return std::unexpected(QStringLiteral("a combo has %1 steps at most (this one has %2)").arg(kMaxComboSteps).arg(parts.size()));
    }

    std::vector<ComboStep> steps;
    steps.reserve(static_cast<std::size_t>(parts.size()));

    for (qsizetype i = 0; i < parts.size(); ++i) {
        QString written = parts.at(i);

        // The space before the keyword, and the one before the next "=>"
        // (only that one: a typed text may end in spaces of its own).
        while (!written.isEmpty() && written.front().isSpace()) {
            written.removeFirst();
        }

        if (i + 1 < parts.size() && written.endsWith(QLatin1Char(' '))) {
            written.chop(1);
        }

        std::expected<ComboStep, QString> step = parseStep(written);

        if (!step) {
            return std::unexpected(parts.size() == 1 ? step.error() : QStringLiteral("step %1: %2").arg(i + 1).arg(step.error()));
        }

        steps.push_back(std::move(*step));
    }

    return steps;
}

QStringList comboLayouts(const std::vector<ComboStep>& steps)
{
    QStringList ids;

    for (const ComboStep& step : steps) {
        if (step.kind == ComboStep::Kind::Layout) {
            ids.append(step.text);
        }
    }

    return ids;
}

std::span<const ComboKeyword> comboKeywords()
{
    static constexpr std::array keywords = {
        ComboKeyword{.word = QLatin1StringView("run"), .doc = QLatin1StringView("type a command and press Enter")},
        ComboKeyword{.word = QLatin1StringView("type"), .doc = QLatin1StringView("type a text, left at the prompt")},
        ComboKeyword{.word = QLatin1StringView("layout"), .doc = QLatin1StringView("a new tab with a layout")},
        ComboKeyword{.word = QLatin1StringView("wait"), .doc = QLatin1StringView("pause: 500ms, 2s")},
    };

    return keywords;
}

std::optional<ComboCompletion> comboCompletionAt(QStringView text, qsizetype position)
{
    if (position < 0 || position > text.size()) {
        return std::nullopt;
    }

    const qsizetype lineStart = text.left(position).lastIndexOf(QLatin1Char('\n')) + 1;
    const QString before = text.mid(lineStart, position - lineStart).toString();

    // `{ combo = "typed` or `, combo = "typed`: a key of an inline table
    // (a button's, its middle's or a shortcut's), then an unclosed string.
    static const QRegularExpression entry(QStringLiteral(R"([{,]\s*combo\s*=\s*"([^"\\]*)$)"));
    const QRegularExpressionMatch match = entry.match(before);

    // Either list that takes combos, dotted or under its table.
    static const QRegularExpression opening(QStringLiteral(R"(^\s*(?:(?:interface\s*\.\s*)?buttons|(?:keybindings\s*\.\s*)?custom)\s*=\s*\[)"));

    if (!match.hasMatch() || !insideInlineTableList(text, lineStart, opening)) {
        return std::nullopt;
    }

    const QString written = match.captured(1);
    std::optional<ComboCompletion> found = comboStepCompletionAt(written);

    if (found) {
        found->start += position - written.size();
    }

    return found;
}

std::optional<ComboCompletion> comboStepCompletionAt(QStringView before)
{
    // The step being typed: what follows the last "=>", without the space
    // after it.
    const QString written = before.toString();
    const qsizetype separator = written.lastIndexOf(kSeparator);
    QString step = separator < 0 ? written : written.mid(separator + kSeparator.size());

    while (!step.isEmpty() && step.front().isSpace()) {
        step.removeFirst();
    }

    if (const std::optional<QString> found = afterKeyword(step, QLatin1StringView("layout"))) {
        QString id = *found;

        while (!id.isEmpty() && id.front().isSpace()) {
            id.removeFirst();
        }

        return ComboCompletion{.field = ComboCompletion::Field::Layout, .start = written.size() - id.size(), .typed = id};
    }

    // Past the first word: the free text of run, type or wait (or nothing
    // that could become a step).
    if (step.contains(QLatin1Char(' '))) {
        return std::nullopt;
    }

    return ComboCompletion{.field = ComboCompletion::Field::Step, .start = written.size() - step.size(), .typed = step};
}

QString comboHelp()
{
    return QStringLiteral(
        "Steps run in order, separated by =>, each once the one before it is done. A step is an action's name as in "
        "[keybindings] (new-subtab, split-right), “layout dev” for a new tab with a layout, “run claude” to type a "
        "command and press Enter, “type nano ” to leave it at the prompt, or “wait 500ms” to pause. Ctrl+Space lists what a step can be."
    );
}

QString comboProblem(QStringView text, const QStringList& layoutIds)
{
    const std::expected<std::vector<ComboStep>, QString> steps = parseCombo(text);

    if (!steps) {
        return steps.error();
    }

    for (const QString& id : comboLayouts(*steps)) {
        if (!layoutIds.contains(id)) {
            return QStringLiteral("there is no layout “%1”").arg(id);
        }
    }

    return {};
}

} // namespace matute::config
