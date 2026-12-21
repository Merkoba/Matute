// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/tab_badge.h"

#include "client/theme.h"
#include "config/settings.h"
#include "config/tab_symbols.h"

#include <QDir>
#include <QRawFont>

#include <algorithm>
#include <cstdint>
#include <optional>

namespace matute::client {

namespace {

// What a symbol lookup found: a glyph, or a letter from [tabs.symbols].
struct Found {
    QString text;
    bool symbol = true;
};

// True if the bundled symbols font draws this code point. The generated
// name table and the font come from the same file, but the font is what
// paints: a glyph it lacks would be an empty box.
bool drawable(char32_t codePoint)
{
    static const QRawFont font = QRawFont::fromFont(theme::symbolFont(14));
    return font.isValid() && font.supportsCharacter(static_cast<uint>(codePoint));
}

std::optional<Found> glyph(char32_t codePoint)
{
    if (!drawable(codePoint)) {
        return std::nullopt;
    }

    return Found{.text = QString::fromUcs4(&codePoint, 1), .symbol = true};
}

std::optional<Found> namedGlyph(QStringView name)
{
    const auto codePoint = config::nerdFontGlyph(name);
    return codePoint ? glyph(*codePoint) : std::nullopt;
}

// A [tabs.symbols] value (already checked by the config parser: one
// character): a letter or digit shows as the letter.
std::optional<Found> userSymbol(const QString& value)
{
    const QList<uint> codePoints = value.toUcs4();

    if (codePoints.size() != 1) {
        return std::nullopt;
    }

    const auto codePoint = static_cast<char32_t>(codePoints.front());

    if (QChar::isLetterOrNumber(codePoint)) {
        return Found{.text = value.toUpper(), .symbol = false};
    }

    return glyph(codePoint);
}

// The symbol for a name or directory: [tabs.symbols] by the whole text, then
// by its words; home and root; then the built-in words.
std::optional<Found> symbolFor(const QString& text, const std::map<QString, QString>& symbols)
{
    if (const auto whole = symbols.find(text.trimmed().toLower()); whole != symbols.end()) {
        if (const auto found = userSymbol(whole->second)) {
            return found;
        }
    }

    if (text == QLatin1String("~")) {
        return namedGlyph(u"fa-house");
    }

    if (text == QLatin1String("/")) {
        return namedGlyph(u"fa-hdd_o");
    }

    const QStringList words = config::tabSymbolWords(text);

    for (const QString& word : words) {
        if (const auto mine = symbols.find(word); mine != symbols.end()) {
            if (const auto found = userSymbol(mine->second)) {
                return found;
            }
        }
    }

    for (const QString& word : words) {
        if (const auto codePoint = config::builtinTabSymbol(word)) {
            if (const auto found = glyph(*codePoint)) {
                return found;
            }
        }
    }

    return std::nullopt;
}

// The value a [tabs.colors]- or [tabs.backgrounds]-style table gives a name
// or directory: by the whole text, then by its words. The config parser
// kept only known values.
std::optional<QString> valueFor(const QString& text, const std::map<QString, QString>& values)
{
    if (values.empty()) {
        return std::nullopt;
    }

    if (const auto whole = values.find(text.trimmed().toLower()); whole != values.end()) {
        return whole->second;
    }

    for (const QString& word : config::tabSymbolWords(text)) {
        if (const auto mine = values.find(word); mine != values.end()) {
            return mine->second;
        }
    }

    return std::nullopt;
}

} // namespace

QString tabBadgeKey(const protocol::TabLayout& tab, const QString& cwd)
{
    if (tab.customName || cwd.isEmpty()) {
        return tab.name.trimmed();
    }

    const QString path = QDir::cleanPath(cwd);

    if (path == QDir::cleanPath(QDir::homePath())) {
        return QStringLiteral("~");
    }

    if (path == QLatin1String("/")) {
        return QStringLiteral("/");
    }

    return path.section(QLatin1Char('/'), -1);
}

std::optional<TabBadge> iconBadge(const QString& text)
{
    const auto found = userSymbol(text);

    if (!found) {
        return std::nullopt;
    }

    return TabBadge{.text = found->text, .symbol = found->symbol, .color = {}};
}

QString tabBackground(const protocol::TabLayout& tab, const QString& cwd, const std::map<QString, QString>& backgrounds)
{
    if (config::isBackgroundAnimation(tab.background)) {
        return tab.background;
    }

    return valueFor(tabBadgeKey(tab, cwd), backgrounds).value_or(QString());
}

QString automaticTabColor(const QString& key)
{
    // FNV-1a over the UTF-16 code units: qHash is seeded per process, and
    // the color must not change between runs.
    std::uint32_t hash = 2166136261U;

    for (const QChar character : key.toLower()) {
        hash ^= character.unicode();
        hash *= 16777619U;
    }

    return protocol::kTabColors.at(hash % protocol::kTabColors.size());
}

TabBadge tabBadge(
    const protocol::TabLayout& tab,
    const QString& cwd,
    const QString& program,
    const std::map<QString, QString>& symbols,
    const std::map<QString, QString>& colors
)
{
    const QString key = tabBadgeKey(tab, cwd);
    TabBadge badge;
    badge.color = protocol::isTabColor(tab.color) ? tab.color : valueFor(key, colors).value_or(automaticTabColor(key));

    // An icon chosen for the tab wins over everything it could be derived from.
    std::optional<Found> found = tab.icon.isEmpty() ? std::nullopt : userSymbol(tab.icon);

    // A custom name is what the user chose to see, whatever runs in the tab.
    if (!found && !tab.customName && !program.isEmpty()) {
        found = symbolFor(program, symbols);
    }

    if (!found) {
        found = symbolFor(key, symbols);
    }

    if (found) {
        badge.text = found->text;
        badge.symbol = found->symbol;
        return badge;
    }

    const auto* const first = std::ranges::find_if(key, [](QChar character) {
        return character.isLetterOrNumber();
    });

    if (first != key.end()) {
        badge.text = first->toUpper();
        return badge;
    }

    // Nothing to take a letter from: a terminal prompt, or a dot if even
    // that glyph is gone.
    if (const auto terminal = namedGlyph(u"fa-terminal")) {
        badge.text = terminal->text;
        badge.symbol = true;
    } else {
        badge.text = QStringLiteral("·");
    }

    return badge;
}

} // namespace matute::client
