// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/config_file.h"
#include "config/schema.h"
#include "config/settings.h"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace matute::config;

class TestConfig : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void colors();
    void editDistanceAndSuggestions();

    // Parsing and checking.
    void emptyFileIsDefaults();
    void validValuesApply();
    void syntaxErrorHasPosition();
    void unknownTableSuggestsFix();
    void unknownKeySuggestsFixInPlace();
    void keyInTheWrongTable();
    void keyOutsideAnyTable();
    void wrongTypesAndRanges();
    void paletteChecks();
    void sameAsDefaultIsAHint();
    void errorsKeepOtherValidValues();
    void nonAsciiColumns();

    // The generated reference.
    void referenceIsValidAndDefault();
    void referenceShowsUserValues();
    void everySpecIsInTheReference();

    // Copying a setting into the user's file.
    void insertCreatesTable();
    void insertUnderExistingTable();
    void insertIntoDottedTable();
    void insertBesideSubTables();
    void insertFindsExistingValue();
    void insertWithoutTrailingNewline();
    void insertRefusesBrokenOrInlineTables();

    // Files.
    void pathHonorsConfigDir();
    void readAndWrite();
};

namespace {

const Diagnostic* findDiagnostic(const ParseResult& result, Severity severity, int line = -1)
{
    for (const Diagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == severity && (line < 0 || diagnostic.line == line)) {
            return &diagnostic;
        }
    }

    return nullptr;
}

} // namespace

void TestConfig::colors()
{
    QCOMPARE(parseColor(u"#0e1014"), std::optional<Rgba>(0xFF0E1014));
    QCOMPARE(parseColor(u"#8A93FF66"), std::optional<Rgba>(0x668A93FF));
    QVERIFY(!parseColor(u"0e1014"));
    QVERIFY(!parseColor(u"#0e101"));
    QVERIFY(!parseColor(u"#0e10144"));
    QVERIFY(!parseColor(u"#+e1014"));
    QVERIFY(!parseColor(u"#0x1014"));
    QCOMPARE(formatColor(0xFF0E1014), QStringLiteral("#0e1014"));
    QCOMPARE(formatColor(0x668A93FF), QStringLiteral("#8a93ff66"));
    QCOMPARE(parseColor(formatColor(0x01020304)), std::optional<Rgba>(0x01020304));
}

void TestConfig::editDistanceAndSuggestions()
{
    QCOMPARE(editDistance(u"size", u"size"), 0);
    QCOMPARE(editDistance(u"szie", u"size"), 1);
    QCOMPARE(editDistance(u"famly", u"family"), 1);
    QCOMPARE(editDistance(u"", u"abc"), 3);

    const QStringList keys{QStringLiteral("family"), QStringLiteral("size")};
    QCOMPARE(closestMatch(u"szie", keys), QStringLiteral("size"));
    QCOMPARE(closestMatch(u"Family", keys), QStringLiteral("family"));
    QCOMPARE(closestMatch(u"famliy", keys), QStringLiteral("family"));
    QVERIFY(closestMatch(u"color", keys).isEmpty());
    QVERIFY(closestMatch(u"x", keys).isEmpty());

    // '_' for '-' and a cut-off name.
    const QStringList terminal{QStringLiteral("padding"), QStringLiteral("scrollback-lines"), QStringLiteral("shell")};
    QCOMPARE(closestMatch(u"scrollback_lines", terminal), QStringLiteral("scrollback-lines"));
    QCOMPARE(closestMatch(u"scrollback", terminal), QStringLiteral("scrollback-lines"));
}

void TestConfig::emptyFileIsDefaults()
{
    const ParseResult result = parseSettings(QString());
    QVERIFY(result.diagnostics.empty());
    QVERIFY(result.present.empty());
    QVERIFY(result.settings == Settings{});
    QVERIFY(parseSettings(newFileTemplate()).diagnostics.empty());
}

