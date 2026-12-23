// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/config_file.h"

#include "config/color_themes.h"
#include "config/combo.h"
#include "config/layout_edit.h"
#include "config/tab_symbols.h"
#include "protocol/layout.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringDecoder>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <string_view>

// toml++ is used header-only and without exceptions (parse() returns a
// parse_result), in this file only. Its formatters aren't needed: Matute
// never writes TOML from a parsed tree.
#define TOML_HEADER_ONLY 1
#define TOML_EXCEPTIONS 0
#define TOML_ENABLE_FORMATTERS 0
#include <toml++/toml.hpp>

namespace matute::config {

namespace {

// Largest settings file read (a real one is a few kilobytes).
constexpr qint64 kMaxFileSize = qint64{1} * 1024 * 1024;

// Positions from toml++ are 1-based lines and columns counted in code
// points; QString columns are UTF-16 code units. Lines keeps the text's
// lines to convert between the two.
class Lines {
public:
    explicit Lines(const QString& text)
        : m_lines(text.split(QLatin1Char('\n')))
    {
        qsizetype offset = 0;

        for (const QString& line : m_lines) {
            m_offsets.push_back(offset);
            offset += line.size() + 1;
        }
    }

    // UTF-16 column (1-based) of a code point column on a 1-based line.
    [[nodiscard]] int column(int line, int codePointColumn) const
    {
        if (line < 1 || line > m_lines.size()) {
            return codePointColumn;
        }

        const QString& text = m_lines.at(line - 1);
        qsizetype index = 0;

        for (int point = 1; point < codePointColumn && index < text.size(); ++point) {
            index += (text.at(index).isHighSurrogate() && index + 1 < text.size()) ? 2 : 1;
        }

        return static_cast<int>(index) + 1;
    }

    // Character offset of a 1-based line and UTF-16 column.
    [[nodiscard]] qsizetype offset(int line, int column) const
    {
        if (line < 1 || static_cast<std::size_t>(line) > m_offsets.size()) {
            return m_offsets.empty() ? 0 : m_offsets.back() + m_lines.back().size();
        }

        return m_offsets.at(static_cast<std::size_t>(line - 1)) + std::max(column - 1, 0);
    }

    // Character offset of a toml++ position (its column counts code points).
    [[nodiscard]] qsizetype offset(const toml::source_position& at) const
    {
        const int line = static_cast<int>(at.line);
        return offset(line, column(line, static_cast<int>(at.column)));
    }

    // Offset just past the end of a 1-based line (its '\n' included, if any).
    [[nodiscard]] qsizetype lineEnd(int line) const
    {
        const qsizetype start = offset(line, 1);
        return start + m_lines.at(line - 1).size() + (line < m_lines.size() ? 1 : 0);
    }

    [[nodiscard]] const QString& text(int line) const { return m_lines.at(line - 1); }
    [[nodiscard]] int count() const { return static_cast<int>(m_lines.size()); }

private:
    QStringList m_lines;
    std::vector<qsizetype> m_offsets;
};

QString fromToml(std::string_view text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Parses settings text as TOML (the result owns its nodes).
toml::parse_result parseToml(const QString& text)
{
    const QByteArray utf8 = text.toUtf8();
    return toml::parse(std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())));
}

// Collects diagnostics with positions converted to UTF-16 columns.
class Checker {
public:
    explicit Checker(const QString& text)
        : m_lines(text)
    {
    }

    ParseResult result;

    void add(Severity severity, const toml::source_region& region, QString message, QString replacement = {})
    {
        const int line = static_cast<int>(region.begin.line);
        const int column = m_lines.column(line, static_cast<int>(region.begin.column));
        int length = 0;

        // Multi-line regions mark to the end of the first line.
        if (region.end.line == region.begin.line && region.end.column > region.begin.column) {
            length = m_lines.column(line, static_cast<int>(region.end.column)) - column;
        }

        result.diagnostics.push_back(Diagnostic{
            .severity = severity,
            .line = line,
            .column = column,
            .length = length,
            .message = std::move(message),
            .replacement = std::move(replacement),
        });
    }

    void checkRoot(const toml::table& root)
    {
        QStringList tables = settingTables();
        tables.append(QStringLiteral("keybindings"));
        tables.append(QStringLiteral("layouts"));
        applyTheme(root);

        for (auto&& [key, node] : root) {
            const QString name = fromToml(key.str());

            if (name == QLatin1String("layouts")) {
                checkLayouts(node);
                continue;
            }

            if (name == QLatin1String("keybindings")) {
                checkKeyBindings(node);
                continue;
            }

            if (tables.contains(name)) {
                if (const toml::table* table = node.as_table()) {
                    checkTable(name, *table);
                } else {
                    add(Severity::Error, node.source(), QStringLiteral("“%1” is a group of settings, not one: write them as %1.name = value").arg(name));
                }

                continue;
            }

            if (node.is_table()) {
                unknownTable(name, key.source(), tables);
            } else {
                settingOutsideTable(name, key.source());
            }
        }
    }

    // Keeps the settings the file sets in schema order, layouts in file
    // order (toml++ tables are sorted by key), and diagnostics by position.
    void finish()
    {
        std::ranges::sort(m_layoutLines, {}, &std::pair<int, std::size_t>::first);
        std::vector<LayoutDefinition> layouts;
        layouts.reserve(m_layoutLines.size());

        for (const auto& [line, index] : m_layoutLines) {
            layouts.push_back(std::move(result.settings.layouts.at(index)));
        }

        result.settings.layouts = std::move(layouts);

        // A layout's subtabs are other layouts of the file, a few at most.
        for (const LayoutSubtab& named : m_layoutSubtabs) {
            const auto owner = std::ranges::find(result.settings.layouts, named.layout, &LayoutDefinition::id);

            // The layout itself was left out (a broken shape).
            if (owner == result.settings.layouts.end()) {
                continue;
            }

            if (named.subtab == named.layout) {
                add(Severity::Warning, named.where, QStringLiteral("layouts.%1.subtabs: a layout can't be its own subtab, so this one is ignored").arg(named.layout));
            } else if (std::ranges::find(result.settings.layouts, named.subtab, &LayoutDefinition::id) == result.settings.layouts.end()) {
                add(Severity::Warning, named.where, QStringLiteral("layouts.%1.subtabs: there is no layout “%2”, so this subtab is ignored").arg(named.layout, named.subtab));
            } else if (owner->subtabs.size() >= kMaxLayoutSubtabs) {
                add(Severity::Warning, named.where, QStringLiteral("layouts.%1.subtabs: a layout opens %2 subtabs at most, so this one is ignored").arg(named.layout, QString::number(kMaxLayoutSubtabs)));
            } else {
                owner->subtabs.append(named.subtab);
            }
        }

        // A button of a layout the file doesn't have can't open anything.
        for (const ButtonLayout& named : m_buttonLayouts) {
            if (std::ranges::find(result.settings.layouts, named.id, &LayoutDefinition::id) != result.settings.layouts.end()) {
                continue;
            }

            if (named.middle) {
                add(Severity::Warning, named.where, QStringLiteral("interface.buttons: there is no layout “%1”, so the middle click is ignored").arg(named.id));

                for (ButtonDefinition& button : result.settings.buttons) {
                    if (button.middle && button.middle->kind == named.kind && button.middle->command == named.command) {
                        button.middle.reset();
                    }
                }

                continue;
            }

            add(Severity::Warning, named.where, QStringLiteral("interface.buttons: there is no layout “%1”, so the button is ignored").arg(named.id));

            std::erase_if(result.settings.buttons, [&named](const ButtonDefinition& button) {
                return button.kind == named.kind && button.command == named.command;
            });
        }

        // Nor a shortcut of one.
        for (const ShortcutLayout& named : m_shortcutLayouts) {
            if (std::ranges::find(result.settings.layouts, named.id, &LayoutDefinition::id) != result.settings.layouts.end()) {
                continue;
            }

            add(Severity::Warning, named.where, QStringLiteral("keybindings.custom: there is no layout “%1”, so the shortcut is ignored").arg(named.id));

            std::erase_if(result.settings.customShortcuts, [&named](const CustomShortcut& shortcut) {
                return shortcut.command.kind == named.kind && shortcut.command.command == named.command;
            });
        }

        std::ranges::sort(result.present, std::less{});

        std::ranges::stable_sort(result.diagnostics, [](const Diagnostic& a, const Diagnostic& b) {
            return std::pair(a.line, a.column) < std::pair(b.line, b.column);
        });
    }

private:
    // colors.theme sets the baseline of the other [colors] keys, so it is
    // read before them (toml++ sorts keys, putting "theme" last): the keys
    // the file sets then replace the theme's colors, and "same as the
    // default" compares them with the theme's. An invalid name is left to
    // checkValue, which reports it.
    void applyTheme(const toml::table& root)
    {
        const auto* name = root["colors"]["theme"].as_string();
        const ColorTheme* theme = name != nullptr ? findColorTheme(fromToml(name->get())) : nullptr;

        if (theme != nullptr && theme->name != m_baseline.colorTheme) {
            applyColorTheme(*theme, m_baseline);
            applyColorTheme(*theme, result.settings);
            m_themed = true;
        }
    }

    // A key the file binds to an action, and where it is written.
    struct BoundKey {
        QKeyCombination key;
        toml::source_region where;
    };

    // [keybindings]: action = "key", [ "key", ... ], or "" / [] to unbind.
    // An action with any bad key keeps its default keys.
    void checkKeyBindings(const toml::node& node)
    {
        const toml::table* table = node.as_table();

        if (table == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("“keybindings” must be a table: put the keys under [keybindings]"));
            return;
        }

        std::map<Action, std::vector<BoundKey>> bound;
        const toml::node* custom = nullptr;

        for (auto&& [key, value] : *table) {
            const QString name = fromToml(key.str());

            // The user's own shortcuts sit beside the actions (no action has this name).
            if (name == QLatin1String("custom")) {
                custom = &value;
                continue;
            }

            const ActionSpec* spec = findAction(name);

            if (spec == nullptr) {
                if (!misplacedSetting(QStringLiteral("keybindings"), name, value, key.source())) {
                    unknownAction(name, key.source());
                }

                continue;
            }

            auto keys = checkActionKeys(*spec, value);

            // The defaults written out change nothing (and the reference,
            // which writes them all, parses to the defaults).
            if (keys && !std::ranges::equal(*keys, defaultKeys(spec->action), {}, &BoundKey::key)) {
                bound.insert_or_assign(spec->action, std::move(*keys));
            }
        }

        for (const auto& [action, keys] : bound) {
            std::vector<QKeyCombination>& out = result.settings.keyBindings[action];

            for (const BoundKey& entry : keys) {
                out.push_back(entry.key);
            }
        }

        checkKeyConflicts(bound);

        // After the actions' conflicts, so the shortcuts are checked against
        // the keys the actions end up with.
        if (custom != nullptr) {
            checkCustomShortcuts(*custom);
        }
    }

