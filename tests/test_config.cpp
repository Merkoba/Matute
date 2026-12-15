// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/color_themes.h"
#include "config/config_file.h"
#include "config/layouts.h"
#include "config/schema.h"
#include "config/settings.h"
#include "ctl/layout_template.h"
#include "protocol/layout.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <array>
#include <cmath>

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
    void tableHeaderWithoutKeyIsAnError();
    void unknownTableSuggestsFix();
    void unknownKeySuggestsFixInPlace();
    void keyInTheWrongTable();
    void keyOutsideAnyTable();
    void wrongTypesAndRanges();
    void choicesAreChecked();
    void paletteChecks();
    void sameAsDefaultIsAHint();
    void colorThemes();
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
    void setReplacesOrInserts();

    // Layouts.
    void shapeParses();
    void shapeErrorsPointAtTheProblem();
    void shapeRatiosShareTheRest();
    void layoutsParseInFileOrder();
    void layoutDiagnostics();

    // Keybindings
    void actionCatalogue();
    void keyParsing();
    void keyBindingsApply();
    void keyBindingDiagnostics();
    void insertKeyBindingUsesDefault();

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

void TestConfig::setReplacesOrInserts()
{
    const SettingSpec* spec = findSetting(u"background", u"animation");
    QVERIFY(spec != nullptr);
    Settings settings;
    settings.backgroundAnimation = QStringLiteral("plasma");

    // In place: the comment after the value and the other lines stay.
    const auto replaced = setSetting(QStringLiteral("[background]\nanimation = \"drift\"  # nice\nspeed = 2\n"), *spec, settings);
    QVERIFY(replaced.has_value());
    QCOMPARE(*replaced, QStringLiteral("[background]\nanimation = \"plasma\"  # nice\nspeed = 2\n"));

    // A dotted key at the top level is replaced the same way.
    const auto dotted = setSetting(QStringLiteral("background.animation = 'ink'\n"), *spec, settings);
    QVERIFY(dotted.has_value());
    QCOMPARE(*dotted, QStringLiteral("background.animation = \"plasma\"\n"));

    // Missing: added under its table (created at the end).
    const auto inserted = setSetting(QStringLiteral("[font]\nsize = 12\n"), *spec, settings);
    QVERIFY(inserted.has_value());
    QCOMPARE(*inserted, QStringLiteral("[font]\nsize = 12\n\n[background]\nanimation = \"plasma\"\n"));
    QVERIFY(!parseSettings(*inserted).hasErrors());
    QCOMPARE(parseSettings(*inserted).settings.backgroundAnimation, QStringLiteral("plasma"));

    // A file that doesn't parse is left alone.
    QVERIFY(!setSetting(QStringLiteral("[background\n"), *spec, settings).has_value());
}

void TestConfig::shapeParses()
{
    using Kind = ShapeNode::Kind;

    // A single pane, named or not.
    auto single = parseShape(u"main");
    QVERIFY(single);
    QVERIFY(single->isPane());
    QCOMPARE(single->name, QStringLiteral("main"));
    QVERIFY(parseShape(u" _ ")->name.isEmpty());

    // "editor:60 / (shell | logs | tests)": a stack of a sized pane over a row of three.
    auto shape = parseShape(u"editor:60 / (shell | logs | tests)");
    QVERIFY2(shape, shape ? "" : qPrintable(shape.error().message));
    QCOMPARE(shape->kind, Kind::Stacked);
    QCOMPARE(shape->children.size(), std::size_t{2});
    QCOMPARE(shape->children.at(0).name, QStringLiteral("editor"));
    QCOMPARE(shape->children.at(0).size, std::optional<double>(60));
    QCOMPARE(shape->children.at(1).kind, Kind::SideBySide);
    QCOMPARE(shape->children.at(1).children.size(), std::size_t{3});
    QCOMPARE(shapePanes(*shape).size(), std::size_t{4});
    QCOMPARE(shapePanes(*shape).back()->name, QStringLiteral("tests"));

    // Spaces are optional, "%" is allowed, unnamed panes may repeat, groups nest.
    auto compact = parseShape(u"_:30%|(_/_)|((a|b)/c)");
    QVERIFY2(compact, compact ? "" : qPrintable(compact.error().message));
    QCOMPARE(compact->children.size(), std::size_t{3});
    QCOMPARE(compact->children.at(0).size, std::optional<double>(30));
    QCOMPARE(shapePanes(*compact).size(), std::size_t{6});
}