void TestConfig::validValuesApply()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[font]\n"
        "family = \"Iosevka\"\n"
        "size = 13\n"
        "\n"
        "[terminal]\n"
        "scrollback-lines = 50000\n"
        "shell = \"fish\"\n"
        "\n"
        "[colors]\n"
        "background = \"#000000\"\n"
        "selection = \"#ffffff40\"\n"
        "\n"
        "[cursor]\n"
        "blink = false\n"
        "\n"
        "[panes]\n"
        "unfocused-dim = 0.3\n"
        "\n"
        "[notifications]\n"
        "desktop = false\n"
        "\n"
        "[interface]\n"
        "scale = 1.25\n"
    ));

    QVERIFY2(result.diagnostics.empty(), qPrintable(result.diagnostics.empty() ? QString() : result.diagnostics.front().message));
    QCOMPARE(result.settings.fontFamily, QStringLiteral("Iosevka"));
    QCOMPARE(result.settings.fontSize, 13.0);
    QCOMPARE(result.settings.scrollbackLines, 50000);
    QCOMPARE(result.settings.shell, QStringLiteral("fish"));
    QCOMPARE(result.settings.background, Rgba{0xFF000000});
    QCOMPARE(result.settings.selection, Rgba{0x40FFFFFF});
    QCOMPARE(result.settings.cursorBlink, false);
    QCOMPARE(result.settings.unfocusedDim, 0.3);
    QCOMPARE(result.settings.desktopNotifications, false);
    QCOMPARE(result.settings.interfaceScale, 1.25);
    QCOMPARE(result.present.size(), std::size_t{11});

    // Schema order, not file order.
    QVERIFY(std::ranges::is_sorted(result.present));

    // Dotted keys and inline tables are TOML too.
    const ParseResult dotted = parseSettings(QStringLiteral("font.size = 14\ncolors = { cursor = \"#ff0000\" }\n"));
    QVERIFY(dotted.diagnostics.empty());
    QCOMPARE(dotted.settings.fontSize, 14.0);
    QCOMPARE(dotted.settings.cursor, Rgba{0xFFFF0000});
}

void TestConfig::syntaxErrorHasPosition()
{
    const ParseResult result = parseSettings(QStringLiteral("[font]\nsize = 12\nfamily = \"unterminated\n"));
    QCOMPARE(result.count(Severity::Error), 1);
    QVERIFY(result.hasErrors());
    QCOMPARE(result.diagnostics.front().line, 3);
    QVERIFY(result.settings == Settings{});

    // A key set twice is a TOML error too.
    const ParseResult twice = parseSettings(QStringLiteral("[font]\nsize = 12\nsize = 13\n"));
    QCOMPARE(twice.count(Severity::Error), 1);
    QCOMPARE(twice.diagnostics.front().line, 3);
}

void TestConfig::unknownTableSuggestsFix()
{
    const ParseResult result = parseSettings(QStringLiteral("[fnot]\nsize = 12\n"));
    QVERIFY(!result.hasErrors());
    const Diagnostic* warning = findDiagnostic(result, Severity::Warning, 1);
    QVERIFY(warning != nullptr);
    QVERIFY(warning->message.contains(QStringLiteral("[font]")));
    QCOMPARE(warning->replacement, QStringLiteral("font"));
    QCOMPARE(warning->column, 2);
    QCOMPARE(warning->length, 4);

    // Nothing close: the message lists the tables instead.
    const ParseResult far = parseSettings(QStringLiteral("[keyboard]\n"));
    QVERIFY(far.diagnostics.front().replacement.isEmpty());
    QVERIFY(far.diagnostics.front().message.contains(QStringLiteral("colors")));
}