    void unknownAction(const QString& name, const toml::source_region& where)
    {
        QStringList names;

        for (const ActionSpec& spec : actionSpecs()) {
            names.append(spec.name);
        }

        const QString guess = closestMatch(name, names);

        if (!guess.isEmpty()) {
            add(Severity::Warning, where, QStringLiteral("Unknown action “%1” in [keybindings]. Did you mean “%2”?").arg(name, guess), guess);
        } else {
            add(Severity::Warning, where, QStringLiteral("Unknown action “%1” in [keybindings] (the Reference lists them all)").arg(name));
        }
    }

    // The keys of one action, or nullopt (with errors) if any is bad.
    std::optional<std::vector<BoundKey>> checkActionKeys(const ActionSpec& spec, const toml::node& value)
    {
        auto keys = checkKeys(QStringLiteral("keybindings.") + spec.name, value);

        if (keys && std::ranges::equal(*keys, defaultKeys(spec.action), {}, &BoundKey::key)) {
            add(Severity::Hint, value.source(), QStringLiteral("Same as the default; this line can be removed"));
        }

        return keys;
    }

    // A key, a list of keys or "" (none), or nullopt (with errors) if any is
    // bad. `what` names the value in messages ("keybindings.new-tab").
    std::optional<std::vector<BoundKey>> checkKeys(const QString& what, const toml::node& value)
    {
        std::vector<const toml::node*> items;

        if (value.is_string()) {
            // "" unbinds, like [].
            if (!value.as_string()->get().empty()) {
                items.push_back(&value);
            }
        } else if (const toml::array* array = value.as_array()) {
            if (std::cmp_greater(array->size(), kMaxKeysPerAction)) {
                add(Severity::Error, value.source(), QStringLiteral("%1 has %2 keys; %3 at most").arg(what).arg(array->size()).arg(kMaxKeysPerAction));
                return std::nullopt;
            }

            for (const toml::node& item : *array) {
                items.push_back(&item);
            }
        } else {
            add(Severity::Error, value.source(), QStringLiteral("%1 must be a key like \"ctrl+shift+t\", a list of keys, or \"\" to unbind it").arg(what));
            return std::nullopt;
        }

        std::vector<BoundKey> keys;
        bool ok = true;

        for (const toml::node* item : items) {
            const auto* text = item->as_string();

            if (text == nullptr || text->get().empty()) {
                add(Severity::Error, item->source(), QStringLiteral("%1: each key must be a non-empty string like \"ctrl+shift+t\"").arg(what));
                ok = false;
                continue;
            }

            const auto key = parseKey(fromToml(text->get()));

            if (!key) {
                add(Severity::Error, item->source(), QStringLiteral("%1: %2").arg(what, key.error()));
                ok = false;
                continue;
            }

            if (const QString problem = unsuitableKey(*key); !problem.isEmpty()) {
                add(Severity::Error, item->source(), QStringLiteral("%1: %2").arg(what, problem));
                ok = false;
                continue;
            }

            // Ctrl+? arrives as Ctrl+Shift+?: suggest the Shift.
            if (const auto shifted = withNeededShift(*key)) {
                add(
                    Severity::Warning,
                    item->source(),
                    QStringLiteral("%1: %2 is typed with Shift, so this never fires; write \"%3\"").arg(what, displayKey(*key), formatKey(*shifted)),
                    QStringLiteral("\"%1\"").arg(formatKey(*shifted))
                );
            }

            const bool repeated = std::ranges::any_of(keys, [&key](const BoundKey& entry) {
                return entry.key == *key;
            });

            if (repeated) {
                add(Severity::Hint, item->source(), QStringLiteral("%1 is listed twice").arg(displayKey(*key)));
                continue;
            }

            keys.push_back(BoundKey{.key = *key, .where = item->source()});
        }

        if (!ok) {
            return std::nullopt;
        }

        return keys;
    }

    // [keybindings] custom: a list of { keys, run | layout | combo [, enter] }. A
    // shortcut that can't work is left out with a warning; a key that an
    // action or an earlier shortcut already has is an error and is dropped.
    void checkCustomShortcuts(const toml::node& node)
    {
        const toml::array* list = node.as_array();

        if (list == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("keybindings.custom must be a list, like [ { keys = \"ctrl+alt+g\", run = \"git status\" } ]"));
            return;
        }

        if (std::cmp_greater(list->size(), kMaxCustomShortcuts)) {
            add(Severity::Error, node.source(), QStringLiteral("keybindings.custom has %1 shortcuts; %2 at most").arg(list->size()).arg(kMaxCustomShortcuts));
            return;
        }

        // Who has each key so far: the actions, then each shortcut kept.
        std::map<int, QString> owners;

        for (const ActionSpec& spec : actionSpecs()) {
            for (const QKeyCombination key : result.settings.keysFor(spec.action)) {
                owners.emplace(key.toCombined(), QString(spec.name));
            }
        }