void TestConfig::shapeErrorsPointAtTheProblem()
{
    struct Case {
        const char16_t* shape;
        qsizetype offset;
        const char* message;
    };

    const std::array cases = {
        Case{u"", 0, "empty"},
        Case{u"a | b / c", 6, "can't be mixed"},
        Case{u"a | b)", 5, "has no “(”"},
        Case{u"(a | b", 0, "never closed"},
        Case{u"a |", 3, "ends too early"},
        Case{u"a | a", 4, "appears twice"},
        Case{u"a:abc | b", 1, "size in percent"},
        Case{u"a:100 | b", 1, "between 0 and 100"},
        Case{u"a:60 | b:60", 0, "add up to 120%"},
        Case{u"a:70 | b:30 | c", 0, "leaving nothing"},
        Case{u"a:40 | b:40", 0, "must add up to 100"},
        Case{u"main:50", 0, "only means something inside a group"},
        Case{u"(a:30) | b", 0, "put it after the “)”"},
        Case{u"a | b!", 5, "unexpected “!”"},
    };

    for (const Case& c : cases) {
        const auto parsed = parseShape(QStringView(c.shape));
        QVERIFY2(!parsed, qPrintable(QString::fromUtf16(c.shape)));
        QVERIFY2(parsed.error().message.contains(QString::fromUtf8(c.message)), qPrintable(parsed.error().message));
        QCOMPARE(parsed.error().offset, c.offset);
    }

    // Limits: panes and nesting.
    QStringList many;

    for (int i = 0; i <= kMaxLayoutPanes; ++i) {
        many.append(QStringLiteral("_"));
    }

    QVERIFY(parseShape(many.join(QLatin1Char('|'))).error().message.contains(QStringLiteral("too many panes")));
    const QString deep = QString(kMaxShapeDepth + 1, QLatin1Char('(')) + QStringLiteral("a") + QString(kMaxShapeDepth + 1, QLatin1Char(')'));
    QVERIFY(parseShape(deep).error().message.contains(QStringLiteral("nested")));

    // The deepest shape accepted, alternating "|" and "/", still makes a
    // tab.create template the daemon accepts (panes sit one level deeper).
    // Innermost: a split of its own, so the panes end up kMaxShapeDepth + 1 deep.
    QString nested = QStringLiteral("x | y");

    for (int level = kMaxShapeDepth - 1; level >= 0; --level) {
        const QString op = level % 2 == 0 ? QStringLiteral(" | ") : QStringLiteral(" / ");
        nested = QStringLiteral("p%1").arg(level) + op + QLatin1Char('(') + nested + QLatin1Char(')');
    }

    LayoutDefinition layout;
    auto shape = parseShape(nested);
    QVERIFY2(shape, qPrintable(nested));
    layout.shape = std::move(*shape);
    QVERIFY(matute::protocol::layoutTemplateFromJson(matute::protocol::toJson(matute::ctl::layoutTemplate(layout))));
}

void TestConfig::shapeRatiosShareTheRest()
{
    const auto ratios = [](QStringView text) {
        return shapeRatios(*parseShape(text));
    };

    const auto near = [](const std::vector<double>& actual, const std::vector<double>& expected) {
        if (actual.size() != expected.size()) {
            return false;
        }

        for (std::size_t i = 0; i < actual.size(); ++i) {
            if (std::abs(actual.at(i) - expected.at(i)) > 1e-9) {
                return false;
            }
        }

        return true;
    };

    QVERIFY(near(ratios(u"a | b"), {0.5, 0.5}));
    QVERIFY(near(ratios(u"a:60 / b"), {0.6, 0.4}));
    QVERIFY(near(ratios(u"a:40 | b | c"), {0.4, 0.3, 0.3}));
    QVERIFY(near(ratios(u"a:25 | b:75"), {0.25, 0.75}));
}

void TestConfig::layoutsParseInFileOrder()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[layouts.zeta]\n"
        "shape = \"a | b\"\n"
        "\n"
        "[layouts.alpha]\n"
        "shape = \"editor:60 / (shell | logs)\"\n"
        "name = \"app\"\n"
        "cwd = \"~/code\"\n"
        "focus = \"editor\"\n"
        "\n"
        "[layouts.alpha.panes]\n"
        "editor = { command = \"nvim .\" }\n"
        "logs = { command = \"tail -f x.log\", cwd = \"log\", exec = true, hold = true }\n"
        "shell = { command = [\"cd src\", \"ls\"] }\n"
    ));

    QVERIFY2(result.diagnostics.empty(), result.diagnostics.empty() ? "" : qPrintable(result.diagnostics.front().message));
    QCOMPARE(result.settings.layouts.size(), std::size_t{2});
    QCOMPARE(result.settings.layouts.at(0).id, QStringLiteral("zeta"));
    const LayoutDefinition& alpha = result.settings.layouts.at(1);
    QCOMPARE(alpha.id, QStringLiteral("alpha"));
    QCOMPARE(alpha.shapeText, QStringLiteral("editor:60 / (shell | logs)"));
    QCOMPARE(alpha.name, QStringLiteral("app"));
    QCOMPARE(alpha.cwd, QStringLiteral("~/code"));
    QCOMPARE(alpha.focus, QStringLiteral("editor"));
    QCOMPARE(alpha.panes.at(QStringLiteral("editor")).command, QStringLiteral("nvim ."));
    QCOMPARE(alpha.panes.at(QStringLiteral("logs")).cwd, QStringLiteral("log"));

    // exec is per pane; a list of commands is kept as lines.
    QVERIFY(alpha.panes.at(QStringLiteral("logs")).exec);
    QVERIFY(alpha.panes.at(QStringLiteral("logs")).hold);
    QVERIFY(!alpha.panes.at(QStringLiteral("editor")).exec);
    QCOMPARE(alpha.panes.at(QStringLiteral("shell")).command, QStringLiteral("cd src\nls"));
    const matute::protocol::LayoutTemplate built = matute::ctl::layoutTemplate(alpha);
    QVERIFY(built.children.at(1).children.at(1).exec);
    QVERIFY(built.children.at(1).children.at(1).hold);
    QCOMPARE(built.children.at(1).children.at(0).command, QStringLiteral("cd src\nls"));

    QCOMPARE(expandHome(QStringLiteral("~/code")), QDir::homePath() + QStringLiteral("/code"));
    QCOMPARE(expandHome(QStringLiteral("/tmp")), QStringLiteral("/tmp"));
}

