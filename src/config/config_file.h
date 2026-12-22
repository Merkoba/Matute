// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/schema.h"
#include "config/settings.h"

#include <QString>

#include <expected>
#include <map>
#include <vector>

namespace matute::config {

// The user's settings file: config.toml in the config directory, holding
// only what the user changed. Parsing is TOML 1.0 (toml++, used only in
// config_file.cpp) followed by a check of every table, key and value against
// the schema. Nothing here writes TOML from a parsed tree, so the user's
// comments and formatting are never touched (setLayouts alone writes whole
// sections anew, and only those of the layouts that changed).

enum class Severity {
    // The file can't be used (syntax, wrong type, out of range).
    Error,

    // Something is ignored (an unknown table or key, usually a typo; a
    // value that isn't one of a setting's choices, such as an animation or
    // theme that no longer exists).
    Warning,

    // Harmless, e.g. a value equal to its default.
    Hint,
};

struct Diagnostic {
    Severity severity = Severity::Error;

    // 1-based position in the text; line 0 is the whole file.
    int line = 0;
    int column = 0;

    // Characters (UTF-16 code units) marked from column; 0 marks to the end
    // of the line.
    int length = 0;

    QString message;

    // A quick fix: replace the marked range with this text (empty: none).
    QString replacement;
};

struct ParseResult {
    // The defaults with every valid value of the file applied, even when
    // other parts have errors.
    Settings settings;

    std::vector<Diagnostic> diagnostics;

    // Settings the file gives a valid value to, in schema order.
    std::vector<const SettingSpec*> present;

    [[nodiscard]] bool hasErrors() const;
    [[nodiscard]] int count(Severity severity) const;
};

// Parses and checks a settings file's text. Never fails: problems are
// diagnostics, sorted by position.
ParseResult parseSettings(const QString& text);

// $MATUTE_CONFIG_DIR/matute, else $XDG_CONFIG_HOME/matute (~/.config/matute).
QString configDirectory();

// configDirectory()/config.toml
QString configFilePath();

// The file's text; a missing file reads as empty. Fails for a file that is
// too large, can't be read, or isn't valid UTF-8.
std::expected<QString, QString> readConfigText(const QString& path);

// Writes atomically (temporary file + rename), creating the directory.
std::expected<void, QString> writeConfigText(const QString& path, const QString& text);

// What a new settings file starts with: a short comment pointing at the
// reference, no settings.
QString newFileTemplate();

// Adds a setting to the user's text, with the value from settings (normally
// the defaults), as a line that stands on its own: `table.key = value` at the
// top level, after the settings already there and above the first [section]
// (below one, TOML reads it as part of that section). A file that writes the
// setting's table as a [table] section gets `key = value` under it instead.
// When the file already sets it, nothing changes and the result points at
// the existing value. Fails (with a message for the user) when the text
// doesn't parse or the table can't take a new line (an inline table).
struct Insertion {
    QString text;

    // Character offset of the inserted (or existing) value in text.
    qsizetype position = 0;

    bool inserted = false;
};

std::expected<Insertion, QString> insertSetting(const QString& text, const SettingSpec& spec, const Settings& settings);

// An action added under [keybindings] (a section, started at the end of the
// file if it's missing), with its default keys.
std::expected<Insertion, QString> insertKeyBinding(const QString& text, Action action);

// The user's text with a setting set to its value in settings: an existing
// value is replaced in place (the rest of the line, comments included,
// stays), a missing one is added like insertSetting. For quick changes from
// the GUI (the sidebar's background switcher). Fails like insertSetting, and
// for a list written as [[sections]], which has no value to replace.
std::expected<QString, QString> setSetting(const QString& text, const SettingSpec& spec, const Settings& settings);

// The user's text without a setting, so it goes back to following its
// default (the Buttons window saving the default buttons): the lines of its
// `key = value` are removed, with one of the blank lines that would be left
// doubled (or left trailing at the end of the file); the rest stays, and a
// text that doesn't set it comes back as it is. Fails (with a message for the
// user) when the text doesn't parse or the value doesn't stand on lines of
// its own (inside an inline table, or a list written as [[sections]]).
std::expected<QString, QString> unsetSetting(const QString& text, const SettingSpec& spec);

// The user's text with its [keybindings] set to these (the Key Bindings
// window): `keys` holds the actions to bind otherwise than by default (an
// empty list unbinds one; an entry equal to the default is the same as none),
// `custom` the user's own shortcuts. A line that already reads that way stays
// as written, comments included; a changed one gets its value replaced, an
// action back to its default loses its line, and new lines go at the end of
// the section (started at the end of the file when missing). Names that
// aren't actions stay. Fails (with a message for the user) when the file has
// errors or [keybindings] isn't written as a section.
std::expected<QString, QString> setKeyBindings(const QString& text, const std::map<Action, std::vector<QKeyCombination>>& keys, const std::vector<CustomShortcut>& custom);

// The user's text with its tab layouts replaced by layouts, in that order
// (the Layouts window). A layout the file already has unchanged keeps its text
// as written, comments included; a changed or new one is written fresh
// (formatLayout), a missing one is removed, and everything else in the file
// stays. The layouts end up together, where the file's first one was (at the
// end if it had none). Fails (with a message for the user) when the file has
// errors, when a layout isn't written as a [layouts.<name>] section (an
// inline table or dotted keys can't be replaced), or when layouts has an
// empty or repeated id or a shape that doesn't parse.
std::expected<QString, QString> setLayouts(const QString& text, const std::vector<LayoutDefinition>& layouts);

} // namespace matute::config