void TestConfig::unknownKeySuggestsFixInPlace()
{
    const ParseResult result = parseSettings(QStringLiteral("[font]\n  szie = 13\n"));
    QVERIFY(!result.hasErrors());
    QCOMPARE(result.count(Severity::Warning), 1);
    const Diagnostic& warning = result.diagnostics.front();
    QCOMPARE(warning.line, 2);
    QCOMPARE(warning.column, 3);
    QCOMPARE(warning.length, 4);
    QCOMPARE(warning.replacement, QStringLiteral("size"));
    QVERIFY(warning.message.contains(QStringLiteral("Did you mean “size”")));

    // The typo is ignored; the rest of the file applies.
    QCOMPARE(result.settings.fontSize, Settings{}.fontSize);
}

void TestConfig::keyInTheWrongTable()
{
    const ParseResult result = parseSettings(QStringLiteral("[terminal]\nsize = 13\nforeground = \"#ffffff\"\n"));
    QCOMPARE(result.count(Severity::Warning), 2);
    QVERIFY(result.diagnostics.at(0).message.contains(QStringLiteral("[font]")));
    QVERIFY(result.diagnostics.at(1).message.contains(QStringLiteral("[colors]")));

    // Moving is needed, so there is no in-place fix.
    QVERIFY(result.diagnostics.at(0).replacement.isEmpty());

    // A typo of another table's key.
    const ParseResult typo = parseSettings(QStringLiteral("[terminal]\nforegrund = \"#ffffff\"\n"));
    QVERIFY(typo.diagnostics.front().message.contains(QStringLiteral("colors.foreground")));
}

void TestConfig::keyOutsideAnyTable()
{
    const ParseResult result = parseSettings(QStringLiteral("padding = 4\nszie = 3\n"));
    QCOMPARE(result.count(Severity::Warning), 2);
    QVERIFY(result.diagnostics.at(0).message.contains(QStringLiteral("[terminal]")));
    QVERIFY(result.diagnostics.at(1).message.contains(QStringLiteral("“size” under [font]")));

    // A known table name used as a value.
    const ParseResult value = parseSettings(QStringLiteral("font = 12\n"));
    QCOMPARE(value.count(Severity::Error), 1);
}

void TestConfig::wrongTypesAndRanges()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[font]\n"
        "size = \"big\"\n"
        "family = 12\n"
        "[terminal]\n"
        "padding = 65\n"
        "scrollback-lines = 1.5\n"
        "[cursor]\n"
        "blink = \"yes\"\n"
        "[panes]\n"
        "unfocused-dim = nan\n"
        "[colors]\n"
        "cursor = \"red\"\n"
    ));

    QCOMPARE(result.count(Severity::Error), 7);

    for (const int line : {2, 3, 5, 6, 8, 10, 12}) {
        QVERIFY2(findDiagnostic(result, Severity::Error, line) != nullptr, qPrintable(QString::number(line)));
    }

    QVERIFY(findDiagnostic(result, Severity::Error, 5)->message.contains(QStringLiteral("from 0 to 64")));
    QVERIFY(findDiagnostic(result, Severity::Error, 12)->message.contains(QStringLiteral("“red” isn't a color")));
    QVERIFY(result.settings == Settings{});

    // Bounds are inclusive.
    QVERIFY(!parseSettings(QStringLiteral("[terminal]\npadding = 64\n[font]\nsize = 4.0\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[interface]\nscale = 3.5\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[interface]\nscale = 0.25\n")).hasErrors());

    // Settings that need a restart say so in the reference.
    QVERIFY(buildReference().text.contains(QStringLiteral("Applies after restarting Matute.")));
}

