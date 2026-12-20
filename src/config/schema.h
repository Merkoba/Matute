// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/settings.h"

#include <QLatin1StringView>
#include <QString>
#include <QStringList>

#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace matute::config {

// The settings schema: one row per setting with its TOML table and key, the
// Settings member it fills, its bounds and its documentation. Validation,
// typo suggestions, the generated reference file and the settings editor
// all come from this table (schema.cpp kSpecs).

// When a changed value takes effect.
enum class Apply {
    // At once, in every pane.
    Live,

    // For panes opened after the change; running shells keep theirs.
    NewPanes,

    // When the GUI starts again (closing the window keeps the sessions).
    Restart,
};

// "applies at once", "applies to new panes", "applies after restarting Matute"
QString describeApply(Apply apply);

// Longest value of a free-form string setting (terminal.shell, font.family).
// The daemon refuses a session.attach whose shell is longer (server.cpp
// kMaxShortText), which would keep the window from ever attaching.
inline constexpr qsizetype kMaxSettingText = 4096;

using Palette = std::array<Rgba, 16>;
using Buttons = std::vector<ButtonDefinition>;

// The member a setting fills; its type is the setting's TOML type.
using Field = std::variant<
    bool Settings::*,
    int Settings::*,
    double Settings::*,
    QString Settings::*,
    QStringList Settings::*,
    Rgba Settings::*,
    Palette Settings::*,
    Buttons Settings::*>;

struct SettingSpec {
    QLatin1StringView table;
    QLatin1StringView key;
    Field field;

    // Inclusive bounds of numbers (unused for other types).
    double minimum = 0;
    double maximum = 0;

    Apply apply = Apply::Live;

    // The values a string setting accepts, or each item of a list of
    // strings (empty: any string).
    // The explicit default lets the designated initializers in schema.cpp omit it without
    // tripping -Wmissing-field-initializers, so clang-tidy's "redundant" is a false positive.
    std::span<const QLatin1StringView> choices = {}; // NOLINT(readability-redundant-member-init)

    // Reference comment, one paragraph; wrapped when the reference is written.
    QLatin1StringView doc;

    // "font.size"
    [[nodiscard]] QString name() const;
};

std::span<const SettingSpec> settingSpecs();

// Table names in reference order.
QStringList settingTables();

// The spec for table.key, or null.
const SettingSpec* findSetting(QStringView table, QStringView key);

// What a value must look like, for error messages and the reference:
// "a number from 4 to 96", "a color (\"#rrggbb\" or \"#rrggbbaa\")", ...
QString describeType(const SettingSpec& spec);

// text as a TOML basic string: quoted, with the escapes it needs.
QString tomlString(const QString& text);

// The setting's value in settings as a TOML literal ("13.0", "\"Iosevka\"",
// a multi-line array for the palette).
QString formatValue(const SettingSpec& spec, const Settings& settings);

// The setting as a line that stands on its own, with a dotted key:
// `table.key = value` (several lines for the palette).
QString formatAssignment(const SettingSpec& spec, const Settings& settings);

// The candidate closest to word if it is close enough to be a likely typo
// (case, '-' vs '_' and small edit distances), else an empty string.
QString closestMatch(QStringView word, const QStringList& candidates);

// Edit distance with adjacent transpositions (optimal string alignment).
int editDistance(QStringView a, QStringView b);

// The generated reference: every setting with its documentation and default,
// as valid TOML. When overridden is given, each setting the user set also
// shows their value as a comment.
struct ReferenceEntry {
    const SettingSpec* spec = nullptr;

    // A [keybindings] entry instead (spec is null). The explicit default
    // keeps GCC's -Wmissing-field-initializers quiet when it is left out.
    std::optional<Action> action = {}; // NOLINT(readability-redundant-member-init)

    // 0-based lines covered by the entry (its comment and its value).
    int firstLine = 0;
    int lastLine = 0;
};

struct Reference {
    QString text;
    std::vector<ReferenceEntry> entries;

    // The entry covering a 0-based line, or null.
    [[nodiscard]] const ReferenceEntry* entryAt(int line) const;
};

Reference buildReference(const Settings* user = nullptr, std::span<const SettingSpec* const> overridden = {});

} // namespace matute::config
