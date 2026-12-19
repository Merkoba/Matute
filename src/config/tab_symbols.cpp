// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/tab_symbols.h"


#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace matute::config {

namespace {

// kGlyphs: every named glyph, sorted by name.
#include "config/nerd_font_glyphs.inc"

// The sets a bare name ("rocket") is looked up in, most complete first.
constexpr std::array<std::string_view, 10> kBareNameSets = {"md", "fa", "dev", "cod", "oct", "seti", "linux", "custom", "fae", "weather"};

// Words that get a symbol by default, and its glyph. The glyphs are looked
// up by name, so one the font drops just leaves its words without a symbol
// (the tab shows its letter). Short words such as "go", "ai" or "pi" are
// left out: they turn up in names that mean something else.
constexpr std::array kWords = {
    // Systems
    TabSymbolWord{"nix", "linux-nixos"},
    TabSymbolWord{"nixos", "linux-nixos"},
    TabSymbolWord{"arch", "linux-archlinux"},
    TabSymbolWord{"archlinux", "linux-archlinux"},
    TabSymbolWord{"debian", "linux-debian"},
    TabSymbolWord{"fedora", "linux-fedora"},
    TabSymbolWord{"ubuntu", "linux-ubuntu"},
    TabSymbolWord{"linux", "fa-linux"},
    TabSymbolWord{"systemd", "fa-gear"},
    // Servers, networks, clouds
    TabSymbolWord{"ssh", "fa-server"},
    TabSymbolWord{"server", "fa-server"},
    TabSymbolWord{"servers", "fa-server"},
    TabSymbolWord{"remote", "fa-server"},
    TabSymbolWord{"tailscale", "fa-sitemap"},
    TabSymbolWord{"vpn", "fa-sitemap"},
    TabSymbolWord{"network", "fa-sitemap"},
    TabSymbolWord{"router", "md-router"},
    TabSymbolWord{"raspberry", "md-raspberry_pi"},
    TabSymbolWord{"raspberrypi", "md-raspberry_pi"},
    TabSymbolWord{"docker", "linux-docker"},
    TabSymbolWord{"podman", "dev-podman"},
    TabSymbolWord{"kubernetes", "dev-kubernetes"},
    TabSymbolWord{"terraform", "dev-terraform"},
    TabSymbolWord{"ansible", "dev-ansible"},
    TabSymbolWord{"aws", "dev-aws"},
    TabSymbolWord{"gcloud", "md-google_cloud"},
    TabSymbolWord{"azure", "md-microsoft_azure"},
    TabSymbolWord{"cloud", "fa-cloud"},
    TabSymbolWord{"nginx", "dev-nginx"},
    TabSymbolWord{"caddy", "fa-globe"},
    TabSymbolWord{"qemu", "md-monitor"},
    TabSymbolWord{"vagrant", "dev-vagrant"},
    // Editors and terminal tools
    TabSymbolWord{"git", "dev-git"},
    TabSymbolWord{"lazygit", "dev-git"},
    TabSymbolWord{"github", "fa-github"},
    TabSymbolWord{"vim", "custom-vim"},
    TabSymbolWord{"nvim", "custom-vim"},
    TabSymbolWord{"neovim", "custom-vim"},
    TabSymbolWord{"emacs", "dev-emacs"},
    TabSymbolWord{"nano", "dev-nano"},
    TabSymbolWord{"tmux", "dev-tmux"},
    TabSymbolWord{"zellij", "dev-tmux"},
    TabSymbolWord{"terminal", "fa-terminal"},
    TabSymbolWord{"shell", "fa-terminal"},
    TabSymbolWord{"bash", "fa-terminal"},
    TabSymbolWord{"zsh", "fa-terminal"},
    TabSymbolWord{"fish", "fa-terminal"},
    TabSymbolWord{"scripts", "fa-terminal"},
    TabSymbolWord{"bin", "fa-terminal"},
    TabSymbolWord{"yazi", "fa-folder_open"},
    TabSymbolWord{"ranger", "fa-folder_open"},
    TabSymbolWord{"lf", "fa-folder_open"},
    TabSymbolWord{"make", "fa-wrench"},
    TabSymbolWord{"cmake", "fa-wrench"},
    TabSymbolWord{"build", "fa-wrench"},
    TabSymbolWord{"htop", "fa-tachometer"},
    TabSymbolWord{"btop", "fa-tachometer"},
    TabSymbolWord{"top", "fa-tachometer"},
    TabSymbolWord{"monitor", "fa-tachometer"},
    TabSymbolWord{"logs", "fa-list"},
    TabSymbolWord{"log", "fa-list"},
    TabSymbolWord{"tests", "fa-flask"},
    TabSymbolWord{"test", "fa-flask"},
    TabSymbolWord{"database", "fa-database"},
    TabSymbolWord{"db", "fa-database"},
    TabSymbolWord{"postgres", "fa-database"},
    TabSymbolWord{"psql", "fa-database"},
    TabSymbolWord{"mysql", "fa-database"},
    TabSymbolWord{"sqlite", "fa-database"},
    TabSymbolWord{"redis", "fa-database"},
    // AI and agents
    TabSymbolWord{"claude", "md-robot"},
    TabSymbolWord{"codex", "md-robot"},
    TabSymbolWord{"gemini", "md-robot"},
    TabSymbolWord{"ollama", "md-robot"},
    TabSymbolWord{"llm", "md-robot"},
    TabSymbolWord{"agent", "md-robot"},
    TabSymbolWord{"agents", "md-robot"},
    TabSymbolWord{"openai", "cod-openai"},
    // Languages
    TabSymbolWord{"python", "dev-python"},
    TabSymbolWord{"rust", "dev-rust"},
    TabSymbolWord{"cargo", "dev-rust"},
    TabSymbolWord{"node", "dev-nodejs_small"},
    TabSymbolWord{"nodejs", "dev-nodejs_small"},
    TabSymbolWord{"npm", "dev-nodejs_small"},
    TabSymbolWord{"javascript", "dev-javascript_alt"},
    TabSymbolWord{"typescript", "dev-typescript"},
    TabSymbolWord{"deno", "dev-denojs"},
    TabSymbolWord{"bun", "dev-bun"},
    TabSymbolWord{"golang", "dev-go"},
    TabSymbolWord{"java", "dev-java"},
    TabSymbolWord{"kotlin", "dev-kotlin"},
    TabSymbolWord{"ruby", "dev-ruby"},
    TabSymbolWord{"rails", "seti-rails"},
    TabSymbolWord{"php", "dev-php"},
    TabSymbolWord{"lua", "dev-lua"},
    TabSymbolWord{"zig", "dev-zig"},
    TabSymbolWord{"haskell", "dev-haskell"},
    TabSymbolWord{"elixir", "dev-elixir"},
    TabSymbolWord{"swift", "dev-swift"},
    TabSymbolWord{"dart", "dev-dart"},
    TabSymbolWord{"flutter", "dev-flutter"},
    TabSymbolWord{"react", "dev-react"},
    TabSymbolWord{"vue", "dev-vuejs"},
    TabSymbolWord{"svelte", "dev-svelte"},
    TabSymbolWord{"cpp", "md-language_cpp"},
    // Chat, mail, news
    TabSymbolWord{"weechat", "fa-comments"},
    TabSymbolWord{"irc", "fa-comments"},
    TabSymbolWord{"irssi", "fa-comments"},
    TabSymbolWord{"chat", "fa-comments"},
    TabSymbolWord{"matrix", "fa-comments"},
    TabSymbolWord{"signal", "fa-comments"},
    TabSymbolWord{"discord", "fa-discord"},
    TabSymbolWord{"slack", "fa-slack"},
    TabSymbolWord{"telegram", "fa-telegram"},
    TabSymbolWord{"mail", "fa-envelope"},
    TabSymbolWord{"email", "fa-envelope"},
    TabSymbolWord{"aerc", "fa-envelope"},
    TabSymbolWord{"mutt", "fa-envelope"},
    TabSymbolWord{"neomutt", "fa-envelope"},
    TabSymbolWord{"rss", "fa-rss"},
    TabSymbolWord{"newsboat", "fa-rss"},
    // Places
    TabSymbolWord{"code", "fa-code"},
    TabSymbolWord{"src", "fa-code"},
    TabSymbolWord{"projects", "fa-code"},
    TabSymbolWord{"config", "fa-gear"},
    TabSymbolWord{"dotfiles", "fa-gear"},
    TabSymbolWord{"settings", "fa-gear"},
    TabSymbolWord{"etc", "fa-gear"},
    TabSymbolWord{"desktop", "fa-desktop"},
    TabSymbolWord{"downloads", "fa-download"},
    TabSymbolWord{"documents", "fa-file_text"},
    TabSymbolWord{"docs", "fa-file_text"},
    TabSymbolWord{"notes", "fa-sticky_note"},
    TabSymbolWord{"todo", "fa-tasks"},
    TabSymbolWord{"tasks", "fa-tasks"},
    TabSymbolWord{"work", "fa-briefcase"},
    TabSymbolWord{"web", "fa-globe"},
    TabSymbolWord{"www", "fa-globe"},
    TabSymbolWord{"site", "fa-globe"},
    TabSymbolWord{"website", "fa-globe"},
    TabSymbolWord{"blog", "fa-globe"},
    TabSymbolWord{"wiki", "md-wikipedia"},
    TabSymbolWord{"tmp", "md-clock_outline"},
    TabSymbolWord{"temp", "md-clock_outline"},
    TabSymbolWord{"cache", "md-clock_outline"},
    TabSymbolWord{"backups", "md-archive"},
    TabSymbolWord{"backup", "md-archive"},
    TabSymbolWord{"dropbox", "dev-dropbox"},
    TabSymbolWord{"sync", "fa-cloud"},
    TabSymbolWord{"nextcloud", "fa-cloud"},
    TabSymbolWord{"keys", "fa-key"},
    TabSymbolWord{"secrets", "fa-lock"},
    TabSymbolWord{"gpg", "fa-lock"},
    TabSymbolWord{"gnupg", "fa-lock"},
    TabSymbolWord{"finance", "md-cash"},
    TabSymbolWord{"money", "md-cash"},
    TabSymbolWord{"recipes", "md-chef_hat"},
    // Media
    TabSymbolWord{"music", "fa-music"},
    TabSymbolWord{"audio", "fa-music"},
    TabSymbolWord{"cmus", "fa-music"},
    TabSymbolWord{"ncmpcpp", "fa-music"},
    TabSymbolWord{"spotify", "fa-spotify"},
    TabSymbolWord{"podcasts", "md-podcast"},
    TabSymbolWord{"podcast", "md-podcast"},
    TabSymbolWord{"mpv", "linux-mpv"},
    TabSymbolWord{"youtube", "md-youtube"},
    TabSymbolWord{"videos", "fa-film"},
    TabSymbolWord{"video", "fa-film"},
    TabSymbolWord{"movies", "fa-film"},
    TabSymbolWord{"pictures", "fa-picture_o"},
    TabSymbolWord{"photos", "fa-picture_o"},
    TabSymbolWord{"images", "fa-picture_o"},
    TabSymbolWord{"wallpapers", "fa-picture_o"},
    TabSymbolWord{"books", "fa-book"},
    TabSymbolWord{"games", "fa-gamepad"},
};

std::optional<char32_t> findExact(std::string_view name)
{
    const auto* const found = std::ranges::lower_bound(kGlyphs, name, {}, &NerdFontGlyph::name);

    if (found == kGlyphs.end() || found->name != name) {
        return std::nullopt;
    }

    return found->codePoint;
}

// "U+F0E7", "0xf0e7" or "f0e7" (4 to 6 hex digits) as a code point.
std::optional<char32_t> parseCodePoint(QStringView text)
{
    QStringView digits = text;

    if (digits.startsWith(u"U+", Qt::CaseInsensitive) || digits.startsWith(u"0x", Qt::CaseInsensitive)) {
        digits = digits.mid(2);
    }

    if (digits.size() < 4 || digits.size() > 6) {
        return std::nullopt;
    }

    bool ok = false;
    const uint value = digits.toUInt(&ok, 16);

    if (!ok || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
        return std::nullopt;
    }

    return static_cast<char32_t>(value);
}

QString textOf(char32_t codePoint)
{
    return QString::fromUcs4(&codePoint, 1);
}

} // namespace