void TestConfig::paletteChecks()
{
    const ParseResult short_ = parseSettings(QStringLiteral("[colors]\npalette = [\"#000000\"]\n"));
    QCOMPARE(short_.count(Severity::Error), 1);
    QVERIFY(short_.diagnostics.front().message.contains(QStringLiteral("it has 1")));

    // One bad entry, reported where it is.
    QString colors;

    for (int i = 0; i < 16; ++i) {
        colors += i == 9 ? QStringLiteral("\"#12\", ") : QStringLiteral("\"#%1\", ").arg(i, 6, 10, QLatin1Char('0'));
    }

    const ParseResult bad = parseSettings(QStringLiteral("[colors]\npalette = [\n%1\n]\n").arg(colors));
    QCOMPARE(bad.count(Severity::Error), 1);
    QCOMPARE(bad.diagnostics.front().line, 3);
    QVERIFY(bad.diagnostics.front().message.contains(QStringLiteral("“#12”")));
    QCOMPARE(bad.settings.palette, Settings{}.palette);
}

void TestConfig::sameAsDefaultIsAHint()
{
    const ParseResult result = parseSettings(QStringLiteral("[font]\nsize = 11\n"));
    QVERIFY(!result.hasErrors());
    QCOMPARE(result.count(Severity::Warning), 0);
    QCOMPARE(result.count(Severity::Hint), 1);
    QCOMPARE(result.present.size(), std::size_t{1});
}

void TestConfig::errorsKeepOtherValidValues()
{
    // parseSettings applies what is valid; whether a file with errors is
    // used at all is the caller's decision (it isn't, in the GUI).
    const ParseResult result = parseSettings(QStringLiteral("[font]\nsize = 14\n[terminal]\npadding = -1\n"));
    QVERIFY(result.hasErrors());
    QCOMPARE(result.settings.fontSize, 14.0);
    QCOMPARE(result.settings.padding, Settings{}.padding);
}

void TestConfig::nonAsciiColumns()
{
    // "é" and "😀" before the key: columns are UTF-16 offsets.
    const ParseResult result = parseSettings(QStringLiteral("[font]\nfamily = \"é😀\"; szie = 1\n"));
    QCOMPARE(result.count(Severity::Error), 1);

    const ParseResult key = parseSettings(QStringLiteral("[font]\n\"é😀x\" = 1\n"));
    QCOMPARE(key.count(Severity::Warning), 1);
    QCOMPARE(key.diagnostics.front().column, 1);
    QCOMPARE(key.diagnostics.front().length, 6);
}

void TestConfig::referenceIsValidAndDefault()
{
    const Reference reference = buildReference();
    const ParseResult result = parseSettings(reference.text);
    QCOMPARE(result.count(Severity::Error), 0);
    QCOMPARE(result.count(Severity::Warning), 0);
    QVERIFY(result.settings == Settings{});
    QCOMPARE(result.present.size(), settingSpecs().size());

    // No comment line runs past the wrap column.
    for (const QStringView line : QStringView(reference.text).split(QLatin1Char('\n'))) {
        if (line.startsWith(QLatin1Char('#'))) {
            QVERIFY2(line.size() <= 78, qPrintable(line.toString()));
        }
    }
}

void TestConfig::referenceShowsUserValues()
{
    Settings mine;
    mine.fontSize = 14;
    const SettingSpec* size = findSetting(u"font", u"size");
    const std::array overridden{size};
    const Reference reference = buildReference(&mine, overridden);
    QVERIFY(reference.text.contains(QStringLiteral("# Yours: 14.0")));
    QCOMPARE(reference.text.count(QStringLiteral("# Yours:")), 1);

    // Still the defaults as values.
    QVERIFY(parseSettings(reference.text).settings == Settings{});
}

void TestConfig::everySpecIsInTheReference()
{
    const Reference reference = buildReference();
    const QStringList lines = reference.text.split(QLatin1Char('\n'));
    QCOMPARE(reference.entries.size(), settingSpecs().size());

    for (const ReferenceEntry& entry : reference.entries) {
        QVERIFY(entry.firstLine <= entry.lastLine);
        QVERIFY(lines.at(entry.firstLine).startsWith(QLatin1Char('#')));

        // The value's first line is "key = ..." for this spec.
        const QStringList covered = lines.mid(entry.firstLine, entry.lastLine - entry.firstLine + 1);

        const bool hasValue = std::ranges::any_of(covered, [&entry](const QString& line) {
            return line.startsWith(entry.spec->key + QStringLiteral(" = "));
        });

        QVERIFY2(hasValue, qPrintable(entry.spec->name()));
        QCOMPARE(reference.entryAt(entry.lastLine), &entry);
    }

    QVERIFY(reference.entryAt(0) == nullptr);
}