        for (const toml::node& item : *list) {
            if (const toml::table* table = item.as_table()) {
                checkCustomShortcut(*table, item.source(), owners);
            } else {
                add(Severity::Error, item.source(), QStringLiteral("A custom shortcut must be a table, like { keys = \"ctrl+alt+g\", run = \"git status\" }"));
            }
        }
    }

    // One custom shortcut, added to the settings when it can work.
    void checkCustomShortcut(const toml::table& table, const toml::source_region& where, std::map<int, QString>& owners)
    {
        static const QStringList keys = {
            QStringLiteral("keys"),
            QStringLiteral("run"),
            QStringLiteral("layout"),
            QStringLiteral("combo"),
            QStringLiteral("enter"),
        };

        std::optional<std::vector<BoundKey>> bound;
        CommandCheck command;

        for (auto&& [key, value] : table) {
            const QString name = fromToml(key.str());

            if (name == QLatin1String("action")) {
                add(Severity::Warning, key.source(), QStringLiteral("A custom shortcut doesn't run a single action: bind the action by its name in [keybindings] instead"));
                command.usable = false;
            } else if (!keys.contains(name)) {
                unknownLayoutKey(QStringLiteral("“%1” in a custom shortcut").arg(name), name, keys, key.source());
            } else if (name == QLatin1String("keys")) {
                bound = checkKeys(QStringLiteral("keybindings.custom"), value);

                if (!bound) {
                    return;
                }
            } else if (!checkCommandKey(QStringLiteral("The shortcut's"), name, value, command)) {
                return;
            }
        }

        if (!bound || bound->empty()) {
            add(Severity::Warning, where, QStringLiteral("A custom shortcut needs keys, like keys = \"ctrl+alt+g\", so this one is ignored"));
            return;
        }

        if (command.commands != 1) {
            add(Severity::Warning, where, QStringLiteral("A custom shortcut needs one of run, layout or combo, so this one is ignored"));
            return;
        }

        if (!command.usable) {
            return;
        }

        CustomShortcut shortcut;
        shortcut.command = command.command;
        shortcut.command.enter = shortcut.command.enter || shortcut.command.kind != ButtonKind::Run;
        const QString label = QStringLiteral("the custom shortcut “%1”").arg(describeCustomShortcut(shortcut));

        // A key may run one thing only.
        for (const BoundKey& entry : *bound) {
            const auto [owner, added] = owners.emplace(entry.key.toCombined(), label);

            if (added) {
                shortcut.keys.push_back(entry.key);
            } else {
                add(Severity::Error, entry.where, QStringLiteral("keybindings.custom: %1 is already bound to %2; pick another key or unbind it there").arg(displayKey(entry.key), owner->second));
            }
        }

        if (shortcut.keys.empty()) {
            return;
        }

        // Whether a layout exists is known once the whole file is read (finish).
        for (const QString& id : std::as_const(command.layouts)) {
            m_shortcutLayouts.push_back(ShortcutLayout{.where = command.layoutSource, .id = id, .kind = shortcut.command.kind, .command = shortcut.command.command});
        }

        result.settings.customShortcuts.push_back(std::move(shortcut));
    }

    // A key may run one action only. Each key the file binds that another
    // action also has (from the file or by default) is an error and is
    // dropped from the file's action; an untouched action keeps its default.
    void checkKeyConflicts(const std::map<Action, std::vector<BoundKey>>& bound)
    {
        std::map<int, std::vector<Action>> owners;

        for (const ActionSpec& spec : actionSpecs()) {
            for (const QKeyCombination key : result.settings.keysFor(spec.action)) {
                owners[key.toCombined()].push_back(spec.action);
            }
        }

        for (const auto& [action, keys] : bound) {
            for (const BoundKey& entry : keys) {
                const std::vector<Action>& sharing = owners.at(entry.key.toCombined());

                if (sharing.size() < 2) {
                    continue;
                }

                QStringList others;
                QStringList fixes;

                for (const Action other : sharing) {
                    if (other != action) {
                        others.append(actionSpec(other).name);
                        fixes.append(QStringLiteral("%1 = \"\"").arg(actionSpec(other).name));
                    }
                }

                add(
                    Severity::Error,
                    entry.where,
                    QStringLiteral("keybindings.%1: %2 is also bound to %3; pick another key or unbind it there (%4)")
                        .arg(actionSpec(action).name, displayKey(entry.key), others.join(QStringLiteral(", ")), fixes.join(QStringLiteral(", ")))
                );

                std::erase(result.settings.keyBindings[action], entry.key);
            }
        }
    }

    // [layouts]: one sub-table per layout.
    void checkLayouts(const toml::node& node)
    {
        const toml::table* layouts = node.as_table();

        if (layouts == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("“layouts” must be a table: write each layout as [layouts.name]"));
            return;
        }

        for (auto&& [key, value] : *layouts) {
            const QString id = fromToml(key.str());

            if (const toml::table* layout = value.as_table()) {
                checkLayout(id, key.source(), *layout);
            } else {
                add(Severity::Error, value.source(), QStringLiteral("layouts.%1 must be a table: put its settings under [layouts.%1]").arg(id));
            }
        }
    }

    // A string value of a layout, or nullopt (with an error) for another type.
    std::optional<QString> layoutString(const QString& what, const toml::node& node)
    {
        const auto* text = node.as_string();

        if (text == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("%1 must be a string").arg(what));
            return std::nullopt;
        }

        QString value = fromToml(text->get());

        // The daemon refuses a whole layout with a longer string in it.
        if (value.size() > kMaxLayoutText) {
            add(Severity::Error, node.source(), QStringLiteral("%1 is too long (over %2 characters)").arg(what).arg(kMaxLayoutText));
            return std::nullopt;
        }

        return value;
    }

    // A layout's tab color: one of protocol::kTabColors. Anything else is
    // ignored with a warning (automatic color), like a setting's unknown
    // choice: a color a later version dropped must not break the layout.
    QString layoutColor(const QString& what, const toml::node& node)
    {
        const std::optional<QString> value = layoutString(what, node);

        if (!value || value->isEmpty() || protocol::isTabColor(*value)) {
            return value.value_or(QString());
        }

        QStringList colors;

        for (const QLatin1StringView color : protocol::kTabColors) {
            colors.append(color);
        }

        const QString guess = closestMatch(*value, colors);

        if (guess.isEmpty()) {
            add(Severity::Warning, node.source(), QStringLiteral("%1 has no “%2”, so it is ignored (it takes %3)").arg(what, *value, colors.join(QStringLiteral(", "))));
        } else {
            const QString message = QStringLiteral("%1 has no “%2”, so it is ignored. Did you mean “%3”?").arg(what, *value, guess);
            add(Severity::Warning, node.source(), message, QStringLiteral("\"%1\"").arg(guess));
        }

        return {};
    }

    // A layout's tab background, or a [tabs.backgrounds] value: one of
    // kBackgroundAnimations. Anything else is ignored with a warning (the
    // setting's background shows), like an unknown color.
    QString layoutBackground(const QString& what, const toml::node& node)
    {
        const std::optional<QString> value = layoutString(what, node);

        if (!value || value->isEmpty() || isBackgroundAnimation(*value)) {
            return value.value_or(QString());
        }

        QStringList names;

        for (const QLatin1StringView name : kBackgroundAnimations) {
            names.append(name);
        }

        const QString guess = closestMatch(*value, names);

        if (guess.isEmpty()) {
            add(Severity::Warning, node.source(), QStringLiteral("%1 has no “%2”, so it is ignored (it takes %3)").arg(what, *value, names.join(QStringLiteral(", "))));
        } else {
            const QString message = QStringLiteral("%1 has no “%2”, so it is ignored. Did you mean “%3”?").arg(what, *value, guess);
            add(Severity::Warning, node.source(), message, QStringLiteral("\"%1\"").arg(guess));
        }

        return {};
    }

    // A layout's tab icon: a [tabs.symbols] value, kept as written (the
    // Layouts window shows and saves it so). One that doesn't resolve is
    // ignored with a warning (automatic icon), like a bad color.
    QString layoutIcon(const QString& what, const toml::node& node)
    {
        const std::optional<QString> value = layoutString(what, node);

        if (!value || value->isEmpty()) {
            return {};
        }

        if (const auto symbol = parseTabSymbol(*value); !symbol) {
            symbolWarning(what, symbol.error(), node);
            return {};
        }

        return *value;
    }

    // A tab icon value that didn't resolve: the warning, with the closest
    // glyph name as the fix when there is one.
    void symbolWarning(const QString& what, const TabSymbolError& error, const toml::node& node)
    {
        const QString message = QStringLiteral("%1 %2, so it is ignored").arg(what, error.message);

        if (error.suggestion.isEmpty()) {
            add(Severity::Warning, node.source(), message);
        } else {
            add(Severity::Warning, node.source(), message + QStringLiteral(". Did you mean “%1”?").arg(error.suggestion), QStringLiteral("\"%1\"").arg(error.suggestion));
        }
    }

    // A true/false value of a layout pane; false (with an error) for another type.
    bool layoutFlag(const QString& what, const toml::node& node)
    {
        const auto* flag = node.as_boolean();

        if (flag == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("%1 must be true or false").arg(what));
            return false;
        }

        return flag->get();
    }

    // A pane's command: a string, or a list of strings typed one after the
    // other (joined with "\n", which is how the daemon takes several lines).
    std::optional<QString> layoutCommand(const QString& what, const toml::node& node)
    {
        const toml::array* list = node.as_array();

        if (list == nullptr) {
            return layoutString(what, node);
        }

        QStringList lines;

        for (const toml::node& item : *list) {
            const auto* text = item.as_string();

            if (text == nullptr) {
                add(Severity::Error, item.source(), QStringLiteral("%1 must be a string or a list of strings").arg(what));
                return std::nullopt;
            }

            lines.append(fromToml(text->get()));
        }

        QString value = lines.join(QLatin1Char('\n'));

        if (value.size() > kMaxLayoutText) {
            add(Severity::Error, node.source(), QStringLiteral("%1 is too long (over %2 characters)").arg(what).arg(kMaxLayoutText));
            return std::nullopt;
        }

        return value;
    }

    void checkLayout(const QString& id, const toml::source_region& where, const toml::table& table)
    {
        static const QStringList keys = {
            QStringLiteral("shape"),
            QStringLiteral("name"),
            QStringLiteral("color"),
            QStringLiteral("icon"),
            QStringLiteral("background"),
            QStringLiteral("cwd"),
            QStringLiteral("focus"),
            QStringLiteral("subtabs"),
            QStringLiteral("panes"),
        };

        const QString prefix = QStringLiteral("layouts.") + id;
        LayoutDefinition layout;
        layout.id = id;
        bool hasShape = false;
        bool shapeOk = false;
        const toml::node* focusNode = nullptr;
        const toml::table* panesTable = nullptr;

        for (auto&& [key, node] : table) {
            const QString name = fromToml(key.str());
            const QString what = prefix + QLatin1Char('.') + name;

            if (name == QLatin1String("shape")) {
                hasShape = true;

                if (const auto text = layoutString(what, node)) {
                    layout.shapeText = *text;
                    shapeOk = checkShape(*text, node, layout.shape);
                }
            } else if (name == QLatin1String("name")) {
                layout.name = layoutString(what, node).value_or(QString());
            } else if (name == QLatin1String("color")) {
                layout.color = layoutColor(what, node);
            } else if (name == QLatin1String("icon")) {
                layout.icon = layoutIcon(what, node);
            } else if (name == QLatin1String("background")) {
                layout.background = layoutBackground(what, node);
            } else if (name == QLatin1String("cwd")) {
                layout.cwd = layoutString(what, node).value_or(QString());
            } else if (name == QLatin1String("focus")) {
                layout.focus = layoutString(what, node).value_or(QString());
                focusNode = &node;
            } else if (name == QLatin1String("subtabs")) {
                checkLayoutSubtabs(id, what, node);
            } else if (name == QLatin1String("panes")) {
                panesTable = node.as_table();

                if (panesTable == nullptr) {
                    add(Severity::Error, node.source(), QStringLiteral("%1 must be a table: write each pane as [%1.name]").arg(what));
                }
            } else if (!misplacedSetting(prefix, name, node, key.source())) {
                unknownLayoutKey(what, name, keys, key.source());
            }
        }

        if (!hasShape) {
            add(Severity::Error, where, QStringLiteral("[%1] needs a shape, like shape = \"main | side\"").arg(prefix));
        }

        if (!shapeOk) {
            return;
        }

        // Names the shape uses, for checking focus and the panes table.
        QStringList names;

        for (const ShapeNode* pane : shapePanes(layout.shape)) {
            if (!pane->name.isEmpty()) {
                names.append(pane->name);
            }
        }

        if (focusNode != nullptr && !layout.focus.isEmpty() && !names.contains(layout.focus)) {
            add(Severity::Warning, focusNode->source(), QStringLiteral("“%1” isn't a pane of this layout's shape, so the first pane gets the focus").arg(layout.focus));
            layout.focus.clear();
        }

        if (panesTable != nullptr) {
            checkLayoutPanes(prefix + QStringLiteral(".panes"), *panesTable, names, layout.panes);
        }

        m_layoutLines.emplace_back(static_cast<int>(where.begin.line), result.settings.layouts.size());
        result.settings.layouts.push_back(std::move(layout));
    }

    // A layout's subtabs: a list of layout names (one name alone is a list
    // of one). Whether they exist is known once the whole file is read, so
    // they are only noted here (finish).
    void checkLayoutSubtabs(const QString& id, const QString& what, const toml::node& node)
    {
        const toml::array* list = node.as_array();

        if (list == nullptr && !node.is_string()) {
            add(Severity::Error, node.source(), QStringLiteral("%1 must be a list of layout names, like subtabs = [\"notes\", \"logs\"]").arg(what));
            return;
        }

        const auto note = [this, &id, &what](const toml::node& entry) {
            if (const auto name = layoutString(what, entry)) {
                m_layoutSubtabs.push_back(LayoutSubtab{.where = entry.source(), .layout = id, .subtab = *name});
            }
        };

        if (list == nullptr) {
            note(node);
            return;
        }

        for (const toml::node& entry : *list) {
            note(entry);
        }
    }

    // Parses a shape; errors point into the string, past its opening quote.
    bool checkShape(const QString& text, const toml::node& node, ShapeNode& out)
    {
        auto shape = parseShape(text);

        if (shape) {
            out = std::move(*shape);
            return true;
        }

        toml::source_region region = node.source();

        // A single-line string has one quote before the text. With triple
        // quotes or escapes the mark is a little off; the message still
        // says what's wrong.
        if (region.begin.line == region.end.line) {
            region.begin.column += static_cast<toml::source_index>(1 + shape.error().offset);
            region.end = region.begin;
            region.end.column += static_cast<toml::source_index>(shape.error().length);
        }

        add(Severity::Error, region, QStringLiteral("Shape: %1").arg(shape.error().message));
        return false;
    }

    void checkLayoutPanes(const QString& prefix, const toml::table& panes, const QStringList& names, std::map<QString, LayoutPane>& out)
    {
        static const QStringList keys = {QStringLiteral("command"), QStringLiteral("cwd"), QStringLiteral("exec"), QStringLiteral("hold")};

        for (auto&& [key, node] : panes) {
            const QString name = fromToml(key.str());
            const QString what = prefix + QLatin1Char('.') + name;
            const toml::table* table = node.as_table();

            if (table == nullptr) {
                add(Severity::Error, node.source(), QStringLiteral("%1 must be a table, like %2 = { command = \"htop\" }").arg(what, name));
                continue;
            }

            if (!names.contains(name)) {
                if (misplacedSetting(prefix, name, node, key.source())) {
                    continue;
                }

                const QString guess = closestMatch(name, names);
                const QString message = QStringLiteral("“%1” isn't a pane of this layout's shape").arg(name);
                add(Severity::Warning, key.source(), guess.isEmpty() ? message : message + QStringLiteral(". Did you mean “%1”?").arg(guess), guess);
                continue;
            }

            LayoutPane pane;
            const toml::node* execNode = nullptr;
            const toml::node* holdNode = nullptr;

            for (auto&& [field, value] : *table) {
                const QString fieldName = fromToml(field.str());
                const QString fieldWhat = what + QLatin1Char('.') + fieldName;

                if (fieldName == QLatin1String("command")) {
                    pane.command = layoutCommand(fieldWhat, value).value_or(QString());
                } else if (fieldName == QLatin1String("cwd")) {
                    pane.cwd = layoutString(fieldWhat, value).value_or(QString());
                } else if (fieldName == QLatin1String("exec")) {
                    pane.exec = layoutFlag(fieldWhat, value);
                    execNode = &value;
                } else if (fieldName == QLatin1String("hold")) {
                    pane.hold = layoutFlag(fieldWhat, value);
                    holdNode = &value;
                } else {
                    unknownLayoutKey(fieldWhat, fieldName, keys, field.source());
                }
            }

            // Nothing to run in place of the shell: it stays a plain shell.
            if (pane.exec && pane.command.trimmed().isEmpty()) {
                add(Severity::Warning, execNode->source(), QStringLiteral("%1.exec needs a command to run; the pane opens a shell").arg(what));
                pane.exec = false;
            }

            // A typed command ends back at the shell's prompt: nothing to hold.
            if (pane.hold && !pane.exec) {
                add(Severity::Warning, holdNode->source(), QStringLiteral("%1.hold only applies with exec = true").arg(what));
                pane.hold = false;
            }

            out.insert_or_assign(name, std::move(pane));
        }
    }

    void unknownLayoutKey(const QString& what, const QString& name, const QStringList& keys, const toml::source_region& where)
    {
        const QString guess = closestMatch(name, keys);

        if (!guess.isEmpty()) {
            add(Severity::Warning, where, QStringLiteral("Unknown key %1. Did you mean “%2”?").arg(what, guess), guess);
        } else {
            add(Severity::Warning, where, QStringLiteral("Unknown key %1 (keys: %2)").arg(what, keys.join(QStringLiteral(", "))));
        }
    }

    // A setting written with its full name below a [section] header
    // ("font.size = 12" under [keybindings]) belongs to that section in TOML,
    // so it reads as section.font.size and is ignored. Reports it when name
    // (an unknown key of section) is a settings table; false otherwise.
    bool misplacedSetting(const QString& section, const QString& name, const toml::node& node, const toml::source_region& where)
    {
        const toml::table* table = node.as_table();

        if (table == nullptr || table->empty() || !settingTables().contains(name)) {
            return false;
        }

        const QString setting = name + QLatin1Char('.') + fromToml(table->begin()->first.str());

        add(
            Severity::Warning,
            where,
            QStringLiteral("“%1” is below the [%2] header, so it is read as %2.%1 and ignored. Move the line above the first [section] of the file.").arg(setting, section)
        );

        return true;
    }

    void unknownTable(const QString& name, const toml::source_region& where, const QStringList& tables)
    {
        const QString guess = closestMatch(name, tables);

        if (!guess.isEmpty()) {
            add(Severity::Warning, where, QStringLiteral("Unknown table [%1]. Did you mean [%2]?").arg(name, guess), guess);
        } else {
            add(Severity::Warning, where, QStringLiteral("Unknown table [%1] (tables: %2)").arg(name, tables.join(QStringLiteral(", "))));
        }
    }

    // A key at the top level without its table ("size" for "font.size").
    void settingOutsideTable(const QString& name, const toml::source_region& where)
    {
        QStringList owners;

        for (const SettingSpec& spec : settingSpecs()) {
            if (spec.key == name) {
                owners.append(spec.name());
            }
        }

        // One setting has this key: the full name is a fix in place.
        if (!owners.isEmpty()) {
            const QString message = QStringLiteral("“%1” needs its full name: %2").arg(name, owners.join(QStringLiteral(" or ")));
            add(Severity::Warning, where, message, owners.size() == 1 ? owners.front() : QString());
            return;
        }

        QStringList keys;

        for (const SettingSpec& spec : settingSpecs()) {
            keys.append(spec.key);
        }

        // The suggestion is the setting's full name.
        const QString guess = closestMatch(name, keys);
        QStringList guesses;

        for (const SettingSpec& spec : settingSpecs()) {
            if (spec.key == guess) {
                guesses.append(spec.name());
            }
        }

        add(
            Severity::Warning,
            where,
            guesses.isEmpty() ? QStringLiteral("Unknown setting “%1”").arg(name) : QStringLiteral("Unknown setting “%1”. Did you mean %2?").arg(name, guesses.join(QStringLiteral(" or ")))
        );
    }

    void checkTable(const QString& table, const toml::table& values)
    {
        for (auto&& [key, node] : values) {
            const QString name = fromToml(key.str());

            if (table == QLatin1String("tabs") && name == QLatin1String("symbols")) {
                checkTabSymbols(node);
            } else if (table == QLatin1String("tabs") && name == QLatin1String("colors")) {
                checkTabColors(node);
            } else if (table == QLatin1String("tabs") && name == QLatin1String("backgrounds")) {
                checkTabBackgrounds(node);
            } else if (const SettingSpec* spec = findSetting(table, name)) {
                checkValue(*spec, node);
            } else if (!misplacedSetting(table, name, node, key.source())) {
                unknownKey(table, name, key.source());
            }
        }
    }

    // [tabs.symbols]: word or name = "md-rocket" | "U+F0E7" | "" | "J". A
    // value that doesn't resolve is ignored with a warning (the default
    // symbol or letter stays), like an unknown choice.
    void checkTabSymbols(const toml::node& node)
    {
        const toml::table* table = node.as_table();

        if (table == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("“tabs.symbols” must be a table: put the words under [tabs.symbols], like jabo = \"md-rocket\""));
            return;
        }

        for (auto&& [key, value] : *table) {
            const QString word = fromToml(key.str());
            const QString what = QStringLiteral("tabs.symbols.") + word;
            const auto* text = value.as_string();

            if (text == nullptr) {
                if (!misplacedSetting(QStringLiteral("tabs.symbols"), word, value, key.source())) {
                    add(Severity::Warning, value.source(), QStringLiteral("%1 must be a string, like \"md-rocket\", so it is ignored").arg(what));
                }

                continue;
            }

            if (word.trimmed().isEmpty()) {
                add(Severity::Warning, key.source(), QStringLiteral("An empty name in [tabs.symbols] matches no tab, so it is ignored"));
                continue;
            }

            const auto symbol = parseTabSymbol(fromToml(text->get()));

            if (symbol) {
                result.settings.tabSymbols[word.trimmed().toLower()] = *symbol;
            } else {
                symbolWarning(what, symbol.error(), value);
            }
        }
    }

    // [tabs.colors]: word or name = one of protocol::kTabColors. Anything
    // else is ignored with a warning (the automatic color stays).
    void checkTabColors(const toml::node& node)
    {
        const toml::table* table = node.as_table();

        if (table == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("“tabs.colors” must be a table: put the words under [tabs.colors], like jabo = \"teal\""));
            return;
        }

        for (auto&& [key, value] : *table) {
            const QString word = fromToml(key.str());
            const QString what = QStringLiteral("tabs.colors.") + word;

            if (value.as_string() == nullptr) {
                if (!misplacedSetting(QStringLiteral("tabs.colors"), word, value, key.source())) {
                    add(Severity::Warning, value.source(), QStringLiteral("%1 must be a string, like \"teal\", so it is ignored").arg(what));
                }

                continue;
            }

            if (word.trimmed().isEmpty()) {
                add(Severity::Warning, key.source(), QStringLiteral("An empty name in [tabs.colors] matches no tab, so it is ignored"));
                continue;
            }

            // Same check and message as a layout's color; empty is no color.
            if (const QString color = layoutColor(what, value); !color.isEmpty()) {
                result.settings.tabColors[word.trimmed().toLower()] = color;
            }
        }
    }

    // [tabs.backgrounds]: word or name = one of kBackgroundAnimations.
    // Anything else is ignored with a warning, like [tabs.colors].
    void checkTabBackgrounds(const toml::node& node)
    {
        const toml::table* table = node.as_table();

        if (table == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("“tabs.backgrounds” must be a table: put the words under [tabs.backgrounds], like jabo = \"ink\""));
            return;
        }

        for (auto&& [key, value] : *table) {
            const QString word = fromToml(key.str());
            const QString what = QStringLiteral("tabs.backgrounds.") + word;

            if (value.as_string() == nullptr) {
                if (!misplacedSetting(QStringLiteral("tabs.backgrounds"), word, value, key.source())) {
                    add(Severity::Warning, value.source(), QStringLiteral("%1 must be a string, like \"ink\", so it is ignored").arg(what));
                }

                continue;
            }

            if (word.trimmed().isEmpty()) {
                add(Severity::Warning, key.source(), QStringLiteral("An empty name in [tabs.backgrounds] matches no tab, so it is ignored"));
                continue;
            }

            // Same check and message as a layout's background; empty is none.
            if (const QString background = layoutBackground(what, value); !background.isEmpty()) {
                result.settings.tabBackgrounds[word.trimmed().toLower()] = background;
            }
        }
    }

    void unknownKey(const QString& table, const QString& name, const toml::source_region& where)
    {
        QStringList sameTable;
        QStringList elsewhere;

        for (const SettingSpec& spec : settingSpecs()) {
            if (spec.table == table) {
                sameTable.append(spec.key);
            } else {
                elsewhere.append(spec.key);
            }
        }

        // A typo of a key in this table can be fixed in place.
        if (const QString guess = closestMatch(name, sameTable); !guess.isEmpty()) {
            add(Severity::Warning, where, QStringLiteral("Unknown setting %2.%1. Did you mean %2.%3?").arg(name, table, guess), guess);
            return;
        }

        // Another table's setting.
        for (const SettingSpec& spec : settingSpecs()) {
            if (spec.key == name) {
                add(Severity::Warning, where, QStringLiteral("%3.%1 isn't a setting. Did you mean %2.%1?").arg(name, spec.table, table));
                return;
            }
        }

        // A typo of another table's key: name it with its table.
        if (const QString guess = closestMatch(name, elsewhere); !guess.isEmpty()) {
            const auto spec = std::ranges::find_if(settingSpecs(), [&](const SettingSpec& candidate) {
                return candidate.key == guess && candidate.table != table;
            });

            add(Severity::Warning, where, QStringLiteral("Unknown setting %2.%1. Did you mean %3?").arg(name, table, spec->name()));
            return;
        }

        add(Severity::Warning, where, QStringLiteral("Unknown setting %2.%1 (%2 settings: %3)").arg(name, table, sameTable.join(QStringLiteral(", "))));
    }

    void invalid(const SettingSpec& spec, const toml::node& node, const QString& detail = {})
    {
        QString message = QStringLiteral("%1 must be %2").arg(spec.name(), describeType(spec));

        if (!detail.isEmpty()) {
            message += QStringLiteral(" (%1)").arg(detail);
        }

        add(Severity::Error, node.source(), message);
    }

    std::optional<Rgba> color(const SettingSpec& spec, const toml::node& node)
    {
        const auto* text = node.as_string();

        if (text == nullptr) {
            invalid(spec, node);
            return std::nullopt;
        }

        const QString value = fromToml(text->get());
        const auto parsed = parseColor(value);

        if (!parsed) {
            invalid(spec, node, QStringLiteral("“%1” isn't a color").arg(value));
        }

        return parsed;
    }

    // A setting with choices takes only those (exact case). Any other value
    // is ignored with a warning, not an error: a preset or theme a later
    // version dropped must not make the whole file unusable. A near miss
    // suggests the value as a quick fix.
    bool checkChoice(const SettingSpec& spec, const toml::node& node, const QString& text)
    {
        const bool allowed = spec.choices.empty() || std::ranges::any_of(spec.choices, [&](QLatin1StringView choice) {
            return text == choice;
        });

        if (allowed) {
            return true;
        }

        QStringList choices;

        for (const QLatin1StringView choice : spec.choices) {
            choices.append(choice);
        }

        const QString guess = closestMatch(text, choices);

        if (guess.isEmpty()) {
            const QString message = QStringLiteral("%1 has no “%2”, so it is ignored (it takes %3)").arg(spec.name(), text, describeType(spec));
            add(Severity::Warning, node.source(), message);
        } else {
            const QString message = QStringLiteral("%1 has no “%2”, so it is ignored. Did you mean “%3”?").arg(spec.name(), text, guess);
            add(Severity::Warning, node.source(), message, QStringLiteral("\"%1\"").arg(guess));
        }

        return false;
    }

    template<typename T>
    bool checkInto(const SettingSpec& spec, const toml::node& node, T& out)
    {
        if constexpr (std::is_same_v<T, bool>) {
            const auto* value = node.as_boolean();

            if (value == nullptr) {
                invalid(spec, node);
                return false;
            }

            out = value->get();
        } else if constexpr (std::is_same_v<T, int>) {
            const auto* value = node.as_integer();

            if (value == nullptr || static_cast<double>(value->get()) < spec.minimum || static_cast<double>(value->get()) > spec.maximum) {
                invalid(spec, node);
                return false;
            }

            out = static_cast<int>(value->get());
        } else if constexpr (std::is_same_v<T, double>) {
            // Integers are fine for a number (size = 13).
            std::optional<double> value;

            if (const auto* integer = node.as_integer()) {
                value = static_cast<double>(integer->get());
            } else if (const auto* floating = node.as_floating_point()) {
                value = floating->get();
            }

            if (!value || !std::isfinite(*value) || *value < spec.minimum || *value > spec.maximum) {
                invalid(spec, node);
                return false;
            }

            out = *value;
        } else if constexpr (std::is_same_v<T, QString>) {
            const auto* value = node.as_string();

            if (value == nullptr) {
                invalid(spec, node);
                return false;
            }

            const QString text = fromToml(value->get());

            if (text.size() > kMaxSettingText) {
                invalid(spec, node, QStringLiteral("over %1 characters").arg(kMaxSettingText));
                return false;
            }

            if (!checkChoice(spec, node, text)) {
                return false;
            }

            out = text;
        } else if constexpr (std::is_same_v<T, QStringList>) {
            const auto* array = node.as_array();

            if (array == nullptr) {
                invalid(spec, node);
                return false;
            }

            QStringList items;

            for (const toml::node& item : *array) {
                const auto* value = item.as_string();

                if (value == nullptr) {
                    invalid(spec, item);
                    return false;
                }

                const QString text = fromToml(value->get());

                // An unknown item is left out (with its warning); the rest
                // of the list applies. So is one listed twice.
                if (checkChoice(spec, item, text) && !items.contains(text)) {
                    items.append(text);
                }
            }

            out = items;
        } else if constexpr (std::is_same_v<T, Rgba>) {
            const auto parsed = color(spec, node);

            if (!parsed) {
                return false;
            }

            out = *parsed;
        } else if constexpr (std::is_same_v<T, Buttons>) {
            if (!checkButtons(spec, node, out)) {
                return false;
            }
        } else {
            const auto* array = node.as_array();

            if (array == nullptr || array->size() != out.size()) {
                const QString count = array != nullptr ? QStringLiteral("it has %1").arg(array->size()) : QString();
                invalid(spec, node, count);
                return false;
            }

            T colors{};
            bool ok = true;

            // operator[] returns a reference: the size check above keeps i in
            // range, and get(i) would hand GCC a pointer it thinks may be null
            // (-Wnull-dereference at -O3).
            for (std::size_t i = 0; i < colors.size(); ++i) {
                const auto parsed = color(spec, (*array)[i]);
                ok = ok && parsed.has_value();
                colors.at(i) = parsed.value_or(0);
            }

            if (!ok) {
                return false;
            }

            out = colors;
        }

        return true;
    }

    // interface.buttons: a list of inline tables. A wrong type is an error; a
    // button that can't work (no icon, an unknown action, no command) is
    // ignored with a warning, like an unknown choice.
    bool checkButtons(const SettingSpec& spec, const toml::node& node, Buttons& out)
    {
        const toml::array* list = node.as_array();

        if (list == nullptr) {
            invalid(spec, node);
            return false;
        }

        if (std::cmp_greater(list->size(), kMaxButtons)) {
            invalid(spec, node, QStringLiteral("it has %1").arg(list->size()));
            return false;
        }

        Buttons buttons;
        bool ok = true;

        for (const toml::node& item : *list) {
            if (const toml::table* table = item.as_table()) {
                ok = checkButton(*table, item.source(), buttons) && ok;
            } else {
                add(Severity::Error, item.source(), QStringLiteral("A button must be a table, like { icon = \"md-rocket\", action = \"split-right\" }"));
                ok = false;
            }
        }

        if (!ok) {
            return false;
        }

        out = std::move(buttons);
        return true;
    }

    // One of a button's command keys (action, layout, run, combo, enter)
    // read into command: `commands` counts the action / layout / run / combo
    // keys seen, usable goes false (with a warning) for a value that can't
    // work, and layoutSource is where layouts are named (`layouts`: the one
    // of a layout command, those of a combo's steps). False (with an error)
    // only for a value of the wrong type. `whose`: "The button's", "The
    // middle click's".
    struct CommandCheck {
        ButtonCommand command;
        int commands = 0;
        bool usable = true;
        toml::source_region layoutSource;
        QStringList layouts;
    };

    bool checkCommandKey(const QString& whose, const QString& name, const toml::node& value, CommandCheck& check)
    {
        if (name == QLatin1String("enter")) {
            if (value.as_boolean() == nullptr) {
                add(Severity::Error, value.source(), QStringLiteral("%1 enter must be true or false").arg(whose));
                return false;
            }

            check.command.enter = value.as_boolean()->get();
            return true;
        }

        const std::optional<QString> text = layoutString(QStringLiteral("%1 %2").arg(whose, name), value);

        if (!text) {
            return false;
        }

        ++check.commands;
        check.command.command = *text;

        if (text->trimmed().isEmpty()) {
            add(Severity::Warning, value.source(), QStringLiteral("%1 %2 is empty, so it is ignored").arg(whose, name));
            check.usable = false;
        } else if (name == QLatin1String("action")) {
            check.command.kind = ButtonKind::Action;
            check.usable = checkButtonAction(*text, value) && check.usable;
        } else if (name == QLatin1String("layout")) {
            check.command.kind = ButtonKind::Layout;
            check.layoutSource = value.source();
            check.layouts = {*text};
        } else if (name == QLatin1String("combo")) {
            check.command.kind = ButtonKind::Combo;

            if (const auto steps = parseCombo(*text)) {
                check.layoutSource = value.source();
                check.layouts = comboLayouts(*steps);

                // One warning for a missing layout, however many steps name it.
                check.layouts.removeDuplicates();
            } else {
                add(Severity::Warning, value.source(), QStringLiteral("%1 combo can't run, so it is ignored: %2").arg(whose, steps.error()));
                check.usable = false;
            }
        } else {
            check.command.kind = ButtonKind::Run;
        }

        return true;
    }

    // A button's `middle = { action | layout | run | combo [, enter] }`: what a
    // middle click runs. One that can't work is ignored with a warning (the
    // button stays); false (with an error) only for a wrong type.
    bool checkButtonMiddle(const toml::node& node, CommandCheck& check)
    {
        static const QStringList keys = {
            QStringLiteral("action"),
            QStringLiteral("layout"),
            QStringLiteral("run"),
            QStringLiteral("combo"),
            QStringLiteral("enter"),
        };

        const toml::table* table = node.as_table();

        if (table == nullptr) {
            add(Severity::Error, node.source(), QStringLiteral("A button's middle must be a table, like middle = { action = \"split-left\" }"));
            return false;
        }

        for (auto&& [key, value] : *table) {
            const QString name = fromToml(key.str());

            if (!keys.contains(name)) {
                unknownLayoutKey(QStringLiteral("“%1” in a button's middle").arg(name), name, keys, key.source());
            } else if (!checkCommandKey(QStringLiteral("The middle click's"), name, value, check)) {
                return false;
            }
        }

        if (check.commands != 1) {
            add(Severity::Warning, node.source(), QStringLiteral("A button's middle needs one of action, layout, run or combo, so it is ignored"));
            check.usable = false;
        }

        return true;
    }

    // One button of interface.buttons, added to buttons when it can work.
    // False (with an error) only for a value of the wrong type.
    bool checkButton(const toml::table& table, const toml::source_region& where, Buttons& buttons)
    {
        static const QStringList keys = {
            QStringLiteral("icon"),
            QStringLiteral("action"),
            QStringLiteral("layout"),
            QStringLiteral("run"),
            QStringLiteral("combo"),
            QStringLiteral("enter"),
            QStringLiteral("middle"),
        };

        ButtonDefinition button;
        CommandCheck click;
        std::optional<CommandCheck> middle;
        bool usable = true;

        for (auto&& [key, value] : table) {
            const QString name = fromToml(key.str());

            if (!keys.contains(name)) {
                unknownLayoutKey(QStringLiteral("“%1” in a button").arg(name), name, keys, key.source());
                continue;
            }

            if (name == QLatin1String("middle")) {
                middle.emplace();

                if (!checkButtonMiddle(value, *middle)) {
                    return false;
                }

                continue;
            }

            if (name != QLatin1String("icon")) {
                if (!checkCommandKey(QStringLiteral("The button's"), name, value, click)) {
                    return false;
                }

                continue;
            }

            const std::optional<QString> text = layoutString(QStringLiteral("A button's icon"), value);

            if (!text) {
                return false;
            }

            button.icon = *text;

            // An empty icon is the same as none: reported below.
            if (const auto symbol = parseTabSymbol(*text); !symbol && !text->isEmpty()) {
                symbolWarning(QStringLiteral("The button's icon"), symbol.error(), value);
                usable = false;
            }
        }

        if (button.icon.isEmpty()) {
            add(Severity::Warning, where, QStringLiteral("A button needs an icon, like icon = \"md-rocket\", so this one is ignored"));
            usable = false;
        }

        if (click.commands != 1) {
            add(Severity::Warning, where, QStringLiteral("A button needs one of action, layout, run or combo, so this one is ignored"));
            usable = false;
        }

        if (!usable || !click.usable) {
            return true;
        }

        // Only a typed command can wait for Enter; equal commands compare equal.
        const auto settled = [](ButtonCommand command) {
            command.enter = command.enter || command.kind != ButtonKind::Run;
            return command;
        };

        const ButtonCommand command = settled(click.command);
        button.kind = command.kind;
        button.command = command.command;
        button.enter = command.enter;

        // Whether a layout exists is known once the whole file is read (finish).
        for (const QString& id : std::as_const(click.layouts)) {
            m_buttonLayouts.push_back(ButtonLayout{.where = click.layoutSource, .id = id, .middle = false, .kind = command.kind, .command = command.command});
        }

        if (middle && middle->usable) {
            button.middle = settled(middle->command);

            for (const QString& id : std::as_const(middle->layouts)) {
                m_buttonLayouts.push_back(ButtonLayout{.where = middle->layoutSource, .id = id, .middle = true, .kind = button.middle->kind, .command = button.middle->command});
            }
        }

        buttons.push_back(std::move(button));
        return true;
    }

    // A button's action: one of the [keybindings] names. False with a
    // warning (and the closest name as the fix) for anything else.
    bool checkButtonAction(const QString& name, const toml::node& node)
    {
        if (findAction(name) != nullptr) {
            return true;
        }

        QStringList names;

        for (const ActionSpec& action : actionSpecs()) {
            names.append(action.name);
        }

        const QString guess = closestMatch(name, names);

        if (guess.isEmpty()) {
            add(Severity::Warning, node.source(), QStringLiteral("There is no action “%1” (the names are those under [keybindings]), so the button is ignored").arg(name));
        } else {
            const QString message = QStringLiteral("There is no action “%1”, so the button is ignored. Did you mean “%2”?").arg(name, guess);
            add(Severity::Warning, node.source(), message, QStringLiteral("\"%1\"").arg(guess));
        }

        return false;
    }

    void checkValue(const SettingSpec& spec, const toml::node& node)
    {
        std::visit(
            [&](auto member) {
                auto value = m_baseline.*member;

                if (!checkInto(spec, node, value)) {
                    return;
                }

                result.settings.*member = value;
                result.present.push_back(&spec);

                if (value != m_baseline.*member) {
                    return;
                }

                // With a theme, a [colors] key equal to the theme's color is
                // the one that can go.
                const bool themeColor = m_themed && spec.table == QLatin1String("colors") && spec.key != QLatin1String("theme");

                if (themeColor) {
                    add(Severity::Hint, node.source(), QStringLiteral("Same as the theme's; this line can be removed"));
                } else {
                    add(Severity::Hint, node.source(), QStringLiteral("Same as the default; this line can be removed"));
                }
            },
            spec.field
        );
    }

    Lines m_lines;

    // The defaults, with the file's color theme applied (applyTheme).
    Settings m_baseline;
    bool m_themed = false;

    // Each parsed layout's line and index in result.settings.layouts.
    std::vector<std::pair<int, std::size_t>> m_layoutLines;

    // The layouts named by the buttons kept so far: where, the id, and
    // whether it is the button's middle click that opens it.
    struct ButtonLayout {
        toml::source_region where;
        QString id;
        bool middle = false;

        // The command that names it: a layout, or a combo with a layout step.
        ButtonKind kind = ButtonKind::Layout;
        QString command;
    };

    std::vector<ButtonLayout> m_buttonLayouts;

    // The layouts named by the custom shortcuts kept so far.
    struct ShortcutLayout {
        toml::source_region where;
        QString id;

        // The command that names it, as for a button.
        ButtonKind kind = ButtonKind::Layout;
        QString command;
    };

    std::vector<ShortcutLayout> m_shortcutLayouts;

    // A name in a layout's subtabs, checked in finish().
    struct LayoutSubtab {
        toml::source_region where;
        QString layout;
        QString subtab;
    };

    std::vector<LayoutSubtab> m_layoutSubtabs;
};

} // namespace