std::span<const NerdFontGlyph> nerdFontGlyphs()
{
    return kGlyphs;
}

std::optional<char32_t> nerdFontGlyph(QStringView name)
{
    QString lower = name.trimmed().toString().toLower();

    if (lower.startsWith(QLatin1String("nf-"))) {
        lower.remove(0, 3);
    }

    // Names are ASCII; anything else can't match.
    for (const QChar character : lower) {
        if (character.unicode() > 0x7F) {
            return std::nullopt;
        }
    }

    const std::string key = lower.toStdString();

    if (key.find('-') != std::string::npos) {
        return findExact(key);
    }

    for (const std::string_view set : kBareNameSets) {
        if (const auto found = findExact(std::string(set) + '-' + key)) {
            return found;
        }
    }

    return std::nullopt;
}

bool nerdFontHas(char32_t codePoint)
{
    // Built once: the table is sorted by name, not by code point.
    static const QSet<char32_t> codePoints = [] {
        QSet<char32_t> out;

        for (const NerdFontGlyph& glyph : kGlyphs) {
            out.insert(glyph.codePoint);
        }

        return out;
    }();

    return codePoints.contains(codePoint);
}

QString nerdFontGlyphName(char32_t codePoint)
{
    // A linear scan: the table is sorted by name, and this runs when a
    // picker opens, not per frame.
    const auto* const found = std::ranges::find(kGlyphs, codePoint, &NerdFontGlyph::codePoint);
    return found == kGlyphs.end() ? QString() : QString::fromLatin1(found->name);
}