void TestConfig::layoutDiagnostics()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[layouts.broken]\n"
        "shape = \"a | b / c\"\n"
        "\n"
        "[layouts.noshape]\n"
        "name = \"x\"\n"
        "\n"
        "[layouts.typos]\n"
        "shap = \"a\"\n"
        "shape = \"main | side\"\n"
        "focus = \"nope\"\n"
        "\n"
        "[layouts.typos.panes]\n"
        "mian = { command = \"x\" }\n"
        "side = { comand = \"y\" }\n"
        "\n"
        "[layout]\n"
    ));

    // The shape error points into the string: past `shape = "a | b `.
    const Diagnostic* shape = findDiagnostic(result, Severity::Error, 2);
    QVERIFY(shape != nullptr);
    QVERIFY(shape->message.contains(QStringLiteral("can't be mixed")));
    QCOMPARE(shape->column, 16);
    QCOMPARE(shape->length, 1);
    QVERIFY(findDiagnostic(result, Severity::Error, 4)->message.contains(QStringLiteral("needs a shape")));
    QCOMPARE(findDiagnostic(result, Severity::Warning, 8)->replacement, QStringLiteral("shape"));
    QVERIFY(findDiagnostic(result, Severity::Warning, 10)->message.contains(QStringLiteral("first pane gets the focus")));
    QCOMPARE(findDiagnostic(result, Severity::Warning, 13)->replacement, QStringLiteral("main"));
    QCOMPARE(findDiagnostic(result, Severity::Warning, 14)->replacement, QStringLiteral("command"));
    QCOMPARE(findDiagnostic(result, Severity::Warning, 16)->replacement, QStringLiteral("layouts"));

    // Only the valid layout is kept, without the bad focus.
    QCOMPARE(result.settings.layouts.size(), std::size_t{1});
    QCOMPARE(result.settings.layouts.front().id, QStringLiteral("typos"));
    QVERIFY(result.settings.layouts.front().focus.isEmpty());

    // A string the daemon would refuse is an error here already.
    const QString longCommand = QString(kMaxLayoutText + 1, QLatin1Char('x'));
    const ParseResult tooLong = parseSettings(QStringLiteral("[layouts.dev]\nshape = \"a\"\npanes.a.command = \"%1\"\n").arg(longCommand));
    const Diagnostic* error = findDiagnostic(tooLong, Severity::Error, 3);
    QVERIFY(error != nullptr);
    QVERIFY(error->message.contains(QStringLiteral("too long")));

    // exec needs a command and a boolean; a command list holds strings only.
    const ParseResult exec = parseSettings(QStringLiteral(
        "[layouts.dev]\n"
        "shape = \"a | b | c\"\n"
        "panes.a.exec = true\n"
        "panes.b = { command = \"x\", exec = \"yes\" }\n"
        "panes.c.command = [\"x\", 5]\n"
        "panes.c.hold = true\n"
    ));

    QVERIFY(findDiagnostic(exec, Severity::Warning, 3)->message.contains(QStringLiteral("needs a command")));
    QVERIFY(findDiagnostic(exec, Severity::Error, 4)->message.contains(QStringLiteral("true or false")));
    QVERIFY(findDiagnostic(exec, Severity::Error, 5)->message.contains(QStringLiteral("list of strings")));
    QVERIFY(findDiagnostic(exec, Severity::Warning, 6)->message.contains(QStringLiteral("only applies with exec")));
    QVERIFY(!exec.settings.layouts.front().panes.at(QStringLiteral("c")).hold);
    QVERIFY(!exec.settings.layouts.front().panes.at(QStringLiteral("a")).exec);
    QVERIFY(!exec.settings.layouts.front().panes.at(QStringLiteral("b")).exec);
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
        "copy-on-select = true\n"
        "\n"
        "[session]\n"
        "restore = false\n"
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
        "headers = false\n"
        "\n"
        "[tabs]\n"
        "confirm-close = true\n"
        "bell = \"flash\"\n"
        "\n"
        "[notifications]\n"
        "desktop = false\n"
        "\n"
        "[interface]\n"
        "scale = 1.25\n"
        "titlebar = false\n"
    ));

    QVERIFY2(result.diagnostics.empty(), qPrintable(result.diagnostics.empty() ? QString() : result.diagnostics.front().message));
    QCOMPARE(result.settings.fontFamily, QStringLiteral("Iosevka"));
    QCOMPARE(result.settings.fontSize, 13.0);
    QCOMPARE(result.settings.scrollbackLines, 50000);
    QCOMPARE(result.settings.shell, QStringLiteral("fish"));
    QCOMPARE(result.settings.copyOnSelect, true);
    QCOMPARE(result.settings.restoreSession, false);
    QCOMPARE(Settings{}.restoreSession, true);
    QCOMPARE(result.settings.background, Rgba{0xFF000000});
    QCOMPARE(result.settings.selection, Rgba{0x40FFFFFF});
    QCOMPARE(result.settings.cursorBlink, false);
    QCOMPARE(result.settings.titleBar, false);
    QCOMPARE(result.settings.unfocusedDim, 0.3);
    QCOMPARE(result.settings.paneHeaders, false);
    QCOMPARE(result.settings.desktopNotifications, false);
    QCOMPARE(result.settings.interfaceScale, 1.25);
    QCOMPARE(result.settings.confirmTabClose, true);
    QCOMPARE(result.settings.tabBell, QStringLiteral("flash"));
    QCOMPARE(result.present.size(), std::size_t{15});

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