bool ParseResult::hasErrors() const
{
    return count(Severity::Error) > 0;
}

int ParseResult::count(Severity severity) const
{
    return static_cast<int>(std::ranges::count(diagnostics, severity, &Diagnostic::severity));
}

ParseResult parseSettings(const QString& text)
{
    const toml::parse_result parsed = parseToml(text);
    Checker checker(text);

    if (!parsed) {
        const toml::parse_error& error = parsed.error();
        checker.add(Severity::Error, error.source(), fromToml(error.description()));
        return std::move(checker.result);
    }

    checker.checkRoot(parsed.table());
    checker.finish();
    return std::move(checker.result);
}

QString configDirectory()
{
    QString base = qEnvironmentVariable("MATUTE_CONFIG_DIR");

    if (base.isEmpty()) {
        base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    }

    return QDir(base).filePath(QStringLiteral("matute"));
}

QString configFilePath()
{
    return QDir(configDirectory()).filePath(QStringLiteral("config.toml"));
}

std::expected<QString, QString> readConfigText(const QString& path)
{
    QFile file(path);

    if (!file.exists()) {
        return QString();
    }

    if (file.size() > kMaxFileSize) {
        return std::unexpected(QStringLiteral("%1 is too large (over 1 MiB)").arg(path));
    }

    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(QStringLiteral("can't read %1: %2").arg(path, file.errorString()));
    }

    // TOML is UTF-8. Bytes that aren't would read as U+FFFD, parse, and be
    // written back as that by the next edit from the GUI, changing the file
    // where the user can't see it: an error instead, which the store
    // reports and won't save over.
    QStringDecoder decoder(QStringDecoder::Utf8);
    QString text = decoder(file.read(kMaxFileSize));

    if (decoder.hasError()) {
        return std::unexpected(QStringLiteral("%1 isn't valid UTF-8 text").arg(path));
    }

    return text;
}