std::span<const TabSymbolWord> builtinTabSymbolWords()
{
    return kWords;
}

std::optional<char32_t> builtinTabSymbol(QStringView word)
{
    // Resolved once; a glyph the font no longer has leaves its words out.
    static const QHash<QString, char32_t> symbols = [] {
        QHash<QString, char32_t> out;

        for (const TabSymbolWord& entry : kWords) {
            if (const auto glyph = findExact(entry.glyph)) {
                out.insert(QString::fromLatin1(entry.word), *glyph);
            }
        }

        return out;
    }();

    const auto found = symbols.constFind(word.toString());
    return found == symbols.constEnd() ? std::nullopt : std::optional(*found);
}

namespace {

// Edit distance with adjacent transpositions (schema.h editDistance) between
// two short ASCII names, "_" counting as "-", or `limit` + 1 as soon as it
// is known to be more than limit. Works in three rows that the caller keeps
// between calls, so comparing against every glyph name allocates nothing.
int boundedDistance(std::string_view a, std::string_view b, int limit, std::array<std::vector<int>, 3>& rows)
{
    const auto same = [](char x, char y) {
        return (x == '_' ? '-' : x) == (y == '_' ? '-' : y);
    };

    for (std::vector<int>& row : rows) {
        row.assign(b.size() + 1, 0);
    }

    std::vector<int>* before = &rows.at(0);
    std::vector<int>* previous = &rows.at(1);
    std::vector<int>* current = &rows.at(2);

    for (std::size_t j = 0; j <= b.size(); ++j) {
        previous->at(j) = static_cast<int>(j);
    }

    for (std::size_t i = 1; i <= a.size(); ++i) {
        current->at(0) = static_cast<int>(i);
        int best = current->at(0);

        for (std::size_t j = 1; j <= b.size(); ++j) {
            const int cost = same(a.at(i - 1), b.at(j - 1)) ? 0 : 1;
            int value = std::min({previous->at(j) + 1, current->at(j - 1) + 1, previous->at(j - 1) + cost});

            // Swapped neighbors ("rokcet") count as one edit.
            if (i > 1 && j > 1 && same(a.at(i - 1), b.at(j - 2)) && same(a.at(i - 2), b.at(j - 1))) {
                value = std::min(value, before->at(j - 2) + 1);
            }

            current->at(j) = value;
            best = std::min(best, value);
        }

        // Every later row is at least this row's smallest value.
        if (best > limit) {
            return limit + 1;
        }

        std::vector<int>* const spare = before;
        before = previous;
        previous = current;
        current = spare;
    }

    return previous->at(b.size());
}

// The glyph name a misspelled one (lowercase, without "nf-") most likely
// meant, or empty: with a set ("md-rokcet") a name of that set, without one
// ("rokcet") a bare name. The same rules as schema.h closestMatch, which on
// every glyph name would build and compare ten thousand strings: this runs
// each time a settings file with an unfinished icon name is checked.
QString closestGlyphName(const QString& lower)
{
    const std::string target = lower.toLatin1().toStdString();
    const std::size_t dash = target.find('-');
    const std::string_view set = dash != std::string::npos && dash > 0 ? std::string_view(target).substr(0, dash + 1) : std::string_view();

    if (target.empty()) {
        return {};
    }

    // Short words tolerate fewer edits, or everything would match "a".
    int allowed = 3;

    if (target.size() <= 4) {
        allowed = 1;
    } else if (target.size() <= 8) {
        allowed = 2;
    }

    // starts_with, "_" counting as "-" like in the distance.
    const auto startsWith = [](std::string_view name, std::string_view prefix) {
        return name.size() >= prefix.size() && std::ranges::equal(prefix, name.substr(0, prefix.size()), [](char x, char y) {
            return (x == '_' ? '-' : x) == (y == '_' ? '-' : y);
        });
    };

    // The characters of a name as a set of bits ("_" as "-"). Each character
    // of the typed name that a candidate lacks costs at least one edit, which
    // rules most names out without measuring the distance.
    const auto characters = [](std::string_view name) {
        std::uint64_t bits = 0;

        for (const char c : name) {
            bits |= std::uint64_t{1} << (static_cast<unsigned char>(c == '_' ? '-' : c) % 64U);
        }

        return bits;
    };

    const std::uint64_t wanted = characters(target);
    std::array<std::vector<int>, 3> rows;
    std::string_view best;
    int bestScore = allowed + 1;

    for (const NerdFontGlyph& glyph : kGlyphs) {
        if (!set.empty() && !glyph.name.starts_with(set)) {
            continue;
        }

        const std::string_view candidate = set.empty() ? glyph.name.substr(glyph.name.find('-') + 1) : glyph.name;
        int score = allowed + 1;

        // A cut-off name ("rock" for "rocket") is a good guess too. Names
        // whose lengths differ by more than the edits allowed can't match.
        if (target.size() >= 4 && startsWith(candidate, target)) {
            score = candidate.size() == target.size() ? 0 : 1;
        } else if (std::cmp_less_equal(std::max(candidate.size(), target.size()) - std::min(candidate.size(), target.size()), allowed) && std::popcount(wanted & ~characters(candidate)) <= allowed) {
            score = boundedDistance(target, candidate, allowed, rows);
        }

        if (score < bestScore && std::cmp_less(score, target.size())) {
            best = candidate;
            bestScore = score;
        }
    }

    return QString::fromLatin1(best.data(), static_cast<qsizetype>(best.size()));
}

} // namespace