void TestConfig::insertCreatesTable()
{
    const SettingSpec& size = *findSetting(u"font", u"size");
    const auto empty = insertSetting(QString(), size, Settings{});
    QVERIFY(empty);
    QCOMPARE(empty->text, QStringLiteral("[font]\nsize = 11.0\n"));
    QCOMPARE(empty->text.mid(empty->position, 4), QStringLiteral("11.0"));
    QVERIFY(empty->inserted);

    const auto after = insertSetting(QStringLiteral("# mine\n[colors]\ncursor = \"#ffffff\"\n"), size, Settings{});
    QVERIFY(after);
    QCOMPARE(after->text, QStringLiteral("# mine\n[colors]\ncursor = \"#ffffff\"\n\n[font]\nsize = 11.0\n"));
    QCOMPARE(after->text.mid(after->position, 4), QStringLiteral("11.0"));
    QVERIFY(parseSettings(after->text).diagnostics.size() == 1);
}

void TestConfig::insertUnderExistingTable()
{
    const SettingSpec& family = *findSetting(u"font", u"family");
    const QString text = QStringLiteral("[font]\nsize = 13  # big\n\n# colors next\n[colors]\ncursor = \"#ffffff\"\n");
    const auto result = insertSetting(text, family, Settings{});
    QVERIFY(result);
    QCOMPARE(result->text, QStringLiteral("[font]\nsize = 13  # big\nfamily = \"JetBrains Mono\"\n\n# colors next\n[colors]\ncursor = \"#ffffff\"\n"));
    QCOMPARE(result->text.mid(result->position, 1), QStringLiteral("\""));
    QVERIFY(!parseSettings(result->text).hasErrors());

    // An empty table: right under its header.
    const auto under = insertSetting(QStringLiteral("[font]\n\n[colors]\n"), family, Settings{});
    QVERIFY(under);
    QCOMPARE(under->text, QStringLiteral("[font]\nfamily = \"JetBrains Mono\"\n\n[colors]\n"));

    // A multi-line value (the palette) goes in whole, after a multi-line array.
    const SettingSpec& palette = *findSetting(u"colors", u"palette");
    const auto multi = insertSetting(QStringLiteral("[colors]\ncursor = \"#ffffff\"\n"), palette, Settings{});
    QVERIFY(multi);
    QVERIFY(!parseSettings(multi->text).hasErrors());
    QCOMPARE(parseSettings(multi->text).settings.palette, Settings{}.palette);
    const auto next = insertSetting(multi->text, *findSetting(u"colors", u"selection"), Settings{});
    QVERIFY(next);
    QVERIFY(next->text.endsWith(QStringLiteral("]\nselection = \"#8a93ff66\"\n")));
}

void TestConfig::insertIntoDottedTable()
{
    // No [font] header: the new key is dotted too, next to the other one.
    const SettingSpec& family = *findSetting(u"font", u"family");
    const auto result = insertSetting(QStringLiteral("font.size = 13\n\n[colors]\n"), family, Settings{});
    QVERIFY(result);
    QCOMPARE(result->text, QStringLiteral("font.size = 13\nfont.family = \"JetBrains Mono\"\n\n[colors]\n"));
    QVERIFY(!parseSettings(result->text).hasErrors());
}