std::expected<void, QString> writeConfigText(const QString& path, const QString& text)
{
    const QFileInfo info(path);

    if (!QDir().mkpath(info.absolutePath())) {
        return std::unexpected(QStringLiteral("can't create %1").arg(info.absolutePath()));
    }

    // A symlinked config (dotfiles repos) is written through the link, to the
    // final file of a chain of links (symLinkTarget() only follows one, so
    // the save would replace an intermediate link). A broken link creates
    // its immediate target.
    QString target = path;

    if (info.isSymLink()) {
        const QString canonical = info.canonicalFilePath();
        target = canonical.isEmpty() ? info.symLinkTarget() : canonical;
    }

    QSaveFile file(target);

    if (!file.open(QIODevice::WriteOnly)) {
        return std::unexpected(QStringLiteral("can't write %1: %2").arg(target, file.errorString()));
    }

    file.write(text.toUtf8());

    if (!file.commit()) {
        return std::unexpected(QStringLiteral("can't write %1: %2").arg(target, file.errorString()));
    }

    return {};
}

QString newFileTemplate()
{
    return QStringLiteral(
        "# Matute settings (TOML).\n"
        "#\n"
        "# Only the settings you change go here; everything else keeps its\n"
        "# default. Every setting is listed, with its default, in the Reference\n"
        "# tab of the settings window (or `matutectl config default`).\n"
        "#\n"
        "# Example:\n"
        "#\n"
        "# font.size = 12.0\n"
    );
}