std::optional<QString> tabSymbolText(QStringView value)
{
    const QStringView text = value.trimmed();

    if (const QList<uint> codePoints = text.toUcs4(); codePoints.size() == 1) {
        const auto codePoint = static_cast<char32_t>(codePoints.front());
        return QChar::isLetterOrNumber(codePoint) || nerdFontHas(codePoint) ? std::optional{text.toString()} : std::nullopt;
    }

    if (const auto glyph = nerdFontGlyph(text)) {
        return textOf(*glyph);
    }

    if (const auto codePoint = parseCodePoint(text); codePoint && nerdFontHas(*codePoint)) {
        return textOf(*codePoint);
    }

    return std::nullopt;
}

std::expected<QString, TabSymbolError> parseTabSymbol(QStringView value)
{
    const QStringView text = value.trimmed();

    if (text.isEmpty()) {
        return std::unexpected(TabSymbolError{.message = QStringLiteral("is empty: give a Nerd Font name like \"md-rocket\""), .suggestion = {}});
    }

    // One character: a letter or digit to show, or a glyph pasted in.
    if (const QList<uint> codePoints = text.toUcs4(); codePoints.size() == 1) {
        const auto codePoint = static_cast<char32_t>(codePoints.front());

        if (QChar::isLetterOrNumber(codePoint) || nerdFontHas(codePoint)) {
            return text.toString();
        }

        return std::unexpected(TabSymbolError{.message = QStringLiteral("isn't a glyph of the bundled symbols font (or a letter or digit)"), .suggestion = {}});
    }

    if (const auto glyph = nerdFontGlyph(text)) {
        return textOf(*glyph);
    }

    if (const auto codePoint = parseCodePoint(text)) {
        if (nerdFontHas(*codePoint)) {
            return textOf(*codePoint);
        }

        // Only a prefixed value is surely a code point: bare hex digits may
        // be a misspelled name ("face", "cafe"), which gets a suggestion below.
        const bool prefixed = text.startsWith(u"U+", Qt::CaseInsensitive) || text.startsWith(u"0x", Qt::CaseInsensitive);

        if (prefixed || std::ranges::all_of(text, [](QChar character) { return character.isDigit(); })) {
            return std::unexpected(TabSymbolError{.message = QStringLiteral("isn't a code point of the bundled symbols font"), .suggestion = {}});
        }
    }

    // A misspelled name: suggest one of the same set when it names one.
    QString lower = text.toString().toLower();

    if (lower.startsWith(QLatin1String("nf-"))) {
        lower.remove(0, 3);
    }

    return std::unexpected(TabSymbolError{
        .message = QStringLiteral("isn't a Nerd Font name (see nerdfonts.com/cheat-sheet), a code point or one character"),
        .suggestion = closestGlyphName(lower),
    });
}