// toml++ 3.4.0 asserted (Debug) or hit a __builtin_assume (Release) when a
// table header's first character couldn't start a key; typing `[` on an
// empty line above existing settings is enough. It must be a plain error.
void TestConfig::tableHeaderWithoutKeyIsAnError()
{
    const QStringList inputs = {
        QStringLiteral("shell = \"x\"\n[\nfoo = 1\n"),
        QStringLiteral("[!colors]\n"),
        QStringLiteral("[ = 1\n"),
        QStringLiteral("[[#\n"),
        QString(QStringLiteral("[")) + QChar(u'\0'),
    };

    for (const QString& input : inputs) {
        const ParseResult result = parseSettings(input);
        QVERIFY2(result.hasErrors(), qPrintable(input));
        QVERIFY(result.settings == Settings{});
    }

    const ParseResult midFile = parseSettings(inputs.front());
    QCOMPARE(midFile.diagnostics.front().line, 2);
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

void TestConfig::choicesAreChecked()
{
    const ParseResult good = parseSettings(QStringLiteral("[background]\nanimation = \"drift\"\nopacity = 0.5\n"));
    QVERIFY(!good.hasErrors());
    QCOMPARE(good.settings.backgroundAnimation, QStringLiteral("drift"));

    // An unknown value is only a warning (a preset a later version dropped
    // must not make the file unusable): it is ignored, the rest applies. A
    // near miss suggests the value as a quick fix.
    const ParseResult typo = parseSettings(QStringLiteral("[background]\nanimation = \"plasm\"\nopacity = 0.5\n"));
    QVERIFY(!typo.hasErrors());
    QCOMPARE(typo.count(Severity::Warning), 1);
    const Diagnostic* warning = findDiagnostic(typo, Severity::Warning, 2);
    QVERIFY(warning != nullptr);
    QVERIFY(warning->message.contains(QStringLiteral("background.animation has no “plasm”")));
    QCOMPARE(warning->replacement, QStringLiteral("\"plasma\""));
    QCOMPARE(typo.settings.backgroundAnimation, QStringLiteral("off"));
    QCOMPARE(typo.settings.backgroundOpacity, 0.5);

    // Something unrelated lists the choices instead; case matters.
    const ParseResult unknown = parseSettings(QStringLiteral("[background]\nanimation = \"fireworks\"\n"));
    QVERIFY(!unknown.hasErrors());
    QCOMPARE(unknown.count(Severity::Warning), 1);
    QVERIFY(unknown.diagnostics.front().replacement.isEmpty());
    QVERIFY(unknown.diagnostics.front().message.contains(QStringLiteral("one of \"off\", \"plasma\", \"drift\", ")));
    QCOMPARE(parseSettings(QStringLiteral("[background]\nanimation = \"Drift\"\n")).count(Severity::Warning), 1);

    // The wrong type is still an error.
    QVERIFY(parseSettings(QStringLiteral("[background]\nanimation = 3\n")).hasErrors());

    // The reference documents the choices.
    QVERIFY(buildReference().text.contains(QStringLiteral("Accepts one of \"off\", \"plasma\", \"drift\", ")));
    QVERIFY(buildReference().text.contains(QStringLiteral("Accepts one of \"off\", \"flash\", \"sticky\".")));
    QCOMPARE(parseSettings(QStringLiteral("[tabs]\nbell = \"off\"\n")).settings.tabBell, QStringLiteral("off"));
    const ParseResult loud = parseSettings(QStringLiteral("[tabs]\nbell = \"loud\"\n"));
    QCOMPARE(loud.count(Severity::Warning), 1);
    QCOMPARE(loud.settings.tabBell, Settings{}.tabBell);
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

void TestConfig::colorThemes()
{
    // The default theme is the Settings color defaults, and every theme is
    // findable by name with a translucent selection.
    const Settings defaults;
    Settings themed = defaults;
    const ColorTheme* matute = findColorTheme(u"matute");
    QVERIFY(matute != nullptr);
    applyColorTheme(*matute, themed);
    QVERIFY(themed == defaults);
    QVERIFY(findColorTheme(u"nope") == nullptr);

    // Every theme: findable by its (unique, file-friendly) name, a valid
    // colors.theme value, a translucent selection, opaque colors, text that
    // stands out from the background, and a group whose themes are consecutive.
    QSet<QString> names;
    QStringList groups;
    const SettingSpec* spec = findSetting(u"colors", u"theme");
    QVERIFY(spec != nullptr);
    QCOMPARE(spec->choices.size(), matute::config::colorThemes().size());
    QVERIFY(matute::config::colorThemes().front().group.isEmpty());

    const auto luma = [](Rgba color) {
        return (0.2126 * ((color >> 16U) & 0xFFU)) + (0.7152 * ((color >> 8U) & 0xFFU)) + (0.0722 * (color & 0xFFU));
    };

    for (const ColorTheme& theme : matute::config::colorThemes()) {
        const QString name = theme.name;
        QCOMPARE(findColorTheme(name), &theme);
        QVERIFY2(!names.contains(name), qPrintable(name));
        names.insert(name);
        QVERIFY2(name == name.toLower() && !name.contains(QLatin1Char(' ')), qPrintable(name));
        QVERIFY2(std::ranges::find(spec->choices, theme.name) != spec->choices.end(), qPrintable(name));
        QVERIFY2(!theme.title.isEmpty(), qPrintable(name));
        QVERIFY2((theme.selection >> 24U) < 0xFFU, qPrintable(name));
        QVERIFY2((theme.selection >> 24U) > 0, qPrintable(name));
        QVERIFY2((theme.foreground >> 24U) == 0xFFU && (theme.background >> 24U) == 0xFFU && (theme.cursor >> 24U) == 0xFFU, qPrintable(name));
        QVERIFY2(std::abs(luma(theme.foreground) - luma(theme.background)) > 80, qPrintable(name));

        for (const Rgba color : theme.palette) {
            QVERIFY2((color >> 24U) == 0xFFU, qPrintable(name));
        }

        if (groups.isEmpty() || groups.back() != theme.group) {
            QVERIFY2(!groups.contains(theme.group), qPrintable(name));
            groups.append(theme.group);
        }
    }

    // A theme sets every color the file doesn't; the file's own win, and
    // one equal to the theme's is the removable one. Keys come sorted, so
    // "theme" is read after the colors and must still apply first.
    const ParseResult result = parseSettings(QStringLiteral("[colors]\nbackground = \"#000000\"\nforeground = \"#f8f8f2\"\ntheme = \"dracula\"\n"));
    const ColorTheme* dracula = findColorTheme(u"dracula");
    QVERIFY(dracula != nullptr);
    QVERIFY(!result.hasErrors());
    QCOMPARE(result.settings.colorTheme, QStringLiteral("dracula"));
    QCOMPARE(result.settings.background, Rgba{0xFF000000});
    QCOMPARE(result.settings.foreground, dracula->foreground);
    QCOMPARE(result.settings.cursor, dracula->cursor);
    QVERIFY(result.settings.palette == dracula->palette);
    QCOMPARE(result.count(Severity::Hint), 1);
    QVERIFY(result.diagnostics.front().message.contains(QStringLiteral("theme's")));
    QCOMPARE(result.diagnostics.front().line, 3);

    // The default theme by name is a plain same-as-default hint.
    const ParseResult same = parseSettings(QStringLiteral("[colors]\ntheme = \"matute\"\n"));
    QCOMPARE(same.count(Severity::Hint), 1);
    QVERIFY(same.settings == defaults);

    // An unknown theme is a warning with a suggestion, and the colors stay.
    const ParseResult typo = parseSettings(QStringLiteral("[colors]\ntheme = \"dracla\"\n"));
    QVERIFY(!typo.hasErrors());
    QCOMPARE(typo.count(Severity::Warning), 1);
    QCOMPARE(typo.diagnostics.front().replacement, QStringLiteral("\"dracula\""));
    QCOMPARE(typo.settings.background, defaults.background);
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
    QCOMPARE(reference.entries.size(), settingSpecs().size() + actionSpecs().size());

    for (const ReferenceEntry& entry : reference.entries) {
        QVERIFY(entry.firstLine <= entry.lastLine);
        QVERIFY(lines.at(entry.firstLine).startsWith(QLatin1Char('#')));

        // Either a setting or an action, never both.
        QCOMPARE(entry.spec == nullptr, entry.action.has_value());
        const QString key = entry.spec != nullptr ? QString(entry.spec->key) : QString(actionSpec(*entry.action).name);

        // The value's first line is "key = ..." for this entry.
        const QStringList covered = lines.mid(entry.firstLine, entry.lastLine - entry.firstLine + 1);

        const bool hasValue = std::ranges::any_of(covered, [&key](const QString& line) {
            return line.startsWith(key + QStringLiteral(" = "));
        });

        QVERIFY2(hasValue, qPrintable(key));
        QCOMPARE(reference.entryAt(entry.lastLine), &entry);
    }

    QVERIFY(reference.entryAt(0) == nullptr);
}

void TestConfig::actionCatalogue()
{
    // Every action once, each name unique, every default a usable key, and
    // no two defaults the same.
    QSet<int> actions;
    QSet<QString> names;
    QSet<int> keys;

    for (const ActionSpec& spec : actionSpecs()) {
        QVERIFY(!actions.contains(static_cast<int>(spec.action)));
        QVERIFY(!names.contains(spec.name));
        actions.insert(static_cast<int>(spec.action));
        names.insert(spec.name);
        QCOMPARE(&actionSpec(spec.action), &spec);
        QCOMPARE(findAction(QString(spec.name)), &spec);

        if (spec.defaultKey.isEmpty()) {
            continue;
        }

        const auto key = parseKey(QString(spec.defaultKey));
        QVERIFY2(key.has_value(), qPrintable(spec.name));
        QVERIFY2(unsuitableKey(*key).isEmpty(), qPrintable(spec.name));
        QVERIFY2(!withNeededShift(*key).has_value(), qPrintable(spec.name));
        QCOMPARE(formatKey(*key), QString(spec.defaultKey));
        QVERIFY2(!keys.contains(key->toCombined()), qPrintable(spec.name));
        keys.insert(key->toCombined());
    }

    QCOMPARE(actions.size(), kActionCount);
    QVERIFY(findAction(u"nope") == nullptr);
}

void TestConfig::keyParsing()
{
    const auto parsed = [](const char* text) {
        return parseKey(QString::fromLatin1(text));
    };

    const QKeyCombination ctrlShiftT(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_T);
    QCOMPARE(*parsed("ctrl+shift+t"), ctrlShiftT);
    QCOMPARE(*parsed(" Shift + CTRL + T "), ctrlShiftT);
    QCOMPARE(*parsed("control+shift+t"), ctrlShiftT);
    QCOMPARE(parsed("super+x")->keyboardModifiers(), Qt::KeyboardModifiers(Qt::MetaModifier));
    QCOMPARE(parsed("meta+x")->keyboardModifiers(), Qt::KeyboardModifiers(Qt::MetaModifier));
    QVERIFY(parsed("super+meta+x").error().contains(QStringLiteral("twice")));
    QCOMPARE(*parsed("f11"), QKeyCombination(Qt::NoModifier, Qt::Key_F11));
    QCOMPARE(*parsed("F24"), QKeyCombination(Qt::NoModifier, Qt::Key_F24));
    QCOMPARE(*parsed("shift+pgup"), QKeyCombination(Qt::ShiftModifier, Qt::Key_PageUp));
    QCOMPARE(*parsed("ctrl+="), QKeyCombination(Qt::ControlModifier, Qt::Key_Equal));
    QCOMPARE(*parsed("ctrl+shift+?"), QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_Question));
    QCOMPARE(*parsed("ctrl++"), QKeyCombination(Qt::ControlModifier, Qt::Key_Plus));
    QCOMPARE(*parsed("ctrl+plus"), QKeyCombination(Qt::ControlModifier, Qt::Key_Plus));
    QCOMPARE(*parsed("alt+enter"), QKeyCombination(Qt::AltModifier, Qt::Key_Return));
    QCOMPARE(*parsed("alt+return"), QKeyCombination(Qt::AltModifier, Qt::Key_Return));

    // Written back in one spelling; shown with names from menus.
    QCOMPARE(formatKey(*parsed("Shift+Ctrl+PgDn")), QStringLiteral("ctrl+shift+pagedown"));
    QCOMPARE(formatKey(*parsed("ctrl++")), QStringLiteral("ctrl+plus"));
    QCOMPARE(displayKey(*parsed("ctrl+alt+shift+super+pagedown")), QStringLiteral("Ctrl+Alt+Shift+Super+PgDn"));
    QCOMPARE(displayKeyCaps(*parsed("ctrl+shift+t")), (QStringList{QStringLiteral("Ctrl"), QStringLiteral("Shift"), QStringLiteral("T")}));

    // Mistakes say what is wrong, with a guess for a typo.
    QVERIFY(parsed("ctlr+t").error().contains(QStringLiteral("did you mean “ctrl”")));
    QVERIFY(parsed("ctrl+shift+pagdown").error().contains(QStringLiteral("did you mean “pagedown”")));
    QVERIFY(parsed("ctrl+").error().contains(QStringLiteral("no key")));
    QVERIFY(parsed("ctrl+shift").error().contains(QStringLiteral("only modifiers")));
    QVERIFY(parsed("t+ctrl").error().contains(QStringLiteral("goes last")));
    QVERIFY(parsed("ctrl+ctrl+t").error().contains(QStringLiteral("twice")));
    QVERIFY(parsed("ctrl++t").error().contains(QStringLiteral("empty part")));
    QVERIFY(!parsed("f25").has_value());
    QVERIFY(!parsed("f0").has_value());
    QVERIFY(!parsed("ctrl+é").has_value());
    QVERIFY(!parsed("").has_value());

    // Keys the terminal needs can't be shortcuts on their own.
    QVERIFY(!unsuitableKey(*parsed("a")).isEmpty());
    QVERIFY(!unsuitableKey(*parsed("shift+a")).isEmpty());
    QVERIFY(!unsuitableKey(*parsed("space")).isEmpty());
    QVERIFY(!unsuitableKey(*parsed("enter")).isEmpty());
    QVERIFY(!unsuitableKey(*parsed("left")).isEmpty());
    QVERIFY(unsuitableKey(*parsed("shift+left")).isEmpty());
    QVERIFY(unsuitableKey(*parsed("f2")).isEmpty());
    QVERIFY(unsuitableKey(*parsed("alt+a")).isEmpty());
    QVERIFY(unsuitableKey(*parsed("super+enter")).isEmpty());

    // "?" is typed with Shift on a US keyboard.
    QCOMPARE(withNeededShift(*parsed("ctrl+?")), std::optional(*parsed("ctrl+shift+?")));
    QVERIFY(!withNeededShift(*parsed("ctrl+/")).has_value());
}

void TestConfig::keyBindingsApply()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[keybindings]\n"
        "new-tab = \"f2\"\n"
        "split-left = [\"ctrl+alt+left\", \"ctrl+alt+h\"]\n"
        "copy = \"\"\n"
        "paste = []\n"
    ));

    QCOMPARE(result.count(Severity::Error), 0);
    QCOMPARE(result.count(Severity::Warning), 0);
    QCOMPARE(result.settings.keysFor(Action::NewTab), std::vector{QKeyCombination(Qt::NoModifier, Qt::Key_F2)});
    QCOMPARE(result.settings.keysFor(Action::SplitLeft).size(), std::size_t{2});
    QVERIFY(result.settings.keysFor(Action::Copy).empty());
    QVERIFY(result.settings.keysFor(Action::Paste).empty());
    QCOMPARE(result.settings.keysFor(Action::SplitRight), defaultKeys(Action::SplitRight));

    // The default written out changes nothing, with a hint.
    const ParseResult same = parseSettings(QStringLiteral("[keybindings]\nnew-tab = \"Ctrl+Shift+T\"\n"));
    QCOMPARE(same.count(Severity::Hint), 1);
    QVERIFY(same.settings == Settings{});

    // A key listed twice is a hint and counts once.
    const ParseResult twice = parseSettings(QStringLiteral("[keybindings]\nsplit-up = [\"f3\", \"F3\"]\n"));
    QCOMPARE(twice.count(Severity::Hint), 1);
    QCOMPARE(twice.settings.keysFor(Action::SplitUp).size(), std::size_t{1});
}