namespace {

// A "[table]" or "[[table]]" header line (1-based).
bool isHeaderLine(const Lines& lines, int line)
{
    return line >= 1 && line <= lines.count() && lines.text(line).trimmed().startsWith(QLatin1Char('['));
}

// The header lines of node's tables that have one (not inline tables, nor
// tables made of dotted keys), node's own included.
void collectHeaderLines(const toml::node& node, const Lines& lines, std::vector<int>& out)
{
    if (const toml::table* table = node.as_table()) {
        if (table->is_inline()) {
            return;
        }

        if (const int line = static_cast<int>(table->source().begin.line); isHeaderLine(lines, line)) {
            out.push_back(line);
        }

        for (auto&& [key, child] : *table) {
            collectHeaderLines(child, lines, out);
        }
    } else if (const toml::array* array = node.as_array()) {
        for (const toml::node& item : *array) {
            collectHeaderLines(item, lines, out);
        }
    }
}

// The last line of the values written above firstHeader (the top-level dotted
// keys, which TOML only allows there), or 0 when there are none. Taken from
// the parsed nodes rather than the text, so a line inside a multi-line string
// is never mistaken for the end of a value.
int lastTopLevelLine(const toml::node& node, int firstHeader)
{
    const toml::table* table = node.as_table();

    if (table == nullptr || table->is_inline()) {
        const toml::source_region& where = node.source();
        return std::cmp_less(where.begin.line, firstHeader) ? static_cast<int>(where.end.line) : 0;
    }

    int last = 0;

    for (auto&& [key, child] : *table) {
        last = std::max(last, lastTopLevelLine(child, firstHeader));
    }

    return last;
}

// Adds line (a dotted `table.key = value`) at the top level of the file:
// after the values already there, else above the first [section] and the
// comment right above it (below a header the line would belong to that
// section), else at the end.
Insertion insertTopLevelLine(const QString& text, const Lines& lines, const toml::table& root, const QString& line)
{
    std::vector<int> headers;
    collectHeaderLines(root, lines, headers);
    const int firstHeader = headers.empty() ? lines.count() + 1 : std::ranges::min(headers);
    const int lastValue = std::min(lastTopLevelLine(root, firstHeader), lines.count());
    const qsizetype valueOffset = line.indexOf(QStringLiteral(" = ")) + 3;
    QString out = text;

    if (lastValue > 0) {
        const qsizetype insertAt = lines.lineEnd(lastValue);
        QString inserted = line + QLatin1Char('\n');

        // The last line of a file may lack its newline.
        if (insertAt == out.size() && !out.endsWith(QLatin1Char('\n'))) {
            inserted.prepend(QLatin1Char('\n'));
        }

        out.insert(insertAt, inserted);
        return Insertion{.text = out, .position = insertAt + (inserted.startsWith(QLatin1Char('\n')) ? 1 : 0) + valueOffset, .inserted = true};
    }

    if (!headers.empty()) {
        int start = firstHeader;

        while (start > 1 && lines.text(start - 1).trimmed().startsWith(QLatin1Char('#'))) {
            --start;
        }

        const qsizetype insertAt = lines.offset(start, 1);
        out.insert(insertAt, line + QStringLiteral("\n\n"));
        return Insertion{.text = out, .position = insertAt + valueOffset, .inserted = true};
    }

    if (!out.isEmpty() && !out.endsWith(QLatin1Char('\n'))) {
        out += QLatin1Char('\n');
    }

    // Only comments so far: a blank line keeps them apart from the setting.
    if (!out.isEmpty() && !out.endsWith(QStringLiteral("\n\n"))) {
        out += QLatin1Char('\n');
    }

    const qsizetype position = out.size() + valueOffset;
    out += line + QLatin1Char('\n');
    return Insertion{.text = out, .position = position, .inserted = true};
}

// insertSetting for any table and setting key, with the whole `key = value`
// line. A table the file doesn't have yet is started as a [table] section at
// the end when section is set, else the line is added with a dotted key
// (`table.key = value`) at the top level. A table the file already has keeps
// its style: a new line under its header, or a dotted key beside its others.
std::expected<Insertion, QString> insertAssignment(const QString& text, const QString& tableKey, const QString& settingKey, const QString& assignment, bool section)
{
    const toml::parse_result parsed = parseToml(text);

    if (!parsed) {
        return std::unexpected(QStringLiteral("Fix the syntax error first, then copy the setting again."));
    }

    const Lines lines(text);
    const toml::table& root = parsed.table();
    const std::string tableName = tableKey.toStdString();
    const toml::node* tableNode = root.get(tableName);

    if (tableNode == nullptr && !section) {
        return insertTopLevelLine(text, lines, root, tableKey + QLatin1Char('.') + assignment);
    }

    // No such section yet: add it at the end.
    if (tableNode == nullptr) {
        QString out = text;

        if (!out.isEmpty() && !out.endsWith(QLatin1Char('\n'))) {
            out += QLatin1Char('\n');
        }

        if (!out.isEmpty() && !out.endsWith(QStringLiteral("\n\n"))) {
            out += QLatin1Char('\n');
        }

        out += QLatin1Char('[') + tableKey + QStringLiteral("]\n");
        const qsizetype position = out.size() + settingKey.size() + 3;
        out += assignment + QLatin1Char('\n');
        return Insertion{.text = out, .position = position, .inserted = true};
    }

    const toml::table* table = tableNode->as_table();

    if (table == nullptr) {
        return std::unexpected(QStringLiteral("“%1” isn't a table; fix that first.").arg(tableKey));
    }

    const toml::source_region tableSource = table->source();

    // Already set: point at the value instead of adding a duplicate.
    if (const toml::node* existing = table->get(settingKey.toStdString())) {
        const int line = static_cast<int>(existing->source().begin.line);
        const int column = lines.column(line, static_cast<int>(existing->source().begin.column));
        return Insertion{.text = text, .position = lines.offset(line, column), .inserted = false};
    }

    if (table->is_inline()) {
        return std::unexpected(QStringLiteral("[%1] is an inline table here; add %2 to it by hand.").arg(tableKey, settingKey));
    }

    // The new line goes after the table's last value (or its header). A table
    // made only of dotted keys at the top level ("font.size = 12") has no
    // header, so the new line uses a dotted key too. Sub-tables ([font.x])
    // come after the table's own values, so they don't count.
    const int headerLine = static_cast<int>(tableSource.begin.line);
    const bool hasHeader = headerLine >= 1 && headerLine <= lines.count() && lines.text(headerLine).trimmed().startsWith(QLatin1Char('['));
    const QString ownHeader = QLatin1Char('[') + tableKey + QLatin1Char(']');
    int lastLine = std::max(headerLine, 1);

    for (auto&& [key, node] : *table) {
        const toml::table* sub = node.as_table();

        if (sub == nullptr || sub->is_inline()) {
            lastLine = std::max(lastLine, static_cast<int>(node.source().end.line));
        }
    }

    // Only sub-table headers ([font.x], no [font]): a [font] header at the end
    // (TOML allows it after its sub-tables).
    if (hasHeader && !QString(lines.text(headerLine)).remove(QLatin1Char(' ')).remove(QLatin1Char('\t')).startsWith(ownHeader)) {
        QString out = text;

        if (!out.isEmpty() && !out.endsWith(QLatin1Char('\n'))) {
            out += QLatin1Char('\n');
        }

        out += QLatin1Char('\n') + ownHeader + QLatin1Char('\n');
        const qsizetype position = out.size() + settingKey.size() + 3;
        out += assignment + QLatin1Char('\n');
        return Insertion{.text = out, .position = position, .inserted = true};
    }

    const QString line = hasHeader ? assignment : tableKey + QLatin1Char('.') + assignment;
    const qsizetype insertAt = lines.lineEnd(lastLine);
    QString out = text;
    QString inserted = line + QLatin1Char('\n');

    // The last line of a file may lack its newline.
    if (insertAt > 0 && insertAt == out.size() && !out.endsWith(QLatin1Char('\n'))) {
        inserted.prepend(QLatin1Char('\n'));
    }

    out.insert(insertAt, inserted);
    const qsizetype keyEnd = line.indexOf(QStringLiteral(" = ")) + 3;
    const qsizetype position = insertAt + (inserted.startsWith(QLatin1Char('\n')) ? 1 : 0) + keyEnd;
    return Insertion{.text = out, .position = position, .inserted = true};
}

} // namespace