std::optional<TabSymbolCompletion> tabSymbolCompletionAt(QStringView text, qsizetype position)
{
    if (position < 0 || position > text.size()) {
        return std::nullopt;
    }

    const qsizetype lineStart = text.left(position).lastIndexOf(QLatin1Char('\n')) + 1;
    const QString before = text.mid(lineStart, position - lineStart).toString();

    // key = "typed: a bare or quoted key (dotted for the full-name form),
    // then an unclosed string.
    static const QRegularExpression entry(QStringLiteral(R"(^\s*((?:[A-Za-z0-9_-]+|"[^"]*")(?:\s*\.\s*(?:[A-Za-z0-9_-]+|"[^"]*"))*)\s*=\s*"([^"\\]*)$)"));
    const QRegularExpressionMatch match = entry.match(before);

    if (!match.hasMatch()) {
        return std::nullopt;
    }

    // The table the line belongs to: the last [header] above it.
    QString table;
    qsizetype end = lineStart - 1;

    while (end > 0) {
        const qsizetype begin = text.left(end).lastIndexOf(QLatin1Char('\n')) + 1;
        const QString line = text.mid(begin, end - begin).trimmed().toString();

        if (line.startsWith(QLatin1Char('[')) && !line.startsWith(QStringLiteral("[["))) {
            const qsizetype close = line.indexOf(QLatin1Char(']'));
            table = line.mid(1, close < 0 ? -1 : close - 1);
            table.remove(QLatin1Char(' '));
            break;
        }

        end = begin - 1;
    }

    // The key's full name: the table's, then the line's dotted key.
    QString key = match.captured(1);
    key.remove(QLatin1Char(' '));
    const QString full = table.isEmpty() ? key : table + QLatin1Char('.') + key;

    // A [tabs.symbols] entry, or a layout's icon (layouts.<id>.icon; the id
    // may be quoted, and a pane can't have an icon).
    const bool symbol = full.startsWith(QLatin1String("tabs.symbols.")) && full.size() > 13;
    const bool layoutIcon = full.startsWith(QLatin1String("layouts.")) && full.endsWith(QLatin1String(".icon")) && full.size() > 13 && !full.contains(QLatin1String(".panes."));

    if (!symbol && !layoutIcon) {
        return std::nullopt;
    }

    const QString typed = match.captured(2);
    return TabSymbolCompletion{.start = position - typed.size(), .typed = typed};
}

std::vector<NerdFontGlyph> tabSymbolCandidates(QStringView typed, std::size_t limit)
{
    QString prefix = typed.trimmed().toString().toLower();

    if (prefix.startsWith(QLatin1String("nf-"))) {
        prefix.remove(0, 3);
    }

    const std::string key = prefix.toStdString();
    const bool hasSet = key.find('-') != std::string::npos;
    std::vector<NerdFontGlyph> named;
    std::vector<NerdFontGlyph> sets;

    for (const NerdFontGlyph& glyph : kGlyphs) {
        const std::size_t dash = glyph.name.find('-');

        if (hasSet ? glyph.name.starts_with(key) : glyph.name.substr(dash + 1).starts_with(key)) {
            named.push_back(glyph);
        } else if (!hasSet && glyph.name.starts_with(key)) {
            sets.push_back(glyph);
        }
    }

    const auto shorter = [](const NerdFontGlyph& a, const NerdFontGlyph& b) {
        return std::pair(a.name.size(), a.name) < std::pair(b.name.size(), b.name);
    };

    // Only the first `limit` are wanted: a short prefix ("md-") matches
    // thousands of names, and sorting them all on every key is wasted. Names
    // are unique, so the order is the same as a full sort's.
    const auto shortest = [&shorter, limit](std::vector<NerdFontGlyph>& glyphs) {
        const auto count = static_cast<std::ptrdiff_t>(std::min(glyphs.size(), limit));
        std::ranges::partial_sort(glyphs, glyphs.begin() + count, shorter);
        glyphs.resize(static_cast<std::size_t>(count));
    };

    shortest(named);
    shortest(sets);
    named.insert(named.end(), sets.begin(), sets.end());

    if (named.size() > limit) {
        named.resize(limit);
    }

    return named;
}

QStringList tabSymbolWords(QStringView text)
{
    QStringList words;
    QString word;

    // The trailing space ends the last word.
    for (const QChar character : text.toString().toLower() + QLatin1Char(' ')) {
        if (character.isLetter()) {
            word.append(character);
        } else if (!word.isEmpty()) {
            words.append(word);
            word.clear();
        }
    }

    return words;
}

} // namespace matute::config