void TestConfig::keyBindingDiagnostics()
{
    // An unknown action: a warning with an in-place fix.
    const ParseResult typo = parseSettings(QStringLiteral("[keybindings]\nnew-tba = \"f2\"\n"));
    QCOMPARE(typo.count(Severity::Warning), 1);
    QCOMPARE(typo.diagnostics.front().replacement, QStringLiteral("new-tab"));
    QCOMPARE(typo.diagnostics.front().line, 2);
    QCOMPARE(typo.diagnostics.front().column, 1);

    // A bad key: an error on the string; the action keeps its default.
    const ParseResult bad = parseSettings(QStringLiteral("[keybindings]\nnew-tab = [\"f2\", \"ctrl+shift+tt\"]\n"));
    QCOMPARE(bad.count(Severity::Error), 1);
    QCOMPARE(bad.diagnostics.front().column, 18);
    QCOMPARE(bad.settings.keysFor(Action::NewTab), defaultKeys(Action::NewTab));

    // Wrong types and sizes.
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\nnew-tab = 5\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\nnew-tab = [5]\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\nnew-tab = [\"\"]\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("keybindings = 1\n")).hasErrors());
    QString many = QStringLiteral("[keybindings]\nsplit-up = [");

    for (int i = 1; i <= kMaxKeysPerAction + 1; ++i) {
        many += QStringLiteral("\"f%1\", ").arg(i);
    }

    QVERIFY(parseSettings(many + QStringLiteral("]\n")).hasErrors());

    // Keys the terminal needs.
    const ParseResult letter = parseSettings(QStringLiteral("[keybindings]\nnew-tab = \"shift+t\"\n"));
    QVERIFY(letter.hasErrors());
    QVERIFY(letter.diagnostics.front().message.contains(QStringLiteral("types text")));

    // A Shift symbol without Shift never fires: a warning with the fix.
    const ParseResult shift = parseSettings(QStringLiteral("[keybindings]\nshortcuts = \"ctrl+?\"\n"));
    QCOMPARE(shift.count(Severity::Warning), 1);
    QCOMPARE(shift.diagnostics.front().replacement, QStringLiteral("\"ctrl+shift+?\""));

    // A key another action has by default: an error, and the default stays
    // with its action.
    const ParseResult taken = parseSettings(QStringLiteral("[keybindings]\nsplit-left = \"ctrl+shift+t\"\n"));
    QCOMPARE(taken.count(Severity::Error), 1);
    QVERIFY(taken.diagnostics.front().message.contains(QStringLiteral("new-tab = \"\"")));
    QVERIFY(taken.settings.keysFor(Action::SplitLeft).empty());
    QCOMPARE(taken.settings.keysFor(Action::NewTab), defaultKeys(Action::NewTab));

    // ... which is fine once that action lets it go (a swap works too).
    const ParseResult freed = parseSettings(QStringLiteral("[keybindings]\nsplit-left = \"ctrl+shift+t\"\nnew-tab = \"\"\n"));
    QVERIFY(!freed.hasErrors());

    const ParseResult swapped = parseSettings(QStringLiteral("[keybindings]\ncopy = \"ctrl+shift+v\"\npaste = \"ctrl+shift+c\"\n"));
    QVERIFY(!swapped.hasErrors());
    QCOMPARE(swapped.settings.keysFor(Action::Copy), std::vector{QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_V)});

    // Two actions of the file on one key: both are errors and lose it.
    const ParseResult both = parseSettings(QStringLiteral("[keybindings]\nsplit-left = \"f2\"\nsplit-up = \"f2\"\n"));
    QCOMPARE(both.count(Severity::Error), 2);
    QVERIFY(both.settings.keysFor(Action::SplitLeft).empty());
    QVERIFY(both.settings.keysFor(Action::SplitUp).empty());
}

