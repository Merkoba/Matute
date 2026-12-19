// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>

#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// The symbols a tab's icon can show (tabs.icons): glyphs of the bundled
// Symbols Nerd Font Mono by their Nerd Fonts name, the words that get one
// by default, and the values [tabs.symbols] takes.
namespace matute::config {

// One glyph of the bundled font: its Nerd Fonts name without the "nf-" of
// the cheat sheet ("md-rocket") and its code point.
struct NerdFontGlyph {
    std::string_view name;
    char32_t codePoint = 0;
};

// Every named glyph of the bundled font, sorted by name (generated from the
// font: nerd_font_glyphs.inc, tools/gen_nerd_font_names.py).
std::span<const NerdFontGlyph> nerdFontGlyphs();

// A glyph by name: "md-rocket", "nf-md-rocket", or a bare "rocket", which
// takes the first set that has it (md, fa, dev, cod, oct, seti, linux,
// custom, fae, weather). Case-insensitive. Nullopt if the font has none.
std::optional<char32_t> nerdFontGlyph(QStringView name);

// True if the bundled font has a glyph at this code point.
bool nerdFontHas(char32_t codePoint);

// A name of the glyph at this code point (the first in name order when
// several sets share it, "md-rocket"), or empty if the font has none.
QString nerdFontGlyphName(char32_t codePoint);

// A word that gets a symbol by default (lowercase letters only) and the
// glyph's name.
struct TabSymbolWord {
    std::string_view word;
    std::string_view glyph;
};

std::span<const TabSymbolWord> builtinTabSymbolWords();

// The default symbol of a word (lowercase letters); nullopt if it has none,
// or if its glyph is no longer in the font.
std::optional<char32_t> builtinTabSymbol(QStringView word);

// A [tabs.symbols] value as the icon text it means: a glyph name (see
// nerdFontGlyph), a code point ("U+F0E7", "0xf0e7" or "f0e7"), or one
// character (a glyph pasted in, or a letter or digit to show as the
// letter). The error says what is wrong and, for a name, may end in a
// closest-match suggestion (`suggestion`).
struct TabSymbolError {
    QString message;
    QString suggestion;
};

std::expected<QString, TabSymbolError> parseTabSymbol(QStringView value);

// The same without the error: the icon text of a value, or nullopt. Cheap
// (no search for a suggestion), for a search field checked on every key.
std::optional<QString> tabSymbolText(QStringView value);

// Where a [tabs.symbols] value is being typed in a settings file: the
// cursor (`position`) is inside the opening quote of a string value of an
// entry whose full name is tabs.symbols.<name> (under [tabs.symbols], a
// "symbols.<name> =" line under [tabs], or the dotted line before any
// header) or layouts.<id>.icon (a layout's icon takes the same values),
// with no closing quote before it. `start` is
// where the value's text begins and `typed` the text up to the cursor.
struct TabSymbolCompletion {
    qsizetype start = 0;
    QString typed;
};

std::optional<TabSymbolCompletion> tabSymbolCompletionAt(QStringView text, qsizetype position);

// Glyph names that complete `typed` (case-insensitive, "nf-" ignored): with
// a set ("md-roc"), the names that start with it; without ("roc"), the
// names whose part after the set does, then the sets that do. Shorter names
// first, at most `limit`.
std::vector<NerdFontGlyph> tabSymbolCandidates(QStringView typed, std::size_t limit);

// The words of a tab's name or directory: runs of letters, lowercased
// ("Real-Enough Records" -> real, enough, records).
QStringList tabSymbolWords(QStringView text);

} // namespace matute::config