std::expected<Insertion, QString> insertSetting(const QString& text, const SettingSpec& spec, const Settings& settings)
{
    return insertAssignment(text, spec.table, spec.key, spec.key + QStringLiteral(" = ") + formatValue(spec, settings), false);
}

std::expected<Insertion, QString> insertKeyBinding(const QString& text, Action action)
{
    const ActionSpec& spec = actionSpec(action);
    return insertAssignment(text, QStringLiteral("keybindings"), spec.name, formatKeyBinding(action, defaultKeys(action)), true);
}

namespace {

// Whether the value starting at offset `valueBegin` on `line` is the value
// of a `key = value` written there. A list written as [[table.key]]
// sections is not: toml++ gives it the span from its first header to its
// last, which has neither its key in front nor its last section's lines
// inside, so replacing or removing that span would leave those lines behind.
bool followsItsKey(const QString& text, const Lines& lines, int line, qsizetype valueBegin)
{
    const qsizetype lineBegin = lines.offset(line, 1);
    return QStringView(text).mid(lineBegin, valueBegin - lineBegin).contains(QLatin1Char('='));
}

// What setSetting and unsetSetting say about a value that fails followsItsKey.
QString sectionsMessage(const SettingSpec& spec)
{
    return QStringLiteral("%1.%2 is written as [[%1.%2]] sections, so it can't be changed here. Edit it in Settings.").arg(spec.table, spec.key);
}

} // namespace

std::expected<QString, QString> setSetting(const QString& text, const SettingSpec& spec, const Settings& settings)
{
    const toml::parse_result parsed = parseToml(text);

    if (!parsed) {
        return std::unexpected(QStringLiteral("Fix the syntax error in the settings file first."));
    }

    const toml::table* table = parsed.table().get_as<toml::table>(spec.table.toString().toStdString());
    const toml::node* existing = table != nullptr ? table->get(spec.key.toString().toStdString()) : nullptr;

    if (existing == nullptr) {
        auto insertion = insertSetting(text, spec, settings);

        if (!insertion) {
            return std::unexpected(insertion.error());
        }

        return std::move(insertion->text);
    }

    // The value's span (toml++ ends are one past the last character).
    const Lines lines(text);
    const toml::source_region& where = existing->source();
    const int firstLine = static_cast<int>(where.begin.line);
    const qsizetype begin = lines.offset(where.begin);
    const qsizetype end = lines.offset(where.end);

    if (!followsItsKey(text, lines, firstLine, begin)) {
        return std::unexpected(sectionsMessage(spec));
    }

    QString out = text;
    out.replace(begin, end - begin, formatValue(spec, settings));
    return out;
}

std::expected<QString, QString> unsetSetting(const QString& text, const SettingSpec& spec)
{
    const toml::parse_result parsed = parseToml(text);

    if (!parsed) {
        return std::unexpected(QStringLiteral("Fix the syntax error in the settings file first."));
    }

    const toml::table* table = parsed.table().get_as<toml::table>(spec.table.toString().toStdString());
    const toml::node* existing = table != nullptr ? table->get(spec.key.toString().toStdString()) : nullptr;

    if (existing == nullptr) {
        return text;
    }

    // The value's span (toml++ ends are one past the last character). TOML
    // starts a value on its key's line, so the assignment is these lines.
    const Lines lines(text);
    const toml::source_region& where = existing->source();
    const int firstLine = static_cast<int>(where.begin.line);
    const int lastLine = static_cast<int>(where.end.line);
    const qsizetype valueBegin = lines.offset(where.begin);
    const qsizetype valueEnd = lines.offset(where.end);
    const qsizetype begin = lines.offset(firstLine, 1);
    qsizetype end = lines.lineEnd(lastLine);

    if (!followsItsKey(text, lines, firstLine, valueBegin)) {
        return std::unexpected(sectionsMessage(spec));
    }

    // Only a value with its lines to itself can go: nothing but its key
    // before it, nothing but a comment after it. Inside an inline table
    // there is a brace before and a comma or brace after.
    const QStringView before = QStringView(text).mid(begin, valueBegin - begin);
    const QStringView after = QStringView(text).mid(valueEnd, end - valueEnd).trimmed();

    if (before.contains(QLatin1Char('{')) || (!after.isEmpty() && !after.startsWith(QLatin1Char('#')))) {
        return std::unexpected(
            QStringLiteral("%1.%2 is written inside an inline table, so it can't be removed here. Edit it in Settings.")
                .arg(spec.table, spec.key)
        );
    }

    // Blank lines on both sides would be left as two in a row: the one
    // below goes too.
    const bool blankAbove = firstLine == 1 || lines.text(firstLine - 1).trimmed().isEmpty();
    const bool blankBelow = lastLine < lines.count() && lines.text(lastLine + 1).trimmed().isEmpty();

    if (blankAbove && blankBelow) {
        end = lines.lineEnd(lastLine + 1);
    }

    const bool atEnd = end == text.size();
    QString out = text;
    out.remove(begin, end - begin);

    // Removed from the end of the file, the blank line that was above it
    // would be left trailing.
    while (atEnd && out.endsWith(QStringLiteral("\n\n"))) {
        out.chop(1);
    }

    return out;
}

namespace {

void dropTrailingBlankLines(QStringList& lines)
{
    while (!lines.isEmpty() && lines.back().trimmed().isEmpty()) {
        lines.removeLast();
    }
}

// Adds a block of lines, one blank line apart from what is above it.
void appendBlock(QStringList& out, const QStringList& block)
{
    if (!out.isEmpty() && !out.back().trimmed().isEmpty()) {
        out.append(QString());
    }

    out.append(block);
}

const LayoutDefinition* findLayoutById(const std::vector<LayoutDefinition>& layouts, const QString& id)
{
    const auto found = std::ranges::find(layouts, id, &LayoutDefinition::id);
    return found != layouts.end() ? &*found : nullptr;
}

} // namespace