void TestConfig::insertKeyBindingUsesDefault()
{
    const auto empty = insertKeyBinding(QString(), Action::ClosePane);
    QVERIFY(empty);
    QCOMPARE(empty->text, QStringLiteral("[keybindings]\nclose-pane = \"ctrl+shift+w\"\n"));
    QCOMPARE(empty->text.mid(empty->position, 14), QStringLiteral("\"ctrl+shift+w\""));

    const auto unbound = insertKeyBinding(QStringLiteral("[keybindings]\nnew-tab = \"f2\"\n"), Action::SplitUp);
    QVERIFY(unbound);
    QCOMPARE(unbound->text, QStringLiteral("[keybindings]\nnew-tab = \"f2\"\nsplit-up = \"\"\n"));

    const auto existing = insertKeyBinding(QStringLiteral("[keybindings]\nnew-tab = \"f2\"\n"), Action::NewTab);
    QVERIFY(existing && !existing->inserted);

    // The reference notes the user's keys.
    Settings mine;
    mine.keyBindings[Action::NewTab] = {QKeyCombination(Qt::NoModifier, Qt::Key_F2)};
    QVERIFY(buildReference(&mine).text.contains(QStringLiteral("# Yours: \"f2\"")));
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

    // A chain of links reaches the real file; the links in between stay links.
    const QString outer = dir.filePath(QStringLiteral("outer.toml"));
    QVERIFY(QFile::link(link, outer));
    QVERIFY(writeConfigText(outer, QStringLiteral("[font]\nsize = 13\n")));
    QVERIFY(QFileInfo(outer).isSymLink());
    QVERIFY(QFileInfo(link).isSymLink());
    QCOMPARE(*readConfigText(path), QStringLiteral("[font]\nsize = 13\n"));
}

QTEST_GUILESS_MAIN(TestConfig)
#include "test_config.moc"