void TestConfig::insertBesideSubTables()
{
    const SettingSpec& family = *findSetting(u"font", u"family");

    // Values go before the sub-table, under [font] itself.
    const auto explicitHeader = insertSetting(QStringLiteral("[ font ]\nsize = 13\n\n[font.extra]\na = 1\n"), family, Settings{});
    QVERIFY(explicitHeader);
    QCOMPARE(explicitHeader->text, QStringLiteral("[ font ]\nsize = 13\nfamily = \"JetBrains Mono\"\n\n[font.extra]\na = 1\n"));

    // Only [font.extra]: [font] is added at the end.
    const auto implicit = insertSetting(QStringLiteral("[font.extra]\na = 1\n"), family, Settings{});
    QVERIFY(implicit);
    QCOMPARE(implicit->text, QStringLiteral("[font.extra]\na = 1\n\n[font]\nfamily = \"JetBrains Mono\"\n"));
    QCOMPARE(parseSettings(implicit->text).settings.fontFamily, Settings{}.fontFamily);
    QVERIFY(!parseSettings(implicit->text).hasErrors());
}

void TestConfig::insertFindsExistingValue()
{
    const SettingSpec& size = *findSetting(u"font", u"size");
    const QString text = QStringLiteral("[font]\nsize = 13\n");
    const auto result = insertSetting(text, size, Settings{});
    QVERIFY(result);
    QVERIFY(!result->inserted);
    QCOMPARE(result->text, text);
    QCOMPARE(result->text.mid(result->position, 2), QStringLiteral("13"));
}

void TestConfig::insertWithoutTrailingNewline()
{
    const SettingSpec& family = *findSetting(u"font", u"family");
    const auto result = insertSetting(QStringLiteral("[font]\nsize = 13"), family, Settings{});
    QVERIFY(result);
    QCOMPARE(result->text, QStringLiteral("[font]\nsize = 13\nfamily = \"JetBrains Mono\"\n"));
    QCOMPARE(result->text.mid(result->position, 1), QStringLiteral("\""));

    const auto table = insertSetting(QStringLiteral("# only a comment"), family, Settings{});
    QVERIFY(table);
    QCOMPARE(table->text, QStringLiteral("# only a comment\n\n[font]\nfamily = \"JetBrains Mono\"\n"));
}

void TestConfig::insertRefusesBrokenOrInlineTables()
{
    const SettingSpec& family = *findSetting(u"font", u"family");
    QVERIFY(!insertSetting(QStringLiteral("[font\n"), family, Settings{}));
    QVERIFY(!insertSetting(QStringLiteral("font = { size = 12 }\n"), family, Settings{}));
    QVERIFY(!insertSetting(QStringLiteral("font = 12\n"), family, Settings{}));
}

void TestConfig::pathHonorsConfigDir()
{
    const QByteArray saved = qgetenv("MATUTE_CONFIG_DIR");
    qputenv("MATUTE_CONFIG_DIR", "/somewhere/else");
    QCOMPARE(configFilePath(), QStringLiteral("/somewhere/else/matute/config.toml"));
    qputenv("MATUTE_CONFIG_DIR", saved);
}

void TestConfig::readAndWrite()
{
    const QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("nested/matute/config.toml"));
    const auto missing = readConfigText(path);
    QVERIFY(missing);
    QVERIFY(missing->isEmpty());

    QVERIFY(writeConfigText(path, QStringLiteral("[font]\nfamily = \"Ñandú\"\n")));
    const auto read = readConfigText(path);
    QVERIFY(read);
    QCOMPARE(*read, QStringLiteral("[font]\nfamily = \"Ñandú\"\n"));

    // Written through a symlink, which stays a symlink.
    const QString link = dir.filePath(QStringLiteral("link.toml"));
    QVERIFY(QFile::link(path, link));
    QVERIFY(writeConfigText(link, QStringLiteral("[font]\nsize = 12\n")));
    QVERIFY(QFileInfo(link).isSymLink());
    QCOMPARE(*readConfigText(path), QStringLiteral("[font]\nsize = 12\n"));
}

QTEST_GUILESS_MAIN(TestConfig)
#include "test_config.moc"