std::expected<QString, QString> setKeyBindings(const QString& text, const std::map<Action, std::vector<QKeyCombination>>& keys, const std::vector<CustomShortcut>& custom)
{
    const ParseResult before = parseSettings(text);

    if (before.hasErrors()) {
        return std::unexpected(QStringLiteral("Fix the errors in the settings file first."));
    }

    // What the file should read as: only keys that differ from the defaults,
    // and shortcuts as the parser keeps them (only a typed command waits).
    std::map<Action, std::vector<QKeyCombination>> wanted;

    for (const auto& [action, list] : keys) {
        if (list != defaultKeys(action)) {
            wanted.emplace(action, list);
        }
    }

    std::vector<CustomShortcut> shortcuts = custom;

    for (CustomShortcut& shortcut : shortcuts) {
        shortcut.command.enter = shortcut.command.enter || shortcut.command.kind != ButtonKind::Run;
    }

    const toml::parse_result parsed = parseToml(text);

    // parseSettings found no errors, so it parses; checked all the same.
    if (!parsed) {
        return std::unexpected(QStringLiteral("Fix the errors in the settings file first."));
    }

    const Lines lines(text);
    const toml::node* node = parsed.table().get("keybindings");
    const toml::table* table = node != nullptr ? node->as_table() : nullptr;

    // Replacements of [begin, end) spans; an empty text removes the span.
    struct Edit {
        qsizetype begin = 0;
        qsizetype end = 0;
        QString text;
    };

    std::vector<Edit> edits;
    std::vector<Action> present;
    bool customPresent = false;
    int lastLine = 0;

    if (table != nullptr) {
        const int header = static_cast<int>(table->source().begin.line);

        // Its own header: a file with only [keybindings.x] sections has the
        // table start there, and lines added below would belong to that one.
        const bool ownHeader = isHeaderLine(lines, header) && QString(lines.text(header)).remove(QLatin1Char(' ')).remove(QLatin1Char('\t')).startsWith(QStringLiteral("[keybindings]"));

        if (table->is_inline() || !ownHeader) {
            return std::unexpected(QStringLiteral("[keybindings] isn't written as a section here (an inline table or dotted keys), so it can't be rewritten. Edit it in Settings."));
        }

        lastLine = header;

        for (auto&& [key, value] : *table) {
            const toml::table* sub = value.as_table();

            // A [keybindings.x] section further down isn't among the lines here.
            if (sub != nullptr && !sub->is_inline()) {
                continue;
            }

            const QString name = fromToml(key.str());
            const toml::source_region& where = value.source();
            const int first = static_cast<int>(key.source().begin.line);
            const int last = static_cast<int>(where.end.line);
            lastLine = std::max(lastLine, last);

            // The value as it should be written; nullopt: as the default
            // (the line goes).
            std::optional<QString> replacement;
            QString fallback;

            if (name == QLatin1String("custom")) {
                customPresent = true;

                if (before.settings.customShortcuts == shortcuts) {
                    continue;
                }

                if (!shortcuts.empty()) {
                    replacement = formatCustomShortcuts(shortcuts);
                }

                fallback = QStringLiteral("[]");
            } else if (const ActionSpec* spec = findAction(name)) {
                present.push_back(spec->action);
                const auto found = wanted.find(spec->action);
                const std::vector<QKeyCombination> target = found != wanted.end() ? found->second : defaultKeys(spec->action);

                if (before.settings.keysFor(spec->action) == target) {
                    continue;
                }

                if (found != wanted.end()) {
                    replacement = formatKeysValue(target);
                }

                fallback = formatKeysValue(target);
            } else {
                // Not an action (a warning already): left as written.
                continue;
            }

            const qsizetype valueBegin = lines.offset(where.begin);
            const qsizetype valueEnd = lines.offset(where.end);

            if (replacement) {
                edits.push_back(Edit{.begin = valueBegin, .end = valueEnd, .text = *replacement});
                continue;
            }

            // The line goes only when it holds nothing else: the key at its
            // start and at most a comment after the value. Otherwise the
            // value is written out as the default instead.
            const qsizetype lineBegin = lines.offset(first, 1);
            const qsizetype lineEnd = lines.lineEnd(last);
            const QStringView lead = QStringView(text).mid(lineBegin, lines.offset(key.source().begin) - lineBegin).trimmed();
            const QStringView tail = QStringView(text).mid(valueEnd, lineEnd - valueEnd).trimmed();

            if (lead.isEmpty() && (tail.isEmpty() || tail.startsWith(QLatin1Char('#')))) {
                edits.push_back(Edit{.begin = lineBegin, .end = lineEnd, .text = {}});
            } else {
                edits.push_back(Edit{.begin = valueBegin, .end = valueEnd, .text = fallback});
            }
        }
    }

    // The lines the section doesn't have yet, in reference order.
    QStringList added;

    for (const auto& [action, list] : wanted) {
        if (std::ranges::find(present, action) == present.end()) {
            added.append(formatKeyBinding(action, list));
        }
    }

    if (!customPresent && !shortcuts.empty()) {
        added.append(QStringLiteral("custom = ") + formatCustomShortcuts(shortcuts));
    }

    QString out = text;

    // Added after the section's last value (the highest offset of all the
    // edits, so it goes first), or as a new section at the end.
    if (!added.isEmpty()) {
        QString block = added.join(QLatin1Char('\n')) + QLatin1Char('\n');
        qsizetype at = out.size();

        if (table != nullptr) {
            at = lines.lineEnd(lastLine);
        } else {
            block.prepend(QStringLiteral("[keybindings]\n"));

            if (!out.isEmpty() && !out.endsWith(QStringLiteral("\n\n"))) {
                block.prepend(QLatin1Char('\n'));
            }
        }

        // The last line of a file may lack its newline.
        if (at == out.size() && !out.isEmpty() && !out.endsWith(QLatin1Char('\n'))) {
            block.prepend(QLatin1Char('\n'));
        }

        out.insert(at, block);
    }

    std::ranges::sort(edits, std::greater{}, &Edit::begin);

    for (const Edit& edit : edits) {
        out.replace(edit.begin, edit.end - edit.begin, edit.text);
    }

    // The safety net: the new text must read as exactly these bindings and
    // the same settings as before, or the file is left alone.
    const ParseResult after = parseSettings(out);
    Settings expected = before.settings;
    expected.keyBindings = wanted;
    expected.customShortcuts = shortcuts;

    if (after.hasErrors() || after.settings != expected) {
        return std::unexpected(QStringLiteral("The settings file is laid out in a way the key bindings can't be rewritten in safely. Edit them in Settings."));
    }

    return out;
}

std::expected<QString, QString> setLayouts(const QString& text, const std::vector<LayoutDefinition>& layouts)
{
    const ParseResult before = parseSettings(text);

    if (before.hasErrors()) {
        return std::unexpected(QStringLiteral("Fix the errors in the settings file first."));
    }

    // What to write: each layout as its shape text reads.
    std::vector<LayoutDefinition> wanted;

    for (const LayoutDefinition& layout : layouts) {
        if (layout.id.isEmpty()) {
            return std::unexpected(QStringLiteral("A layout needs a name."));
        }

        if (findLayoutById(wanted, layout.id) != nullptr) {
            return std::unexpected(QStringLiteral("Two layouts are named “%1”.").arg(layout.id));
        }

        auto shape = parseShape(layout.shapeText);

        if (!shape) {
            return std::unexpected(QStringLiteral("%1: %2").arg(layout.id, shape.error().message));
        }

        LayoutDefinition clean = layout;
        clean.shape = std::move(*shape);
        wanted.push_back(normalizedLayout(std::move(clean)));
    }

    const toml::parse_result parsed = parseToml(text);

    // parseSettings found no errors, so it parses; checked all the same.
    if (!parsed) {
        return std::unexpected(QStringLiteral("Fix the errors in the settings file first."));
    }

    const Lines lines(text);
    const toml::table& root = parsed.table();

    // The file is cut into sections: each table header, with the comment
    // lines right above it, up to the next one. A layout owns the sections
    // of its own tables ([layouts.dev], [layouts.dev.panes], ...).
    std::vector<int> headers;
    collectHeaderLines(root, lines, headers);
    std::ranges::sort(headers);
    const auto repeated = std::ranges::unique(headers);
    headers.erase(repeated.begin(), repeated.end());
    std::map<int, QString> owners;

    if (const toml::table* table = root.get_as<toml::table>("layouts")) {
        for (auto&& [key, node] : *table) {
            const QString id = fromToml(key.str());
            const toml::table* layout = node.as_table();

            if (layout == nullptr || layout->is_inline() || !isHeaderLine(lines, static_cast<int>(layout->source().begin.line))) {
                return std::unexpected(
                    QStringLiteral("The layout “%1” isn't written as a [layouts.%1] section (an inline table or dotted keys), "
                                   "so it can't be rewritten here. Edit the layouts in Settings.")
                        .arg(id)
                );
            }

            std::vector<int> own;
            collectHeaderLines(*layout, lines, own);

            for (const int line : own) {
                owners.insert_or_assign(line, id);
            }
        }
    }

    // Each line's layout (empty: not part of one), and each layout's lines.
    std::vector<QString> lineOwner(static_cast<std::size_t>(lines.count()) + 1);
    std::map<QString, QStringList> written;
    std::map<QString, int> lastLine;
    int firstOwned = 0;

    for (std::size_t i = 0; i < headers.size(); ++i) {
        const auto owner = owners.find(headers.at(i));

        if (owner == owners.end()) {
            continue;
        }

        // Where a section starts: its header, or the comments attached to it.
        const auto sectionStart = [&](std::size_t index) {
            int start = headers.at(index);
            const int previous = index > 0 ? headers.at(index - 1) : 0;

            while (start - 1 > previous && lines.text(start - 1).trimmed().startsWith(QLatin1Char('#'))) {
                --start;
            }

            return start;
        };

        const auto isBlank = [&lines](int line) {
            return lines.text(line).trimmed().isEmpty();
        };

        const auto isComment = [&lines](int line) {
            return lines.text(line).trimmed().startsWith(QLatin1Char('#'));
        };

        // The layout owns the section up to its last value and the comments
        // right under it. Blank lines and loose comments after that (often
        // settings commented out at the end of the file) aren't its own:
        // they stay where they are.
        const int start = sectionStart(i);
        const int limit = i + 1 < headers.size() ? sectionStart(i + 1) : lines.count() + 1;
        int end = limit;

        while (end - 1 > headers.at(i) && (isBlank(end - 1) || isComment(end - 1))) {
            --end;
        }

        while (end < limit && isComment(end)) {
            ++end;
        }

        const QString& id = owner->second;
        QStringList& block = written[id];

        // Sections of one layout that aren't next to each other end up together.
        if (lastLine.contains(id) && lastLine.at(id) + 1 != start) {
            dropTrailingBlankLines(block);
            block.append(QString());
        }

        for (int line = start; line < end; ++line) {
            lineOwner.at(static_cast<std::size_t>(line)) = id;
            block.append(lines.text(line));
        }

        lastLine.insert_or_assign(id, end - 1);
        firstOwned = firstOwned == 0 ? start : std::min(firstOwned, start);
    }

    // The new layouts as blocks of lines: the file's own text where nothing
    // changed, fresh TOML otherwise.
    QStringList blocks;

    for (const LayoutDefinition& layout : wanted) {
        const LayoutDefinition* existing = findLayoutById(before.settings.layouts, layout.id);
        QStringList block;

        if (existing != nullptr && written.contains(layout.id) && normalizedLayout(*existing) == layout) {
            block = written.at(layout.id);
            dropTrailingBlankLines(block);
        } else {
            block = formatLayout(layout).split(QLatin1Char('\n'));
        }

        appendBlock(blocks, block);
    }

    // Everything else stays where it is; the layouts go where the first one was.
    QStringList out;
    bool placed = false;
    bool justPlaced = false;
    bool afterLayout = false;

    for (int line = 1; line <= lines.count(); ++line) {
        if (line == firstOwned) {
            appendBlock(out, blocks);
            placed = true;
            justPlaced = !blocks.isEmpty();
        }

        if (!lineOwner.at(static_cast<std::size_t>(line)).isEmpty()) {
            afterLayout = true;
            continue;
        }

        const bool blank = lines.text(line).trimmed().isEmpty();

        // The blank lines that were around a layout's sections don't pile up
        // where it used to be.
        if (blank && afterLayout && (out.isEmpty() || out.back().trimmed().isEmpty())) {
            continue;
        }

        // Right after the layouts: one blank line before what follows.
        if (justPlaced && !blank) {
            out.append(QString());
        }

        justPlaced = false;
        afterLayout = afterLayout && blank;
        out.append(lines.text(line));
    }

    if (!placed) {
        dropTrailingBlankLines(out);
        appendBlock(out, blocks);
    }

    dropTrailingBlankLines(out);
    QString result = out.join(QLatin1Char('\n'));

    if (!result.isEmpty()) {
        result += QLatin1Char('\n');
    }

    // The safety net: the new text must read as exactly these layouts and
    // the same settings as before. Anything else means the file is laid out
    // in a way this didn't foresee, and it is left alone.
    ParseResult after = parseSettings(result);
    Settings expected = before.settings;
    expected.layouts.clear();
    bool same = !after.hasErrors() && after.settings.layouts.size() == wanted.size();

    for (std::size_t i = 0; same && i < wanted.size(); ++i) {
        same = normalizedLayout(after.settings.layouts.at(i)) == wanted.at(i);
    }

    after.settings.layouts.clear();

    if (!same || after.settings != expected) {
        return std::unexpected(QStringLiteral("The settings file is laid out in a way the layouts can't be rewritten in safely. Edit them in Settings."));
    }

    return result;
}

} // namespace matute::config
