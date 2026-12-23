// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QLatin1StringView>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace matute::config {

// A combo: several commands run in order by one button or custom shortcut
// (`combo = "..."` where `action`, `layout` or `run` would be), each step
// starting once the one before it has taken effect. Steps are separated by
// "=>":
//
//   new-subtab => run claude
//   layout dev => wait 500ms => run make => focus-left
//
// A step is one of:
//   split-right    an action, by its [keybindings] name
//   layout dev     a new tab with that layout
//   run claude     the command typed into the focused pane, then Enter
//   type nano      the same without Enter
//   wait 500ms     a pause (ms or s, kMaxComboWaitMs at most)

// Steps a combo may have, and the longest pause of one.
inline constexpr int kMaxComboSteps = 16;
inline constexpr int kMaxComboWaitMs = 10000;

struct ComboStep {
    enum class Kind {
        Action,
        Layout,
        Run,
        Type,
        Wait,
    };

    Kind kind = Kind::Action;

    // The action's name, the layout's id or the text to type; empty for a
    // pause.
    QString text;

    // Wait: how long.
    int waitMs = 0;

    friend bool operator==(const ComboStep&, const ComboStep&) = default;
};

// The steps of a combo as written, or what is wrong with it ("step 2: there
// is no action “splt”"). Whether a layout exists is the caller's to check
// (comboLayouts).
std::expected<std::vector<ComboStep>, QString> parseCombo(QStringView text);

// The layouts the steps of a combo open, in order.
QStringList comboLayouts(const std::vector<ComboStep>& steps);

// Where a step of a combo is being typed in a settings file: the cursor
// (`position`) is inside the opening quote of a combo string of an inline
// table of the interface.buttons or [keybindings] custom list (a button's
// middle too), with no closing quote before it, at something that can be
// completed: the step's first word (an action's name or a keyword), or the
// layout after "layout ". Nothing for the free text of run, type and wait.
// `start` is where that word begins and `typed` the text up to the cursor.
struct ComboCompletion {
    enum class Field {
        Step,
        Layout,
    };

    Field field = Field::Step;
    qsizetype start = 0;
    QString typed;
};

std::optional<ComboCompletion> comboCompletionAt(QStringView text, qsizetype position);

// The same inside a combo's own text (a field that holds only the combo):
// `before` is what is written up to the cursor, and `start` counts from its
// beginning.
std::optional<ComboCompletion> comboStepCompletionAt(QStringView before);

// The keywords a step may start with ("run", "type", "layout", "wait"),
// each with what it does, for completion lists.
struct ComboKeyword {
    QLatin1StringView word;
    QLatin1StringView doc;
};

std::span<const ComboKeyword> comboKeywords();

// The syntax in a few lines, for the windows that edit combos.
QString comboHelp();

// What is wrong with a combo given the layouts there are (their ids), or
// empty: parseCombo's error, or a layout that doesn't exist.
QString comboProblem(QStringView text, const QStringList& layoutIds);

} // namespace matute::config
