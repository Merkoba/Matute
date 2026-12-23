// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "config/color_themes.h"
#include "config/combo.h"
#include "config/config_file.h"
#include "config/layout_edit.h"
#include "config/layouts.h"
#include "config/schema.h"
#include "config/settings.h"
#include "config/tab_symbols.h"
#include "ctl/layout_template.h"
#include "protocol/layout.h"

#include <QJsonArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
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
    void settingBelowASection();
    void wrongTypesAndRanges();
    void choicesAreChecked();
    void stringListsAreChecked();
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
    void insertAddsDottedLine();
    void insertUnderExistingTable();
    void insertIntoDottedTable();
    void insertBesideSubTables();
    void insertFindsExistingValue();
    void insertWithoutTrailingNewline();
    void insertRefusesBrokenOrInlineTables();
    void setReplacesOrInserts();
    void unsetRemovesTheSetting();

    // Layouts.
    void shapeParses();
    void shapeErrorsPointAtTheProblem();
    void shapeRatiosShareTheRest();
    void layoutsParseInFileOrder();
    void layoutDiagnostics();
    void layoutSubtabs();
    void layoutSubtabsStartInTheGroupDirectory();
    void tabSymbols();
    void customButtons();
    void shapeFormatsBack();
    void shapeEdits();
    void layoutFormatsAsToml();
    void layoutFromTabKeepsTheTab();
    void setLayoutsKeepsTheRest();
    void setLayoutsHandlesOddFiles();

    // Keybindings
    void actionCatalogue();
    void keyParsing();
    void keyBindingsApply();
    void keyBindingDiagnostics();
    void insertKeyBindingUsesDefault();
    void customShortcuts();
    void combos();
    void setKeyBindingsRewritesSection();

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

    // Missing: added with its full name, above the first section.
    const auto inserted = setSetting(QStringLiteral("[font]\nsize = 12\n"), *spec, settings);
    QVERIFY(inserted.has_value());
    QCOMPARE(*inserted, QStringLiteral("background.animation = \"plasma\"\n\n[font]\nsize = 12\n"));
    QVERIFY(!parseSettings(*inserted).hasErrors());
    QCOMPARE(parseSettings(*inserted).settings.backgroundAnimation, QStringLiteral("plasma"));

    // A file that doesn't parse is left alone.
    QVERIFY(!setSetting(QStringLiteral("[background\n"), *spec, settings).has_value());
}

void TestConfig::unsetRemovesTheSetting()
{
    const SettingSpec* buttons = findSetting(u"interface", u"buttons");
    const SettingSpec* animation = findSetting(u"background", u"animation");
    QVERIFY(buttons != nullptr && animation != nullptr);

    // A value over several lines goes with all of them; one of the blank
    // lines around it too, the rest stays.
    const QString list = QStringLiteral("interface.buttons = [\n    { icon = \"md-rocket\", action = \"new-tab\" },  # mine\n]  # done\n");
    const auto removed = unsetSetting(QStringLiteral("# mine\nfont.size = 13\n\n") + list + QStringLiteral("\n[layouts.dev]\nshape = \"a | b\"\n"), *buttons);
    QVERIFY(removed.has_value());
    QCOMPARE(*removed, QStringLiteral("# mine\nfont.size = 13\n\n[layouts.dev]\nshape = \"a | b\"\n"));
    QCOMPARE(parseSettings(*removed).settings.buttons, Settings{}.buttons);

    // Between other settings, at the end without a newline, and alone.
    const auto between = unsetSetting(QStringLiteral("font.size = 13\n") + list + QStringLiteral("cursor.blink = false\n"), *buttons);
    QCOMPARE(between.value_or(QString()), QStringLiteral("font.size = 13\ncursor.blink = false\n"));
    const auto last = unsetSetting(QStringLiteral("font.size = 13\ninterface.buttons = []"), *buttons);
    QCOMPARE(last.value_or(QString()), QStringLiteral("font.size = 13\n"));
    const auto alone = unsetSetting(list, *buttons);
    QVERIFY(alone.has_value() && alone->isEmpty());

    // Last after a blank line: no blank line is left trailing.
    const auto apart = unsetSetting(QStringLiteral("font.size = 13\n\n") + list, *buttons);
    QCOMPARE(apart.value_or(QString()), QStringLiteral("font.size = 13\n"));

    // Under its [table] header only the key's line goes.
    const auto section = unsetSetting(QStringLiteral("[background]\nanimation = \"drift\"  # nice\nspeed = 2\n"), *animation);
    QCOMPARE(section.value_or(QString()), QStringLiteral("[background]\nspeed = 2\n"));

    // A file that doesn't set it comes back as it is.
    const auto missing = unsetSetting(QStringLiteral("font.size = 13\n"), *buttons);
    QCOMPARE(missing.value_or(QString()), QStringLiteral("font.size = 13\n"));

    // Inside an inline table the line isn't the setting's alone; a file
    // that doesn't parse is left alone.
    QVERIFY(!unsetSetting(QStringLiteral("background = { animation = \"drift\", speed = 2 }\n"), *animation).has_value());
    QVERIFY(!unsetSetting(QStringLiteral("[background\n"), *animation).has_value());

    // A list written as [[sections]] has no line of its own to take out or
    // to rewrite: neither touches the file.
    const QString sections = QStringLiteral("[[interface.buttons]]\nicon = \"md-rocket\"\naction = \"new-tab\"\n\n[[interface.buttons]]\nicon = \"md-cog\"\naction = \"settings\"\n");
    QVERIFY(!unsetSetting(sections, *buttons).has_value());
    QVERIFY(!setSetting(sections, *buttons, Settings{}).has_value());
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
        "color = \"teal\"\n"
        "icon = \"rocket\"\n"
        "background = \"kaleido\"\n"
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
    QCOMPARE(alpha.color, QStringLiteral("teal"));
    QCOMPARE(matute::ctl::tabCreateParams(alpha).value(QLatin1String("color")).toString(), QStringLiteral("teal"));
    QVERIFY(!matute::ctl::tabCreateParams(result.settings.layouts.at(0)).contains(QLatin1String("color")));
    QCOMPARE(alpha.background, QStringLiteral("kaleido"));
    QCOMPARE(matute::ctl::tabCreateParams(alpha).value(QLatin1String("background")).toString(), QStringLiteral("kaleido"));
    QVERIFY(!matute::ctl::tabCreateParams(result.settings.layouts.at(0)).contains(QLatin1String("background")));

    // The icon stays as written; tab.create gets the glyph itself.
    QCOMPARE(alpha.icon, QStringLiteral("rocket"));
    QCOMPARE(matute::ctl::tabCreateParams(alpha).value(QLatin1String("icon")).toString(), QStringLiteral("\U000F0463"));
    QVERIFY(!matute::ctl::tabCreateParams(result.settings.layouts.at(0)).contains(QLatin1String("icon")));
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
    QCOMPARE(shortenHome(QDir::homePath()), QStringLiteral("~"));
    QCOMPARE(shortenHome(QDir::homePath() + QStringLiteral("/code")), QStringLiteral("~/code"));
    QCOMPARE(shortenHome(QDir::homePath() + QStringLiteral("code")), QDir::homePath() + QStringLiteral("code"));
    QCOMPARE(shortenHome(QStringLiteral("/tmp")), QStringLiteral("/tmp"));
}

namespace {

ShapeNode shapeOf(const QString& text)
{
    return parseShape(text).value_or(ShapeNode{});
}

// A layout as the Layouts window hands it over: an id and a shape.
LayoutDefinition makeLayout(const QString& id, const QString& shape)
{
    LayoutDefinition layout;
    layout.id = id;
    layout.shapeText = shape;
    layout.shape = shapeOf(shape);
    return layout;
}

} // namespace

void TestConfig::shapeFormatsBack()
{
    const std::array texts = {
        QStringLiteral("a"),
        QStringLiteral("_"),
        QStringLiteral("a | b"),
        QStringLiteral("editor:60 / (shell | logs)"),
        QStringLiteral("(a / b):30 | c | (d / (e | f:25))"),
        QStringLiteral("a:33.3 | b:33.3 | c:33.4"),
    };

    for (const QString& text : texts) {
        const auto shape = parseShape(text);
        QVERIFY2(shape.has_value(), qPrintable(text));
        QCOMPARE(formatShape(*shape), text);
    }

    // Spacing and a "%" don't survive; the tree does.
    QCOMPARE(formatShape(shapeOf(QStringLiteral(" a|( b/c ):40% "))), QStringLiteral("a | (b / c):40"));
    QCOMPARE(shapeOf(formatShape(shapeOf(QStringLiteral("a|(b/c):40")))), shapeOf(QStringLiteral("a|(b/c):40")));

    // Paths: panes in reading order, groups by their member indexes.
    const ShapeNode shape = shapeOf(QStringLiteral("a | (b / c)"));
    const std::vector<ShapePath> paths = shapePanePaths(shape);
    QCOMPARE(paths.size(), std::size_t{3});
    QCOMPARE(paths.at(2), (ShapePath{1, 1}));
    QCOMPARE(shapeNodeAt(shape, {1, 1})->name, QStringLiteral("c"));
    QVERIFY(!shapeNodeAt(shape, {1})->isPane());
    QVERIFY(shapeNodeAt(shape, {2}) == nullptr);
    QVERIFY(shapeNodeAt(shape, {0, 0}) == nullptr);
}

void TestConfig::shapeEdits()
{
    // The only pane becomes a group of two; the same direction again adds a
    // sibling, the other direction a group in the pane's place.
    ShapeNode shape = shapeOf(QStringLiteral("a"));
    QCOMPARE(splitShapePane(shape, {}, ShapeNode::Kind::SideBySide), (ShapePath{1}));
    QCOMPARE(formatShape(shape), QStringLiteral("a | _"));
    QCOMPARE(splitShapePane(shape, {0}, ShapeNode::Kind::SideBySide), (ShapePath{1}));
    QCOMPARE(formatShape(shape), QStringLiteral("a | _ | _"));
    QCOMPARE(splitShapePane(shape, {2}, ShapeNode::Kind::Stacked), (ShapePath{2, 1}));
    QCOMPARE(formatShape(shape), QStringLiteral("a | _ | (_ / _)"));
    QVERIFY(parseShape(formatShape(shape)).has_value());

    // A sized pane shares its size with the new sibling, or hands it to the
    // group that takes its place.
    shape = shapeOf(QStringLiteral("a:60 | b"));
    splitShapePane(shape, {0}, ShapeNode::Kind::SideBySide);
    QCOMPARE(formatShape(shape), QStringLiteral("a:30 | _:30 | b"));
    splitShapePane(shape, {2}, ShapeNode::Kind::SideBySide);
    QCOMPARE(formatShape(shape), QStringLiteral("a:30 | _:30 | b | _"));
    shape = shapeOf(QStringLiteral("a:60 | b"));
    QCOMPARE(splitShapePane(shape, {0}, ShapeNode::Kind::Stacked), (ShapePath{0, 1}));
    QCOMPARE(formatShape(shape), QStringLiteral("(a / _):60 | b"));

    // Removing: a group of one gives way to its member (and its size).
    shape = shapeOf(QStringLiteral("a | (b / c)"));
    QCOMPARE(removeShapePane(shape, {1, 0}), (ShapePath{1}));
    QCOMPARE(formatShape(shape), QStringLiteral("a | c"));
    shape = shapeOf(QStringLiteral("(a / b):40 | c"));
    QCOMPARE(removeShapePane(shape, {0, 1}), (ShapePath{0}));
    QCOMPARE(formatShape(shape), QStringLiteral("a:40 | c"));

    // Sizes that no longer add up to 100 are rescaled; an unsized member
    // just takes the room.
    shape = shapeOf(QStringLiteral("a:50 | b:30 | c:20"));
    QCOMPARE(removeShapePane(shape, {1}), (ShapePath{1}));
    QCOMPARE(formatShape(shape), QStringLiteral("a:71 | c:29"));
    shape = shapeOf(QStringLiteral("a:60 | b | c"));
    QCOMPARE(removeShapePane(shape, {2}), (ShapePath{1}));
    QCOMPARE(formatShape(shape), QStringLiteral("a:60 | b"));

    // The selection lands on a pane, also when a group took the place.
    shape = shapeOf(QStringLiteral("a | (b / c) | d"));
    QCOMPARE(removeShapePane(shape, {0}), (ShapePath{0, 0}));

    // The last pane stays.
    shape = shapeOf(QStringLiteral("a"));
    QCOMPARE(removeShapePane(shape, {}), ShapePath{});
    QCOMPARE(formatShape(shape), QStringLiteral("a"));

    // Whole percents that add up to 100.
    shape = shapeOf(QStringLiteral("a | b | c"));
    const std::array thirds = {1.0, 1.0, 1.0};
    setShapeSizes(shape, thirds);
    QCOMPARE(formatShape(shape), QStringLiteral("a:34 | b:33 | c:33"));
    QVERIFY(parseShape(formatShape(shape)).has_value());
    const std::array uneven = {0.001, 0.999, 1.0};
    setShapeSizes(shape, uneven);
    QVERIFY(parseShape(formatShape(shape)).has_value());

    QCOMPARE(uniquePaneName(shapeOf(QStringLiteral("a | b")), QStringLiteral("pane")), QStringLiteral("pane"));
    QCOMPARE(uniquePaneName(shapeOf(QStringLiteral("pane | pane2 | _")), QStringLiteral("pane")), QStringLiteral("pane3"));
}

// A tab saved as a layout: its splits and sizes as a shape, panes named
// after their programs, directories relative to home, the focus, and the
// tab's own name, color and icon. What comes out opens the same tree again.
void TestConfig::layoutFromTabKeepsTheTab()
{
    using matute::ctl::TabPane;
    using namespace matute::protocol;

    // nvim:70 | (shell / shell) with the second shell focused.
    TabLayout tab;
    tab.name = QStringLiteral("My Project");
    tab.customName = true;
    tab.color = QStringLiteral("teal");
    tab.icon = QStringLiteral("M");
    tab.background = QStringLiteral("mist");
    tab.root = LayoutNode::leaf(1);
    QVERIFY(splitPane(tab.root, 1, 2, Orientation::Horizontal, 100));
    QVERIFY(splitPane(tab.root, 2, 3, Orientation::Vertical, 101));
    QVERIFY(setRatios(tab.root, 100, {0.7, 0.3}));
    tab.focusedPane = 3;
    const QString home = QDir::homePath();

    const std::map<PaneId, TabPane> panes = {
        {1, TabPane{.name = QStringLiteral("nvim"), .cwd = home + QStringLiteral("/code/app")}},
        {2, TabPane{.name = QString(), .cwd = QStringLiteral("/var/log")}},
        {3, TabPane{.name = QStringLiteral("My Tool!"), .cwd = home + QStringLiteral("/code")}},
    };

    const auto layout = matute::ctl::layoutFromTab(tab, panes);
    QVERIFY(layout.has_value());
    QCOMPARE(layout->shapeText, QStringLiteral("nvim:70 | (shell / mytool):30"));
    QCOMPARE(layout->name, QStringLiteral("My Project"));
    QCOMPARE(layout->color, QStringLiteral("teal"));
    QCOMPARE(layout->icon, QStringLiteral("M"));
    QCOMPARE(layout->background, QStringLiteral("mist"));
    QVERIFY(layout->id.isEmpty());

    // The focused pane's directory is the layout's; the others keep theirs.
    QCOMPARE(layout->cwd, QStringLiteral("~/code"));
    QCOMPARE(layout->focus, QStringLiteral("mytool"));
    QCOMPARE(layout->panes.size(), std::size_t{2});
    QCOMPARE(layout->panes.at(QStringLiteral("nvim")).cwd, QStringLiteral("~/code/app"));
    QCOMPARE(layout->panes.at(QStringLiteral("shell")).cwd, QStringLiteral("/var/log"));
    QVERIFY(layout->panes.at(QStringLiteral("nvim")).command.isEmpty());

    // It is a layout the file takes, and it builds the same split tree.
    const matute::protocol::LayoutTemplate built = matute::ctl::layoutTemplate(*layout);
    QCOMPARE(built.orientation, Orientation::Horizontal);
    QCOMPARE(built.children.size(), std::size_t{2});
    QVERIFY(std::abs(built.ratios.at(0) - 0.7) < 1e-9);
    QCOMPARE(built.children.at(1).orientation, Orientation::Vertical);
    QVERIFY(built.children.at(1).children.at(1).focus);

    // One pane, automatic name, same programs: no sizes, no focus, numbered names.
    TabLayout plain;
    plain.name = QStringLiteral("code");
    plain.root = LayoutNode::leaf(1);
    QVERIFY(splitPane(plain.root, 1, 2, Orientation::Vertical, 100));
    plain.focusedPane = 1;
    const auto second = matute::ctl::layoutFromTab(plain, {});
    QVERIFY(second.has_value());
    QCOMPARE(second->shapeText, QStringLiteral("shell / shell2"));
    QVERIFY(second->name.isEmpty() && second->focus.isEmpty() && second->cwd.isEmpty() && second->panes.empty());

    // More panes than a layout holds: an error instead.
    TabLayout wide;
    wide.root = LayoutNode::leaf(1);

    for (PaneId pane = 2; pane <= static_cast<PaneId>(kMaxLayoutPanes) + 1; ++pane) {
        QVERIFY(splitPane(wide.root, pane - 1, pane, Orientation::Horizontal, 100 + pane));
    }

    wide.focusedPane = 1;
    QVERIFY(!matute::ctl::layoutFromTab(wide, {}).has_value());
}

void TestConfig::layoutFormatsAsToml()
{
    LayoutDefinition layout = makeLayout(QStringLiteral("dev"), QStringLiteral("editor:60 | (shell / logs)"));
    layout.name = QStringLiteral("Dev");
    layout.color = QStringLiteral("blue");
    layout.icon = QStringLiteral("md-rocket");
    layout.background = QStringLiteral("ink");
    layout.cwd = QStringLiteral("~/code");
    layout.focus = QStringLiteral("shell");
    layout.panes[QStringLiteral("editor")] = LayoutPane{.command = QStringLiteral("nvim \"a b\""), .exec = false, .hold = false, .cwd = {}};
    layout.panes[QStringLiteral("logs")] = LayoutPane{.command = QStringLiteral("cd log\ntail -f dev.log"), .exec = true, .hold = true, .cwd = QStringLiteral("log")};

    // Left out: a pane the shape doesn't have, and one that sets nothing.
    layout.panes[QStringLiteral("gone")] = LayoutPane{.command = QStringLiteral("x"), .exec = false, .hold = false, .cwd = {}};
    layout.panes[QStringLiteral("shell")] = LayoutPane{};

    const QString text = formatLayout(layout);

    QCOMPARE(
        text,
        QStringLiteral(
            "[layouts.dev]\n"
            "shape = \"editor:60 | (shell / logs)\"\n"
            "name = \"Dev\"\n"
            "color = \"blue\"\n"
            "icon = \"md-rocket\"\n"
            "background = \"ink\"\n"
            "cwd = \"~/code\"\n"
            "focus = \"shell\"\n"
            "\n"
            "[layouts.dev.panes]\n"
            "editor = { command = \"nvim \\\"a b\\\"\" }\n"
            "logs = { command = [\"cd log\", \"tail -f dev.log\"], cwd = \"log\", exec = true, hold = true }"
        )
    );

    const ParseResult parsed = parseSettings(text + QLatin1Char('\n'));
    QVERIFY(parsed.diagnostics.empty());
    QCOMPARE(parsed.settings.layouts.size(), std::size_t{1});
    QVERIFY(normalizedLayout(parsed.settings.layouts.front()) == normalizedLayout(layout));

    // Nothing optional: just the shape.
    QCOMPARE(formatLayout(makeLayout(QStringLiteral("two"), QStringLiteral("_ | _"))), QStringLiteral("[layouts.two]\nshape = \"_ | _\""));

    // Names that aren't bare TOML keys are quoted.
    LayoutDefinition odd = makeLayout(QStringLiteral("my layout"), QStringLiteral("café | b"));
    odd.panes[QStringLiteral("café")] = LayoutPane{.command = QStringLiteral("ls"), .exec = false, .hold = false, .cwd = {}};
    const ParseResult oddParsed = parseSettings(formatLayout(odd) + QLatin1Char('\n'));
    QVERIFY(oddParsed.diagnostics.empty());
    QCOMPARE(oddParsed.settings.layouts.front().id, QStringLiteral("my layout"));
    QCOMPARE(oddParsed.settings.layouts.front().panes.at(QStringLiteral("café")).command, QStringLiteral("ls"));

    // What the file wouldn't mean is dropped: exec without a command, hold
    // without exec, the focus on a pane that isn't there.
    LayoutDefinition loose = makeLayout(QStringLiteral("x"), QStringLiteral("a | b"));
    loose.focus = QStringLiteral("c");
    loose.panes[QStringLiteral("a")] = LayoutPane{.command = {}, .exec = true, .hold = true, .cwd = {}};
    loose.panes[QStringLiteral("b")] = LayoutPane{.command = QStringLiteral("top"), .exec = false, .hold = true, .cwd = {}};
    const LayoutDefinition clean = normalizedLayout(loose);
    QVERIFY(clean.focus.isEmpty());
    QVERIFY(!clean.panes.contains(QStringLiteral("a")));
    QVERIFY(!clean.panes.at(QStringLiteral("b")).hold);
}

void TestConfig::setLayoutsKeepsTheRest()
{
    const QString text = QStringLiteral(
        "# top\n"
        "[font]\n"
        "size = 13\n"
        "\n"
        "# my dev layout\n"
        "[layouts.dev]\n"
        "shape = \"a | b\"  # two\n"
        "\n"
        "[layouts.dev.panes]\n"
        "a = { command = \"vim\" }\n"
        "\n"
        "[layouts.logs]\n"
        "shape = \"x / y\"\n"
        "\n"
        "[terminal]\n"
        "scrollback-lines = 5000\n"
    );

    const std::vector<LayoutDefinition> layouts = parseSettings(text).settings.layouts;
    QCOMPARE(layouts.size(), std::size_t{2});

    // Nothing changed: nothing is rewritten.
    QCOMPARE(setLayouts(text, layouts).value_or(QString()), text);

    // One changed: its section is written anew, the other keeps its
    // comments, and the settings around them stay.
    std::vector<LayoutDefinition> changed = layouts;
    changed.at(1) = makeLayout(QStringLiteral("logs"), QStringLiteral("x | y"));

    QCOMPARE(
        setLayouts(text, changed).value_or(QString()),
        QStringLiteral(
            "# top\n"
            "[font]\n"
            "size = 13\n"
            "\n"
            "# my dev layout\n"
            "[layouts.dev]\n"
            "shape = \"a | b\"  # two\n"
            "\n"
            "[layouts.dev.panes]\n"
            "a = { command = \"vim\" }\n"
            "\n"
            "[layouts.logs]\n"
            "shape = \"x | y\"\n"
            "\n"
            "[terminal]\n"
            "scrollback-lines = 5000\n"
        )
    );

    // One removed: its sections go, with the comment right above them.
    QCOMPARE(
        setLayouts(text, {layouts.at(1)}).value_or(QString()),
        QStringLiteral(
            "# top\n"
            "[font]\n"
            "size = 13\n"
            "\n"
            "[layouts.logs]\n"
            "shape = \"x / y\"\n"
            "\n"
            "[terminal]\n"
            "scrollback-lines = 5000\n"
        )
    );

    QCOMPARE(setLayouts(text, {}).value_or(QString()), QStringLiteral("# top\n[font]\nsize = 13\n\n[terminal]\nscrollback-lines = 5000\n"));

    // Reordered: each keeps its own text.
    QCOMPARE(
        setLayouts(text, {layouts.at(1), layouts.at(0)}).value_or(QString()),
        QStringLiteral(
            "# top\n"
            "[font]\n"
            "size = 13\n"
            "\n"
            "[layouts.logs]\n"
            "shape = \"x / y\"\n"
            "\n"
            "# my dev layout\n"
            "[layouts.dev]\n"
            "shape = \"a | b\"  # two\n"
            "\n"
            "[layouts.dev.panes]\n"
            "a = { command = \"vim\" }\n"
            "\n"
            "[terminal]\n"
            "scrollback-lines = 5000\n"
        )
    );

    // Renamed and added ones are written anew, in the order given.
    std::vector<LayoutDefinition> renamed = layouts;
    renamed.at(0).id = QStringLiteral("work");
    renamed.push_back(makeLayout(QStringLiteral("three"), QStringLiteral("_ | _ | _")));
    const auto rewritten = setLayouts(text, renamed);
    QVERIFY(rewritten.has_value());
    const ParseResult parsed = parseSettings(*rewritten);
    QVERIFY(!parsed.hasErrors());
    QCOMPARE(parsed.settings.layouts.size(), std::size_t{3});
    QCOMPARE(parsed.settings.layouts.at(0).id, QStringLiteral("work"));
    QCOMPARE(parsed.settings.layouts.at(0).panes.at(QStringLiteral("a")).command, QStringLiteral("vim"));
    QCOMPARE(parsed.settings.layouts.at(2).id, QStringLiteral("three"));
    QCOMPARE(parsed.settings.fontSize, 13.0);
    QVERIFY(!rewritten->contains(QStringLiteral("[layouts.dev")));
    QVERIFY(rewritten->contains(QStringLiteral("[layouts.logs]\nshape = \"x / y\"\n")));

    // A file without layouts gets them at the end; an empty one starts with them.
    QCOMPARE(
        setLayouts(QStringLiteral("[font]\nsize = 13"), {makeLayout(QStringLiteral("dev"), QStringLiteral("a | b"))}).value_or(QString()),
        QStringLiteral("[font]\nsize = 13\n\n[layouts.dev]\nshape = \"a | b\"\n")
    );

    QCOMPARE(setLayouts(QString(), {makeLayout(QStringLiteral("dev"), QStringLiteral("_"))}).value_or(QString()), QStringLiteral("[layouts.dev]\nshape = \"_\"\n"));
    QCOMPARE(setLayouts(QString(), {}).value_or(QStringLiteral("?")), QString());
    const auto onTemplate = setLayouts(newFileTemplate(), {makeLayout(QStringLiteral("dev"), QStringLiteral("a | b"))});
    QVERIFY(onTemplate.has_value());
    QVERIFY(onTemplate->startsWith(newFileTemplate()));
    QVERIFY(onTemplate->endsWith(QStringLiteral("\n\n[layouts.dev]\nshape = \"a | b\"\n")));
}

void TestConfig::setLayoutsHandlesOddFiles()
{
    // A layout's sections apart from each other, its panes before its own
    // header: gathered where the first one was, the rest untouched.
    const QString scattered = QStringLiteral(
        "[layouts.dev.panes]\n"
        "a = { command = \"vim\" }\n"
        "\n"
        "[font]\n"
        "size = 13\n"
        "\n"
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
    );

    std::vector<LayoutDefinition> layouts = parseSettings(scattered).settings.layouts;
    QCOMPARE(layouts.size(), std::size_t{1});
    const auto same = setLayouts(scattered, layouts);
    QVERIFY2(same.has_value(), qPrintable(same.error_or(QString())));
    QVERIFY(parseSettings(*same).settings.layouts == layouts);
    QCOMPARE(parseSettings(*same).settings.fontSize, 13.0);
    layouts.front().name = QStringLiteral("Dev");
    const auto named = setLayouts(scattered, layouts);
    QVERIFY2(named.has_value(), qPrintable(named.error_or(QString())));
    QCOMPARE(parseSettings(*named).settings.layouts.front().name, QStringLiteral("Dev"));
    QCOMPARE(parseSettings(*named).settings.layouts.front().panes.at(QStringLiteral("a")).command, QStringLiteral("vim"));
    QVERIFY(named->contains(QStringLiteral("[font]\nsize = 13\n")));

    // Table lookalikes inside a multi-line string are not headers.
    const QString tricky = QStringLiteral(
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
        "\n"
        "[layouts.dev.panes.a]\n"
        "command = \"\"\"\n"
        "echo one\n"
        "[layouts.fake]\n"
        "\"\"\"\n"
        "\n"
        "[font]\n"
        "size = 13\n"
    );

    const auto removed = setLayouts(tricky, {});
    QVERIFY2(removed.has_value(), qPrintable(removed.error_or(QString())));
    QCOMPARE(*removed, QStringLiteral("[font]\nsize = 13\n"));

    // Loose comments after a layout's values (settings commented out at the
    // end of the file) aren't the layout's: they survive its rewrite and
    // its removal.
    const QString trailing = QStringLiteral(
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
        "# two panes\n"
        "\n"
        "# [font]\n"
        "# size = 12\n"
    );

    QCOMPARE(setLayouts(trailing, parseSettings(trailing).settings.layouts).value_or(QString()), trailing);

    QCOMPARE(
        setLayouts(trailing, {makeLayout(QStringLiteral("dev"), QStringLiteral("a / b"))}).value_or(QString()),
        QStringLiteral("[layouts.dev]\nshape = \"a / b\"\n\n# [font]\n# size = 12\n")
    );

    QCOMPARE(setLayouts(trailing, {}).value_or(QString()), QStringLiteral("# [font]\n# size = 12\n"));

    // Layouts that aren't [layouts.name] sections can't be replaced.
    const std::vector<LayoutDefinition> one = {makeLayout(QStringLiteral("dev"), QStringLiteral("a | b"))};
    const auto inlineTable = setLayouts(QStringLiteral("[layouts]\ndev = { shape = \"a | b\" }\n"), one);
    QVERIFY(!inlineTable.has_value());
    QVERIFY(inlineTable.error().contains(QStringLiteral("inline table")));
    QVERIFY(!setLayouts(QStringLiteral("[layouts]\ndev.shape = \"a | b\"\n"), one).has_value());
    QVERIFY(!setLayouts(QStringLiteral("layouts.dev.shape = \"a | b\"\n"), one).has_value());

    // Neither can a file with errors, nor layouts that wouldn't parse.
    QVERIFY(!setLayouts(QStringLiteral("[font]\nsize = \"huge\"\n"), one).has_value());
    QVERIFY(!setLayouts(QString(), {makeLayout(QString(), QStringLiteral("a"))}).has_value());
    QVERIFY(!setLayouts(QString(), {one.front(), one.front()}).has_value());
    LayoutDefinition broken = one.front();
    broken.shapeText = QStringLiteral("a | (b");
    const auto refused = setLayouts(QString(), {broken});
    QVERIFY(!refused.has_value());
    QVERIFY(refused.error().contains(QStringLiteral("never closed")));
}

void TestConfig::customButtons()
{
    using Kind = ButtonDefinition::Kind;

    const QString text = QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"md-rocket\", action = \"split-right\" },\n"
        "    { icon = \"D\", layout = \"dev\" },\n"
        "    { icon = \"fa-play\", run = \"make test\" },\n"
        "    { icon = \"N\", run = \"nano \", enter = false },\n"
        "]\n"
        "\n"
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
    );

    // Without the setting: Go Back, New Tab, New Subtab and the two splits,
    // each an action with an icon the bundled font has.
    const Settings defaults;
    QCOMPARE(defaults.buttons.size(), std::size_t{5});
    QCOMPARE(defaults.buttons.front().command, QStringLiteral("go-back"));
    QCOMPARE(defaults.buttons.back().command, QStringLiteral("split-right"));

    for (const ButtonDefinition& button : defaults.buttons) {
        QVERIFY(button.kind == Kind::Action && findAction(button.command) != nullptr);
        QVERIFY(parseTabSymbol(button.icon).has_value());
    }

    QCOMPARE(parseSettings(QStringLiteral("interface.buttons = []\n")).settings.buttons.size(), std::size_t{0});

    // The three kinds, in the file's order; enter = false on a typed command.
    const ParseResult result = parseSettings(text);
    QVERIFY(result.diagnostics.empty());

    const std::vector<ButtonDefinition> expected = {
        ButtonDefinition{.icon = QStringLiteral("md-rocket"), .kind = Kind::Action, .command = QStringLiteral("split-right"), .enter = true},
        ButtonDefinition{.icon = QStringLiteral("D"), .kind = Kind::Layout, .command = QStringLiteral("dev"), .enter = true},
        ButtonDefinition{.icon = QStringLiteral("fa-play"), .kind = Kind::Run, .command = QStringLiteral("make test"), .enter = true},
        ButtonDefinition{.icon = QStringLiteral("N"), .kind = Kind::Run, .command = QStringLiteral("nano "), .enter = false},
    };

    QCOMPARE(result.settings.buttons, expected);

    // formatButtons writes what parses back; an empty list is "[]".
    QCOMPARE(formatButtons({}), QStringLiteral("[]"));
    const SettingSpec* spec = findSetting(u"interface", u"buttons");
    QVERIFY(spec != nullptr);
    QCOMPARE(formatValue(*spec, result.settings), text.section(QStringLiteral(" = "), 1).section(QStringLiteral("\n\n"), 0, 0));

    // setSetting replaces the list in place (the Buttons window's Save) and
    // adds it to a file without one.
    Settings changed = result.settings;
    changed.buttons.erase(changed.buttons.begin());
    changed.buttons.at(1).command = QStringLiteral("echo \"hi\"");
    const auto replaced = setSetting(text, *spec, changed);
    QVERIFY(replaced);
    QVERIFY(replaced->endsWith(QStringLiteral("[layouts.dev]\nshape = \"a | b\"\n")));
    QCOMPARE(parseSettings(*replaced).settings.buttons, changed.buttons);
    // (That file has no layouts, so the layout button stays out of it.)
    std::erase_if(changed.buttons, [](const ButtonDefinition& button) {
        return button.kind == Kind::Layout;
    });

    const auto added = setSetting(QStringLiteral("font.size = 13\n"), *spec, changed);
    QVERIFY(added);
    QCOMPARE(parseSettings(*added).settings.buttons, changed.buttons);

    // middle = { ... }: what a middle click runs, written back as it reads.
    // The default splits split the other way.
    QCOMPARE(defaults.buttons.back().middle, (ButtonCommand{.kind = Kind::Action, .command = QStringLiteral("split-left"), .enter = true}));
    QVERIFY(!defaults.buttons.front().middle.has_value());

    const QString withMiddle = QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"N\", action = \"find\", middle = { run = \"ls \", enter = false } },\n"
        "    { icon = \"M\", run = \"make\", middle = { layout = \"nope\" } },\n"
        "    { icon = \"O\", run = \"make\", middle = { action = \"fnid\" } },\n"
        "    { icon = \"P\", run = \"make\", middle = { } },\n"
        "]\n"
    );

    const ParseResult middles = parseSettings(withMiddle);
    QVERIFY(!middles.hasErrors());
    QCOMPARE(middles.settings.buttons.size(), std::size_t{4});
    QCOMPARE(middles.settings.buttons.front().middle, (ButtonCommand{.kind = Kind::Run, .command = QStringLiteral("ls "), .enter = false}));

    // A middle click that can't work is ignored with a warning; its button stays.
    QCOMPARE(middles.count(Severity::Warning), 3);
    QVERIFY(!middles.settings.buttons.at(1).middle && !middles.settings.buttons.at(2).middle && !middles.settings.buttons.at(3).middle);
    QVERIFY(formatValue(*spec, middles.settings).contains(QStringLiteral("{ icon = \"N\", action = \"find\", middle = { run = \"ls \", enter = false } },")));
    QCOMPARE(parseSettings(QStringLiteral("interface.buttons = ") + formatValue(*spec, middles.settings)).settings.buttons, middles.settings.buttons);
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = [{ icon = \"N\", run = \"ls\", middle = \"find\" }]\n")).hasErrors());

    // An action completes inside middle = { too.
    const QString middleTyping = QStringLiteral("interface.buttons = [\n    { icon = \"a\", run = \"ls\", middle = { action = \"spl");
    QVERIFY(buttonCompletionAt(middleTyping, middleTyping.size()).has_value());

    // enter is true or false, and only a run button keeps a false.
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = [{ icon = \"N\", run = \"ls\", enter = 1 }]\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = [{ icon = \"N\", action = \"find\", enter = false }]\n")).settings.buttons.front().enter);

    // tabSymbolText: parseTabSymbol's value without its error.
    QCOMPARE(tabSymbolText(u"md-rocket"), parseTabSymbol(u"md-rocket").value());
    QCOMPARE(tabSymbolText(u"J"), QStringLiteral("J"));
    QVERIFY(!tabSymbolText(u"md-rokcet").has_value() && !tabSymbolText(u"").has_value());

    // A button that can't work is ignored with a warning; the others stay.
    const ParseResult partly = parseSettings(QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"md-rocket\", action = \"split-rigth\" },\n"
        "    { action = \"split-right\" },\n"
        "    { icon = \"md-rocket\" },\n"
        "    { icon = \"md-rocket\", layout = \"nope\" },\n"
        "    { icon = \"md-no-such-glyph-at-all\", run = \"ls\" },\n"
        "    { icon = \"md-rocket\", run = \"ls\" },\n"
        "]\n"
    ));

    QVERIFY(!partly.hasErrors());
    QCOMPARE(partly.count(Severity::Warning), 5);
    QCOMPARE(partly.settings.buttons.size(), std::size_t{1});
    QCOMPARE(partly.settings.buttons.front().command, QStringLiteral("ls"));
    QCOMPARE(partly.diagnostics.front().line, 2);
    QCOMPARE(partly.diagnostics.front().replacement, QStringLiteral("\"split-right\""));

    // Wrong types are errors, and so are too many buttons.
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = \"md-rocket\"\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = [\"md-rocket\"]\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = [{ icon = 1, run = \"ls\" }]\n")).hasErrors());
    QString many = QStringLiteral("interface.buttons = [\n");

    for (int i = 0; i <= kMaxButtons; ++i) {
        many += QStringLiteral("    { icon = \"md-rocket\", run = \"ls\" },\n");
    }

    QVERIFY(parseSettings(many + QStringLiteral("]\n")).hasErrors());

    // Completion: a button's icon or action being typed, on the list's own
    // line or on one below it, under [interface] too; nowhere else.
    const QString typing = QStringLiteral("interface.buttons = [\n    { icon = \"md-roc");
    const auto icon = buttonCompletionAt(typing, typing.size());
    QVERIFY(icon.has_value());
    QCOMPARE(icon->field, ButtonCompletion::Field::Icon);
    QCOMPARE(icon->typed, QStringLiteral("md-roc"));
    QCOMPARE(icon->start, typing.size() - 6);
    const QString second = QStringLiteral("[interface]\nbuttons = [\n    { icon = \"a\", run = \"ls\" },\n    # more\n    { icon = \"b\", action = \"spl");
    const auto action = buttonCompletionAt(second, second.size());
    QVERIFY(action.has_value());
    QCOMPARE(action->field, ButtonCompletion::Field::Action);
    QCOMPARE(action->typed, QStringLiteral("spl"));
    const QString sameLine = QStringLiteral("interface.buttons = [{ icon = \"");
    QVERIFY(buttonCompletionAt(sameLine, sameLine.size()).has_value());
    const QString run = QStringLiteral("interface.buttons = [\n    { icon = \"a\", run = \"l");
    QVERIFY(!buttonCompletionAt(run, run.size()).has_value());
    const QString elsewhere = QStringLiteral("[layouts.dev.panes]\na = { icon = \"md");
    QVERIFY(!buttonCompletionAt(elsewhere, elsewhere.size()).has_value());
    const QString closed = QStringLiteral("interface.buttons = [\n    { icon = \"a\"");
    QVERIFY(!buttonCompletionAt(closed, closed.size()).has_value());
}

void TestConfig::tabSymbols()
{
    // Names: with or without "nf-", bare (md first), any case.
    QCOMPARE(matute::config::nerdFontGlyph(u"md-rocket"), std::optional<char32_t>(0xF0463));
    QCOMPARE(matute::config::nerdFontGlyph(u"nf-md-rocket"), std::optional<char32_t>(0xF0463));
    QCOMPARE(matute::config::nerdFontGlyph(u"Rocket"), std::optional<char32_t>(0xF0463));
    QCOMPARE(matute::config::nerdFontGlyph(u"fa-rocket"), std::optional<char32_t>(0xF135));
    QVERIFY(!matute::config::nerdFontGlyph(u"md-nonexistent_thing").has_value());
    QVERIFY(!matute::config::nerdFontGlyph(u"ñ-rocket").has_value());
    QVERIFY(std::ranges::is_sorted(matute::config::nerdFontGlyphs(), {}, &matute::config::NerdFontGlyph::name));

    // Every built-in word is lowercase letters and names a glyph the font has.
    for (const matute::config::TabSymbolWord& entry : matute::config::builtinTabSymbolWords()) {
        const QString word = QString::fromLatin1(entry.word);
        QCOMPARE(matute::config::tabSymbolWords(word), QStringList{word});
        QVERIFY2(matute::config::builtinTabSymbol(word).has_value(), entry.word.data());
    }

    QVERIFY(!matute::config::builtinTabSymbol(u"frobnicate").has_value());
    QCOMPARE(matute::config::tabSymbolWords(u"Real-Enough Records 2"), (QStringList{QStringLiteral("real"), QStringLiteral("enough"), QStringLiteral("records")}));

    // Values: a name, a code point in three spellings, one glyph, a letter.
    QCOMPARE(*matute::config::parseTabSymbol(u"md-rocket"), QStringLiteral("\U000F0463"));
    QCOMPARE(*matute::config::parseTabSymbol(u"U+F135"), QStringLiteral("\uF135"));
    QCOMPARE(*matute::config::parseTabSymbol(u"0xf135"), QStringLiteral("\uF135"));
    QCOMPARE(*matute::config::parseTabSymbol(u"f135"), QStringLiteral("\uF135"));
    QCOMPARE(*matute::config::parseTabSymbol(u"\uF135"), QStringLiteral("\uF135"));
    QCOMPARE(*matute::config::parseTabSymbol(u"J"), QStringLiteral("J"));

    // Not in the bundled font, or nothing at all.
    QVERIFY(!matute::config::parseTabSymbol(u"U+2603").has_value());
    QVERIFY(!matute::config::parseTabSymbol(u"\u2603").has_value());
    QVERIFY(!matute::config::parseTabSymbol(u"").has_value());
    QVERIFY(!matute::config::parseTabSymbol(u"U+D800").has_value());
    QCOMPARE(matute::config::parseTabSymbol(u"md-rocekt").error().suggestion, QStringLiteral("md-rocket"));

    // A word made of hex digits is a name to correct, not a code point.
    QVERIFY(matute::config::parseTabSymbol(u"cafe").error().message.contains(QStringLiteral("Nerd Font name")));
    QVERIFY(matute::config::parseTabSymbol(u"U+CAFE").error().message.contains(QStringLiteral("code point")));

    // [tabs.symbols]: keys lowercased (quoted ones may have spaces), bad
    // values ignored with a warning, and a misplaced setting caught.
    const ParseResult result = parseSettings(QStringLiteral(
        "tabs.icons = true\n"
        "\n"
        "[tabs.symbols]\n"
        "Jabo = \"md-rocket\"\n"
        "\"real enough records\" = \"U+F135\"\n"
        "hoff = \"md-rocekt\"\n"
        "gsick = 5\n"
        "font.size = 12\n"
    ));

    QCOMPARE(result.settings.tabSymbols.size(), std::size_t{2});
    QCOMPARE(result.settings.tabSymbols.at(QStringLiteral("jabo")), QStringLiteral("\U000F0463"));
    QCOMPARE(result.settings.tabSymbols.at(QStringLiteral("real enough records")), QStringLiteral("\uF135"));
    QCOMPARE(findDiagnostic(result, Severity::Warning, 6)->replacement, QStringLiteral("\"md-rocket\""));
    QVERIFY(findDiagnostic(result, Severity::Warning, 7)->message.contains(QStringLiteral("must be a string")));
    QVERIFY(findDiagnostic(result, Severity::Warning, 8)->message.contains(QStringLiteral("below the [tabs.symbols] header")));

    // The dotted form is the same table.
    const ParseResult dotted = parseSettings(QStringLiteral("tabs.symbols.jabo = \"rocket\"\n"));
    QVERIFY(dotted.diagnostics.empty());
    QCOMPARE(dotted.settings.tabSymbols.at(QStringLiteral("jabo")), QStringLiteral("\U000F0463"));
    QVERIFY(Settings{}.tabSymbols.empty());

    // Not a table.
    QVERIFY(findDiagnostic(parseSettings(QStringLiteral("tabs.symbols = \"x\"\n")), Severity::Error, 1) != nullptr);

    // Completion: only inside an open value of a [tabs.symbols] entry (quoted
    // keys too, comments after the header allowed) or of the dotted form.
    const auto completionAtEnd = [](const QString& text) {
        return matute::config::tabSymbolCompletionAt(text, text.size());
    };

    const QString table = QStringLiteral("a.b = 1\n[tabs.symbols]  # mine\n\"real one\" = \"md-ro");
    const auto inTable = completionAtEnd(table);
    QVERIFY(inTable.has_value());
    QCOMPARE(inTable->typed, QStringLiteral("md-ro"));
    QCOMPARE(inTable->start, table.size() - 5);
    QVERIFY(completionAtEnd(QStringLiteral("tabs.symbols.jabo = \"")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[font]\nfamily = \"md")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[tabs.symbols]\njabo = \"md\"")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[tabs.symbols]\njabo")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[tabs.symbols]\n[font]\nsize = \"")).has_value());
    QVERIFY(completionAtEnd(QStringLiteral("[tabs]\nsymbols.jabo = \"")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[tabs]\nicons = \"")).has_value());

    // A layout's icon takes the same values; a pane's keys don't.
    QVERIFY(completionAtEnd(QStringLiteral("[layouts.dev]\nicon = \"md")).has_value());
    QVERIFY(completionAtEnd(QStringLiteral("[layouts.\"my one\"]\nicon = \"")).has_value());
    QVERIFY(completionAtEnd(QStringLiteral("layouts.dev.icon = \"")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[layouts.dev]\nname = \"")).has_value());
    QVERIFY(!completionAtEnd(QStringLiteral("[layouts.dev.panes]\nicon = \"")).has_value());

    // The way back from a glyph to a name (the icon picker).
    QCOMPARE(matute::config::nerdFontGlyphName(0xF0463), QStringLiteral("md-rocket"));
    QVERIFY(matute::config::nerdFontGlyphName(0x2603).isEmpty());

    // [tabs.colors]: keys lowercased, values only the tab colors (unknown
    // ones ignored with the closest as the fix), a misplaced setting caught.
    const ParseResult tabColors = parseSettings(QStringLiteral(
        "[tabs.colors]\n"
        "Jabo = \"pink\"\n"
        "\"real enough records\" = \"teal\"\n"
        "hoff = \"pinc\"\n"
        "gsick = 5\n"
        "font.size = 12\n"
    ));

    QCOMPARE(tabColors.settings.tabColors.size(), std::size_t{2});
    QCOMPARE(tabColors.settings.tabColors.at(QStringLiteral("jabo")), QStringLiteral("pink"));
    QCOMPARE(tabColors.settings.tabColors.at(QStringLiteral("real enough records")), QStringLiteral("teal"));
    QCOMPARE(findDiagnostic(tabColors, Severity::Warning, 4)->replacement, QStringLiteral("\"pink\""));
    QVERIFY(findDiagnostic(tabColors, Severity::Warning, 5)->message.contains(QStringLiteral("must be a string")));
    QVERIFY(findDiagnostic(tabColors, Severity::Warning, 6)->message.contains(QStringLiteral("below the [tabs.colors] header")));
    QVERIFY(parseSettings(QStringLiteral("tabs.colors.jabo = \"blue\"\n")).diagnostics.empty());
    QVERIFY(findDiagnostic(parseSettings(QStringLiteral("tabs.colors = \"x\"\n")), Severity::Error, 1) != nullptr);
    QVERIFY(Settings{}.tabColors.empty());

    // [tabs.backgrounds]: the same, with background.animation's values.
    const ParseResult tabBackgrounds = parseSettings(QStringLiteral(
        "[tabs.backgrounds]\n"
        "Matute = \"kaleido\"\n"
        "logs = \"off\"\n"
        "hoff = \"inc\"\n"
        "gsick = true\n"
    ));

    QCOMPARE(tabBackgrounds.settings.tabBackgrounds.size(), std::size_t{2});
    QCOMPARE(tabBackgrounds.settings.tabBackgrounds.at(QStringLiteral("matute")), QStringLiteral("kaleido"));
    QCOMPARE(tabBackgrounds.settings.tabBackgrounds.at(QStringLiteral("logs")), QStringLiteral("off"));
    QCOMPARE(findDiagnostic(tabBackgrounds, Severity::Warning, 4)->replacement, QStringLiteral("\"ink\""));
    QVERIFY(findDiagnostic(tabBackgrounds, Severity::Warning, 5)->message.contains(QStringLiteral("must be a string")));
    QVERIFY(parseSettings(QStringLiteral("tabs.backgrounds.jabo = \"random\"\n")).diagnostics.empty());
    QVERIFY(findDiagnostic(parseSettings(QStringLiteral("tabs.backgrounds = \"x\"\n")), Severity::Error, 1) != nullptr);
    QVERIFY(Settings{}.tabBackgrounds.empty());
    QVERIFY(!matute::config::tabSymbolCompletionAt(u"x", 5).has_value());

    // Candidates: with a set, by prefix; without, by the name after the set
    // (shorter first), then sets that start with it; at most the limit.
    const auto names = [](QStringView typed, std::size_t limit) {
        QStringList out;

        for (const matute::config::NerdFontGlyph& glyph : matute::config::tabSymbolCandidates(typed, limit)) {
            out.append(QString::fromLatin1(glyph.name));
        }

        return out;
    };

    QCOMPARE(names(u"nf-MD-rocket", 1), QStringList{QStringLiteral("md-rocket")});
    const QStringList bare = names(u"rocket", 50);
    QVERIFY(bare.contains(QStringLiteral("md-rocket")) && bare.contains(QStringLiteral("fa-rocket")));
    QVERIFY(bare.indexOf(QStringLiteral("fa-rocket")) < bare.indexOf(QStringLiteral("md-rocket_launch")));
    QCOMPARE(names(u"md", 3).size(), 3);
    QVERIFY(names(u"zzzzzz", 10).isEmpty());
}

// A layout's subtabs: other layouts by name, kept in order; what can't be
// opened is dropped with a warning, and tab.create gets each one whole.
void TestConfig::layoutSubtabs()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[layouts.dev]\n"
        "shape = \"editor | shell\"\n"
        "subtabs = [\"logs\", \"nope\", \"dev\", \"notes\", \"logs\"]\n"
        "\n"
        "[layouts.logs]\n"
        "shape = \"a / b\"\n"
        "name = \"Logs\"\n"
        "color = \"teal\"\n"
        "subtabs = \"notes\"\n"
        "\n"
        "[layouts.notes]\n"
        "shape = \"_\"\n"
        "subtabs = [3]\n"
        "\n"
        "[layouts.odd]\n"
        "shape = \"_\"\n"
        "subtabs = 5\n"
    ));

    QCOMPARE(result.settings.layouts.size(), std::size_t{4});
    const LayoutDefinition& dev = result.settings.layouts.at(0);
    QCOMPARE(dev.subtabs, (QStringList{QStringLiteral("logs"), QStringLiteral("notes"), QStringLiteral("logs")}));

    // One name alone is a list of one.
    QCOMPARE(result.settings.layouts.at(1).subtabs, QStringList{QStringLiteral("notes")});
    QVERIFY(result.settings.layouts.at(2).subtabs.isEmpty());
    QVERIFY(result.settings.layouts.at(3).subtabs.isEmpty());

    // Line 3: the layout that doesn't exist and the layout itself.
    int warnings = 0;

    for (const Diagnostic& diagnostic : result.diagnostics) {
        if (diagnostic.severity == Severity::Warning && diagnostic.line == 3) {
            QVERIFY(diagnostic.message.contains(QStringLiteral("no layout “nope”")) || diagnostic.message.contains(QStringLiteral("its own subtab")));
            ++warnings;
        }
    }

    QCOMPARE(warnings, 2);
    QVERIFY(findDiagnostic(result, Severity::Error, 13)->message.contains(QStringLiteral("must be a string")));
    QVERIFY(findDiagnostic(result, Severity::Error, 17)->message.contains(QStringLiteral("list of layout names")));

    // tab.create: the subtabs as the tabs they open, in order, without
    // their own subtabs (one level), and none without the list of layouts.
    const QJsonObject params = matute::ctl::tabCreateParams(dev, result.settings.layouts);
    const QJsonArray subtabs = params.value(QLatin1String("subtabs")).toArray();
    QCOMPARE(subtabs.size(), 3);
    QCOMPARE(subtabs.at(0).toObject().value(QLatin1String("name")).toString(), QStringLiteral("Logs"));
    QCOMPARE(subtabs.at(0).toObject().value(QLatin1String("color")).toString(), QStringLiteral("teal"));
    QVERIFY(subtabs.at(0).toObject().value(QLatin1String("layout")).isObject());
    QVERIFY(!subtabs.at(0).toObject().contains(QLatin1String("subtabs")));
    QVERIFY(!subtabs.at(1).toObject().contains(QLatin1String("name")));
    QVERIFY(!matute::ctl::tabCreateParams(dev).contains(QLatin1String("subtabs")));
    QVERIFY(!matute::ctl::tabCreateParams(result.settings.layouts.at(2), result.settings.layouts).contains(QLatin1String("subtabs")));

    // The layout's directory goes along as the tab's (where a pane whose
    // own one is gone starts), only when absolute ("~" expanded).
    LayoutDefinition placed = dev;
    placed.cwd = QStringLiteral("/srv/app/../app");
    QCOMPARE(matute::ctl::tabCreateParams(placed).value(QLatin1String("cwd")).toString(), QStringLiteral("/srv/app"));
    placed.cwd = QStringLiteral("~");
    QCOMPARE(matute::ctl::tabCreateParams(placed).value(QLatin1String("cwd")).toString(), QDir::homePath());
    placed.cwd = QStringLiteral("projects");
    QVERIFY(!matute::ctl::tabCreateParams(placed).contains(QLatin1String("cwd")));

    // As TOML, read back the same.
    const QString text = formatLayout(dev);
    QVERIFY(text.contains(QStringLiteral("subtabs = [\"logs\", \"notes\", \"logs\"]")));
    const ParseResult again = parseSettings(text + QStringLiteral("\n\n[layouts.logs]\nshape = \"_\"\n\n[layouts.notes]\nshape = \"_\"\n"));
    QCOMPARE(again.settings.layouts.at(0).subtabs, dev.subtabs);
    QVERIFY(buildReference().text.contains(QStringLiteral("# subtabs = [")));
}

// A layout's subtabs open in its directory (not wherever the active tab
// is): an absolute cwd of their own wins, a relative one goes under it.
void TestConfig::layoutSubtabsStartInTheGroupDirectory()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[layouts.app]\n"
        "shape = \"_\"\n"
        "cwd = \"/srv/app\"\n"
        "subtabs = [\"plain\", \"logs\", \"docs\"]\n"
        "\n"
        "[layouts.bare]\n"
        "shape = \"_\"\n"
        "subtabs = [\"plain\"]\n"
        "\n"
        "[layouts.plain]\n"
        "shape = \"_\"\n"
        "\n"
        "[layouts.logs]\n"
        "shape = \"_\"\n"
        "cwd = \"/var/log\"\n"
        "\n"
        "[layouts.docs]\n"
        "shape = \"_\"\n"
        "cwd = \"docs\"\n"
    ));

    QCOMPARE(result.settings.layouts.size(), std::size_t{5});

    const auto subtabDirectories = [&result](std::size_t index) {
        QStringList out;
        const QJsonObject params = matute::ctl::tabCreateParams(result.settings.layouts.at(index), result.settings.layouts);

        for (const auto& subtab : params.value(QLatin1String("subtabs")).toArray()) {
            out.append(subtab.toObject().value(QLatin1String("layout")).toObject().value(QLatin1String("cwd")).toString());
        }

        return out;
    };

    QCOMPARE(subtabDirectories(0), (QStringList{QStringLiteral("/srv/app"), QStringLiteral("/var/log"), QStringLiteral("/srv/app/docs")}));

    // Without a directory of its own the group leaves it to the daemon, as before.
    QCOMPARE(subtabDirectories(1), QStringList{QString()});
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

    // An unknown color is ignored with a warning (the layout stays, automatic).
    const ParseResult colors = parseSettings(QStringLiteral("[layouts.a]\nshape = \"x\"\ncolor = \"grean\"\n\n[layouts.b]\nshape = \"x\"\ncolor = \"chartreuse\"\n"));
    QCOMPARE(colors.settings.layouts.size(), std::size_t{2});
    QVERIFY(colors.settings.layouts.at(0).color.isEmpty());
    QCOMPARE(findDiagnostic(colors, Severity::Warning, 3)->replacement, QStringLiteral("\"green\""));
    QVERIFY(findDiagnostic(colors, Severity::Warning, 7)->message.contains(QStringLiteral("it takes red, orange")));

    // So is an unknown background.
    const ParseResult backgrounds = parseSettings(QStringLiteral("[layouts.a]\nshape = \"x\"\nbackground = \"kaleidoo\"\n"));
    QCOMPARE(backgrounds.settings.layouts.size(), std::size_t{1});
    QVERIFY(backgrounds.settings.layouts.at(0).background.isEmpty());
    QCOMPARE(findDiagnostic(backgrounds, Severity::Warning, 3)->replacement, QStringLiteral("\"kaleido\""));

    // So is an icon that isn't one (with the closest name as the fix).
    const ParseResult icons = parseSettings(QStringLiteral("[layouts.a]\nshape = \"x\"\nicon = \"md-rocekt\"\n"));
    QCOMPARE(icons.settings.layouts.size(), std::size_t{1});
    QVERIFY(icons.settings.layouts.front().icon.isEmpty());
    QCOMPARE(findDiagnostic(icons, Severity::Warning, 3)->replacement, QStringLiteral("\"md-rocket\""));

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
        "line-height = 1.2\n"
        "bold = false\n"
        "italic = false\n"
        "\n"
        "[terminal]\n"
        "scrollback-lines = 50000\n"
        "shell = \"fish\"\n"
        "copy-on-select = true\n"
        "scrollbar = \"always\"\n"
        "jump-to-bottom = false\n"
        "\n"
        "[session]\n"
        "restore = false\n"
        "restore-scrollback = false\n"
        "\n"
        "[colors]\n"
        "background = \"#000000\"\n"
        "selection = \"#ffffff40\"\n"
        "\n"
        "[cursor]\n"
        "shape = \"bar\"\n"
        "blink = false\n"
        "\n"
        "[panes]\n"
        "unfocused-dim = 0.3\n"
        "headers = false\n"
        "\n"
        "[tabs]\n"
        "confirm-close = true\n"
        "bell = \"flash\"\n"
        "sticky-filter = true\n"
        "pane-count = false\n"
        "auto-collapse = true\n"
        "icons = false\n"
        "\n"
        "[notifications]\n"
        "desktop = false\n"
        "done = false\n"
        "needs-input = false\n"
        "programs = false\n"
        "sound = false\n"
        "\n"
        "[interface]\n"
        "scale = 1.25\n"
        "titlebar = false\n"
        "shorten-home = false\n"
        "theme = \"light\"\n"
    ));

    QVERIFY2(result.diagnostics.empty(), qPrintable(result.diagnostics.empty() ? QString() : result.diagnostics.front().message));
    QCOMPARE(result.settings.fontFamily, QStringLiteral("Iosevka"));
    QCOMPARE(result.settings.fontSize, 13.0);
    QCOMPARE(result.settings.scrollbackLines, 50000);
    QCOMPARE(result.settings.shell, QStringLiteral("fish"));
    QCOMPARE(result.settings.copyOnSelect, true);
    QCOMPARE(result.settings.scrollbar, QStringLiteral("always"));
    QCOMPARE(Settings{}.scrollbar, QStringLiteral("overlay"));
    QCOMPARE(result.settings.jumpToBottom, false);
    QCOMPARE(Settings{}.jumpToBottom, true);
    QCOMPARE(result.settings.restoreSession, false);
    QCOMPARE(Settings{}.restoreSession, true);
    QCOMPARE(result.settings.background, Rgba{0xFF000000});
    QCOMPARE(result.settings.selection, Rgba{0x40FFFFFF});
    QCOMPARE(result.settings.cursorBlink, false);
    QCOMPARE(result.settings.titleBar, false);
    QCOMPARE(result.settings.shortenHome, false);
    QCOMPARE(result.settings.stickyFilter, true);
    QCOMPARE(Settings{}.stickyFilter, false);
    QCOMPARE(result.settings.tabPaneCount, false);
    QCOMPARE(Settings{}.tabPaneCount, true);
    QCOMPARE(result.settings.tabAutoCollapse, true);
    QCOMPARE(Settings{}.tabAutoCollapse, false);
    QCOMPARE(result.settings.tabIcons, false);
    QCOMPARE(Settings{}.tabIcons, true);
    QCOMPARE(result.settings.unfocusedDim, 0.3);
    QCOMPARE(result.settings.paneHeaders, false);
    QCOMPARE(result.settings.desktopNotifications, false);
    QCOMPARE(result.settings.interfaceScale, 1.25);
    QCOMPARE(result.settings.confirmTabClose, true);
    QCOMPARE(result.settings.tabBell, QStringLiteral("flash"));
    QCOMPARE(result.settings.fontLineHeight, 1.2);
    QCOMPARE(Settings{}.fontLineHeight, 1.0);
    QCOMPARE(result.settings.fontBold, false);
    QCOMPARE(result.settings.fontItalic, false);
    QCOMPARE(result.settings.cursorShape, QStringLiteral("bar"));
    QCOMPARE(Settings{}.cursorShape, QStringLiteral("block"));
    QCOMPARE(result.settings.restoreScrollback, false);
    QCOMPARE(Settings{}.restoreScrollback, true);
    QCOMPARE(result.settings.notifyDone, false);
    QCOMPARE(result.settings.notifyNeedsInput, false);
    QCOMPARE(result.settings.notifyPrograms, false);
    QCOMPARE(result.settings.notificationSound, false);
    QCOMPARE(result.settings.interfaceTheme, QStringLiteral("light"));
    QCOMPARE(Settings{}.interfaceTheme, QStringLiteral("dark"));
    QCOMPARE(result.present.size(), std::size_t{32});

    // Schema order, not file order.
    QVERIFY(std::ranges::is_sorted(result.present));

    // Dotted keys and inline tables are TOML too.
    const ParseResult dotted = parseSettings(QStringLiteral("font.size = 14\ncolors = { cursor = \"#ff0000\" }\n"));
    QVERIFY(dotted.diagnostics.empty());
    QCOMPARE(dotted.settings.fontSize, 14.0);
    QCOMPARE(dotted.settings.cursor, Rgba{0xFFFF0000});

    // The web client: off unless asked for, on a port that needs no privileges.
    QCOMPARE(Settings{}.webEnabled, false);
    QCOMPARE(Settings{}.webPort, 7717);
    QCOMPARE(Settings{}.webReadOnly, false);
    const ParseResult web = parseSettings(QStringLiteral("web.enabled = true\nweb.port = 8080\n"));
    QVERIFY(web.diagnostics.empty());
    QCOMPARE(web.settings.webEnabled, true);
    QCOMPARE(web.settings.webPort, 8080);
    const ParseResult privileged = parseSettings(QStringLiteral("web.port = 80\n"));
    QCOMPARE(privileged.count(Severity::Error), 1);
    QCOMPARE(privileged.settings.webPort, 7717);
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
    QVERIFY(warning.message.contains(QStringLiteral("Did you mean font.size?")));

    // The typo is ignored; the rest of the file applies.
    QCOMPARE(result.settings.fontSize, Settings{}.fontSize);
}

void TestConfig::keyInTheWrongTable()
{
    const ParseResult result = parseSettings(QStringLiteral("[terminal]\nsize = 13\nforeground = \"#ffffff\"\n"));
    QCOMPARE(result.count(Severity::Warning), 2);
    QVERIFY(result.diagnostics.at(0).message.contains(QStringLiteral("Did you mean font.size?")));
    QVERIFY(result.diagnostics.at(1).message.contains(QStringLiteral("Did you mean colors.foreground?")));

    // The table's name is elsewhere, so there is no in-place fix.
    QVERIFY(result.diagnostics.at(0).replacement.isEmpty());

    // A typo of another table's key.
    const ParseResult typo = parseSettings(QStringLiteral("[terminal]\nforegrund = \"#ffffff\"\n"));
    QVERIFY(typo.diagnostics.front().message.contains(QStringLiteral("colors.foreground")));
}

void TestConfig::keyOutsideAnyTable()
{
    const ParseResult result = parseSettings(QStringLiteral("padding = 4\nszie = 3\n"));
    QCOMPARE(result.count(Severity::Warning), 2);
    QVERIFY(result.diagnostics.at(0).message.contains(QStringLiteral("terminal.padding")));
    QVERIFY(result.diagnostics.at(1).message.contains(QStringLiteral("Did you mean font.size?")));

    // One setting has that key, so its full name is a fix in place; "theme"
    // could be two.
    QCOMPARE(result.diagnostics.at(0).replacement, QStringLiteral("terminal.padding"));
    QVERIFY(result.diagnostics.at(1).replacement.isEmpty());
    const ParseResult ambiguous = parseSettings(QStringLiteral("theme = \"light\"\n"));
    QVERIFY(ambiguous.diagnostics.front().message.contains(QStringLiteral("interface.theme or colors.theme")));
    QVERIFY(ambiguous.diagnostics.front().replacement.isEmpty());

    // A known table name used as a value.
    const ParseResult value = parseSettings(QStringLiteral("font = 12\n"));
    QCOMPARE(value.count(Severity::Error), 1);
}

void TestConfig::settingBelowASection()
{
    // Pasted at the end of the file, a full name lands inside the last
    // section; each kind of section says so instead of "unknown key".
    const QStringList texts = {
        QStringLiteral("[keybindings]\nnew-tab = \"f2\"\nfont.size = 13\n"),
        QStringLiteral("[cursor]\nblink = false\nfont.size = 13\n"),
        QStringLiteral("[layouts.dev]\nshape = \"a | b\"\nfont.size = 13\n"),
        QStringLiteral("[layouts.dev]\nshape = \"a | b\"\n\n[layouts.dev.panes]\na = { command = \"htop\" }\nfont.size = 13\n"),
    };

    for (const QString& text : texts) {
        const ParseResult result = parseSettings(text);
        QVERIFY2(!result.hasErrors(), qPrintable(text));
        QCOMPARE(result.count(Severity::Warning), 1);
        const Diagnostic& warning = result.diagnostics.front();
        QCOMPARE(warning.line, static_cast<int>(text.count(QLatin1Char('\n'))));
        QVERIFY2(warning.message.contains(QStringLiteral("“font.size” is below the [")), qPrintable(warning.message));
        QVERIFY(warning.message.contains(QStringLiteral("above the first [section]")));
        QCOMPARE(result.settings.fontSize, Settings{}.fontSize);
    }

    // A pane may be named like a table, and written with dotted keys.
    const ParseResult pane = parseSettings(QStringLiteral("[layouts.dev]\nshape = \"font | b\"\n\n[layouts.dev.panes]\nfont.command = \"htop\"\n"));
    QVERIFY(pane.diagnostics.empty());
    QCOMPARE(pane.settings.layouts.front().panes.at(QStringLiteral("font")).command, QStringLiteral("htop"));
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

    // A shell path longer than the daemon takes would keep the window from
    // attaching at all: it is an error here, where the user can fix it.
    const QString longShell = QString(kMaxSettingText + 1, QLatin1Char('a'));
    QVERIFY(parseSettings(QStringLiteral("terminal.shell = \"%1\"\n").arg(longShell)).hasErrors());
    QVERIFY(!parseSettings(QStringLiteral("terminal.shell = \"%1\"\n").arg(longShell.left(kMaxSettingText))).hasErrors());

    // Settings that need a restart say so in the reference.
    QVERIFY(buildReference().text.contains(QStringLiteral("Applies after restarting Matute.")));
}

void TestConfig::stringListsAreChecked()
{
    // background.rotate-set: the presets "random" picks from.
    const ParseResult good = parseSettings(QStringLiteral("[background]\nanimation = \"random\"\nrotate-minutes = 2.5\nrotate-set = [\"drift\", \"mist\"]\n"));
    QVERIFY(!good.hasErrors());
    QCOMPARE(good.count(Severity::Warning), 0);
    QCOMPARE(good.settings.backgroundAnimation, QStringLiteral("random"));
    QCOMPARE(good.settings.backgroundRotateMinutes, 2.5);
    QCOMPARE(good.settings.backgroundRotateSet, (QStringList{QStringLiteral("drift"), QStringLiteral("mist")}));

    // An unknown item is left out with a warning (and a fix for a near
    // miss); the rest of the list applies. "off" and "random" aren't
    // presets, and one listed twice counts once.
    const ParseResult typo = parseSettings(QStringLiteral("background.rotate-set = [\"drift\", \"mis\", \"random\", \"drift\"]\n"));
    QVERIFY(!typo.hasErrors());
    QCOMPARE(typo.count(Severity::Warning), 2);
    QCOMPARE(typo.settings.backgroundRotateSet, QStringList{QStringLiteral("drift")});

    const bool fixed = std::ranges::any_of(typo.diagnostics, [](const Diagnostic& diagnostic) {
        return diagnostic.message.contains(QStringLiteral("background.rotate-set has no “mis”")) && diagnostic.replacement == QStringLiteral("\"mist\"");
    });

    QVERIFY(fixed);

    // The wrong type is an error, for the list and for an item.
    QVERIFY(parseSettings(QStringLiteral("background.rotate-set = \"drift\"\n")).hasErrors());
    const ParseResult number = parseSettings(QStringLiteral("background.rotate-set = [\"drift\", 3]\n"));
    QVERIFY(number.hasErrors());
    QVERIFY(number.diagnostics.front().message.contains(QStringLiteral("background.rotate-set must be a list of any of \"plasma\", ")));
    QVERIFY(number.settings.backgroundRotateSet.isEmpty());

    // Written back as an inline array that parses to the same list.
    const SettingSpec* spec = findSetting(u"background", u"rotate-set");
    QVERIFY(spec != nullptr);
    QCOMPARE(formatAssignment(*spec, Settings{}), QStringLiteral("background.rotate-set = []"));
    QCOMPARE(formatAssignment(*spec, good.settings), QStringLiteral("background.rotate-set = [\"drift\", \"mist\"]"));
    QCOMPARE(parseSettings(formatAssignment(*spec, good.settings) + QLatin1Char('\n')).settings.backgroundRotateSet, good.settings.backgroundRotateSet);

    // The hue is in degrees, the saturation a factor.
    const ParseResult tinted = parseSettings(QStringLiteral("background.hue = 180\nbackground.saturation = 0\n"));
    QVERIFY(!tinted.hasErrors());
    QCOMPARE(tinted.settings.backgroundHue, 180.0);
    QCOMPARE(tinted.settings.backgroundSaturation, 0.0);
    QVERIFY(parseSettings(QStringLiteral("background.hue = 361\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("background.saturation = 2.5\n")).hasErrors());

    // The bounds of the rotation time.
    QVERIFY(!parseSettings(QStringLiteral("background.rotate-minutes = 0\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("background.rotate-minutes = -1\n")).hasErrors());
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
    QVERIFY(unknown.diagnostics.front().message.contains(QStringLiteral("one of \"off\", \"random\", \"plasma\", \"drift\", ")));
    QCOMPARE(parseSettings(QStringLiteral("[background]\nanimation = \"Drift\"\n")).count(Severity::Warning), 1);

    // The wrong type is still an error.
    QVERIFY(parseSettings(QStringLiteral("[background]\nanimation = 3\n")).hasErrors());

    // The reference documents the choices.
    QVERIFY(buildReference().text.contains(QStringLiteral("Accepts one of \"off\", \"random\", \"plasma\", \"drift\", ")));
    QVERIFY(buildReference().text.contains(QStringLiteral("Accepts one of \"off\", \"flash\", \"sticky\".")));
    QCOMPARE(parseSettings(QStringLiteral("[tabs]\nbell = \"off\"\n")).settings.tabBell, QStringLiteral("off"));
    const ParseResult loud = parseSettings(QStringLiteral("[tabs]\nbell = \"loud\"\n"));
    QCOMPARE(loud.count(Severity::Warning), 1);
    QCOMPARE(loud.settings.tabBell, Settings{}.tabBell);

    // interface.theme and cursor.shape are choices too; font.line-height has a range.
    QCOMPARE(parseSettings(QStringLiteral("[interface]\ntheme = \"auto\"\n")).settings.interfaceTheme, QStringLiteral("auto"));
    const ParseResult sepia = parseSettings(QStringLiteral("[interface]\ntheme = \"lite\"\n[cursor]\nshape = \"beam\"\n"));
    QCOMPARE(sepia.count(Severity::Warning), 2);
    QCOMPARE(sepia.settings.interfaceTheme, Settings{}.interfaceTheme);
    QCOMPARE(sepia.settings.cursorShape, Settings{}.cursorShape);
    const ParseResult classic = parseSettings(QStringLiteral("[terminal]\nscrollbar = \"classic\"\n"));
    QCOMPARE(classic.count(Severity::Warning), 1);
    QCOMPARE(classic.settings.scrollbar, Settings{}.scrollbar);
    QCOMPARE(parseSettings(QStringLiteral("[terminal]\nscrollbar = \"off\"\n")).settings.scrollbar, QStringLiteral("off"));
    QVERIFY(parseSettings(QStringLiteral("[font]\nline-height = 3\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[font]\nline-height = 0.5\n")).hasErrors());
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
        const QString key = entry.spec != nullptr ? entry.spec->name() : QString(actionSpec(*entry.action).name);

        // The value's first line is "key = ..." for this entry: a setting's
        // full name, an action's name under [keybindings].
        const QStringList covered = lines.mid(entry.firstLine, entry.lastLine - entry.firstLine + 1);

        const bool hasValue = std::ranges::any_of(covered, [&key](const QString& line) {
            return line.startsWith(key + QStringLiteral(" = "));
        });

        QVERIFY2(hasValue, qPrintable(key));
        QCOMPARE(reference.entryAt(entry.lastLine), &entry);
    }

    QVERIFY(reference.entryAt(0) == nullptr);

    // Settings stand on their own lines; the only section is [keybindings].
    QCOMPARE(lines.filter(QRegularExpression(QStringLiteral("^\\["))), QStringList{QStringLiteral("[keybindings]")});
    QVERIFY(lines.indexOf(QStringLiteral("font.size = 11.0")) < lines.indexOf(QStringLiteral("[keybindings]")));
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

    // A modifier twice with a space is a double tap.
    QCOMPARE(*parsed("ctrl ctrl"), QKeyCombination(Qt::Key_Control));
    QCOMPARE(*parsed(" Shift  shift "), QKeyCombination(Qt::Key_Shift));
    QCOMPARE(*parsed("control ctrl"), QKeyCombination(Qt::Key_Control));
    QCOMPARE(*parsed("meta super"), QKeyCombination(Qt::Key_Meta));
    QCOMPARE(doubleTapKey(*parsed("alt alt")), std::optional(Qt::Key_Alt));
    QVERIFY(!doubleTapKey(*parsed("ctrl+shift+t")).has_value());
    QCOMPARE(formatKey(*parsed("Control Ctrl")), QStringLiteral("ctrl ctrl"));
    QCOMPARE(displayKey(*parsed("shift shift")), QStringLiteral("Shift Shift"));
    QCOMPARE(displayKeyCaps(*parsed("alt alt")), (QStringList{QStringLiteral("Alt"), QStringLiteral("Alt")}));
    QVERIFY(unsuitableKey(*parsed("shift shift")).isEmpty());
    QVERIFY(parsed("ctrl shift").error().contains(QStringLiteral("double tap")));
    QVERIFY(parsed("ctrl ctrl ctrl").error().contains(QStringLiteral("double tap")));
    QVERIFY(parsed("ctrl t").error().contains(QStringLiteral("double tap")));
    QVERIFY(parsed("ctrl+shift").error().contains(QStringLiteral("ctrl ctrl")));

    // "middle" and a direction is a mouse gesture.
    QCOMPARE(*parsed("middle up"), gestureKey(Gesture::Up));
    QCOMPARE(*parsed(" Middle  Right-Left "), gestureKey(Gesture::RightLeft));
    QCOMPARE(gestureOf(*parsed("middle down-up")), std::optional(Gesture::DownUp));
    QVERIFY(!gestureOf(*parsed("ctrl+shift+t")).has_value());
    QVERIFY(!gestureOf(*parsed("ctrl ctrl")).has_value());
    QVERIFY(!doubleTapKey(*parsed("middle left")).has_value());
    QCOMPARE(formatKey(*parsed("MIDDLE UP-DOWN")), QStringLiteral("middle up-down"));
    QCOMPARE(displayKey(*parsed("middle left-right")), QStringLiteral("Middle Left-Right"));
    QCOMPARE(displayKeyCaps(*parsed("middle down")), (QStringList{QStringLiteral("Middle"), QStringLiteral("Down")}));
    QVERIFY(unsuitableKey(*parsed("middle up")).isEmpty());
    QVERIFY(!withNeededShift(*parsed("middle up")).has_value());
    QVERIFY(parsed("middle").error().contains(QStringLiteral("direction")));
    QVERIFY(parsed("middle up down").error().contains(QStringLiteral("direction")));
    QVERIFY(parsed("middle upp").error().contains(QStringLiteral("did you mean “up”")));
    QVERIFY(parsed("middle diagonal").error().contains(QStringLiteral("isn't a gesture direction")));
    QVERIFY(parsed("middle+up").error().contains(QStringLiteral("“middle up”")));
    QVERIFY(parsed("Middle-Up-Down").error().contains(QStringLiteral("“middle Up-Down”")));

    // Every gesture formats back to what parses to it.
    for (int index = 0; index <= static_cast<int>(Gesture::RightLeft); ++index) {
        const QKeyCombination key = gestureKey(static_cast<Gesture>(index));
        QCOMPARE(gestureOf(key), std::optional(static_cast<Gesture>(index)));
        QCOMPARE(*parseKey(formatKey(key)), key);
    }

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

void TestConfig::combos()
{
    using Kind = ComboStep::Kind;

    // The steps, in order: actions by name, and the four keywords.
    const auto steps = parseCombo(u"new-subtab => run claude");
    QVERIFY(steps.has_value());

    const std::vector<ComboStep> claude = {
        ComboStep{.kind = Kind::Action, .text = QStringLiteral("new-subtab"), .waitMs = 0},
        ComboStep{.kind = Kind::Run, .text = QStringLiteral("claude"), .waitMs = 0},
    };

    QCOMPARE(*steps, claude);
    const auto longer = parseCombo(u"layout dev=>wait 500ms =>  type nano  => wait 1.5s => layouts => type ls ");
    QVERIFY(longer.has_value());
    QCOMPARE(longer->size(), std::size_t{6});
    QCOMPARE(longer->at(0), (ComboStep{.kind = Kind::Layout, .text = QStringLiteral("dev"), .waitMs = 0}));
    QCOMPARE(longer->at(1), (ComboStep{.kind = Kind::Wait, .text = {}, .waitMs = 500}));

    // What is typed keeps its own trailing space; only the one before "=>" goes.
    QCOMPARE(longer->at(2), (ComboStep{.kind = Kind::Type, .text = QStringLiteral("nano "), .waitMs = 0}));
    QCOMPARE(longer->at(3).waitMs, 1500);

    // "layouts" is an action, "layout dev" a layout.
    QCOMPARE(longer->at(4).kind, Kind::Action);
    QCOMPARE(longer->at(5).text, QStringLiteral("ls "));
    QCOMPARE(comboLayouts(*longer), QStringList{QStringLiteral("dev")});

    // A shell command keeps its own operators.
    const auto shell = parseCombo(u"run make && ./app | tee log; echo done > out");
    QVERIFY(shell.has_value());
    QCOMPARE(shell->front().text, QStringLiteral("make && ./app | tee log; echo done > out"));

    // What can't run says which step and why.
    QVERIFY(parseCombo(u"new-subtab => splt-right").error().startsWith(QStringLiteral("step 2: there is no action “splt-right”")));
    QVERIFY(parseCombo(u"new-subtab => splt-right").error().contains(QStringLiteral("split-right")));
    QVERIFY(!parseCombo(u"").has_value());
    QVERIFY(!parseCombo(u"new-tab =>").has_value());
    QVERIFY(!parseCombo(u"run").has_value());
    QVERIFY(!parseCombo(u"wait soon").has_value());
    QVERIFY(!parseCombo(u"wait 0ms").has_value());
    QVERIFY(!parseCombo(u"wait 11s").has_value());
    QVERIFY(parseCombo(u"wait 10s").has_value());
    QVERIFY(!parseCombo(QStringList(kMaxComboSteps + 1, QStringLiteral("new-tab")).join(QStringLiteral(" => "))).has_value());
    QVERIFY(parseCombo(QStringList(kMaxComboSteps, QStringLiteral("new-tab")).join(QStringLiteral(" => "))).has_value());
    QVERIFY(comboProblem(u"layout dev => run ls", {QStringLiteral("dev")}).isEmpty());
    QVERIFY(comboProblem(u"layout dev => run ls", {}).contains(QStringLiteral("no layout “dev”")));

    // In the file: a button's click and middle click, and a custom shortcut.
    const QString text = QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"C\", combo = \"new-subtab => run claude\", middle = { combo = \"layout dev => run make\" } },\n"
        "]\n"
        "\n"
        "[keybindings]\n"
        "custom = [\n"
        "    { keys = \"ctrl+alt+c\", combo = \"split-right => run htop\" },\n"
        "]\n"
        "\n"
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
    );

    const ParseResult result = parseSettings(text);
    QCOMPARE(result.count(Severity::Error), 0);
    QCOMPARE(result.count(Severity::Warning), 0);
    QCOMPARE(result.settings.buttons.size(), std::size_t{1});
    QCOMPARE(result.settings.buttons.front().click(), (ButtonCommand{.kind = ButtonKind::Combo, .command = QStringLiteral("new-subtab => run claude"), .enter = true}));
    QCOMPARE(result.settings.buttons.front().middle, (ButtonCommand{.kind = ButtonKind::Combo, .command = QStringLiteral("layout dev => run make"), .enter = true}));
    QCOMPARE(result.settings.customShortcuts.size(), std::size_t{1});
    QCOMPARE(result.settings.customShortcuts.front().command.kind, ButtonKind::Combo);

    // Both write back as they were read.
    QVERIFY(formatButtons(result.settings.buttons).contains(QStringLiteral("{ icon = \"C\", combo = \"new-subtab => run claude\", middle = { combo = \"layout dev => run make\" } },")));
    QVERIFY(formatCustomShortcuts(result.settings.customShortcuts).contains(QStringLiteral("combo = \"split-right => run htop\" },")));

    // A combo that can't run is a warning, and what it was for is left out:
    // a bad step, a layout the file doesn't have, two commands at once.
    const ParseResult broken = parseSettings(QStringLiteral(
        "interface.buttons = [\n"
        "    { icon = \"A\", combo = \"new-subtab => nope\" },\n"
        "    { icon = \"B\", combo = \"layout nope => run ls\" },\n"
        "    { icon = \"C\", run = \"ls\", middle = { combo = \"layout nope\" } },\n"
        "    { icon = \"D\", run = \"ls\", combo = \"new-tab\" },\n"
        "]\n"
        "\n"
        "[keybindings]\n"
        "custom = [\n"
        "    { keys = \"ctrl+alt+c\", combo = \"wait forever\" },\n"
        "    { keys = \"ctrl+alt+d\", combo = \"layout nope\" },\n"
        "]\n"
    ));

    QCOMPARE(broken.count(Severity::Error), 0);
    QCOMPARE(broken.count(Severity::Warning), 6);
    QCOMPARE(broken.settings.buttons.size(), std::size_t{1});
    QCOMPARE(broken.settings.buttons.front().icon, QStringLiteral("C"));
    QVERIFY(!broken.settings.buttons.front().middle.has_value());
    QVERIFY(broken.settings.customShortcuts.empty());
    QVERIFY(parseSettings(QStringLiteral("interface.buttons = [{ icon = \"N\", combo = 4 }]\n")).hasErrors());

    // Completion: the first word of a step, in a button's combo, its
    // middle's and a shortcut's.
    const QString first = QStringLiteral("interface.buttons = [\n    { icon = \"a\", combo = \"new-s");
    const auto step = comboCompletionAt(first, first.size());
    QVERIFY(step.has_value());
    QCOMPARE(step->field, ComboCompletion::Field::Step);
    QCOMPARE(step->typed, QStringLiteral("new-s"));
    QCOMPARE(step->start, first.size() - 5);
    const QString second = QStringLiteral("[keybindings]\ncustom = [\n    { keys = \"f9\", combo = \"new-subtab => ru");
    const auto later = comboCompletionAt(second, second.size());
    QVERIFY(later.has_value());
    QCOMPARE(later->typed, QStringLiteral("ru"));
    QCOMPARE(later->start, second.size() - 2);
    const QString middle = QStringLiteral("interface.buttons = [{ icon = \"a\", run = \"ls\", middle = { combo = \"split-right =>");
    QVERIFY(comboCompletionAt(middle, middle.size()).has_value());
    QVERIFY(comboCompletionAt(middle, middle.size())->typed.isEmpty());

    // The layout after "layout ", right after the space too.
    const QString named = QStringLiteral("interface.buttons = [\n    { icon = \"a\", combo = \"new-tab => layout de");
    const auto layout = comboCompletionAt(named, named.size());
    QVERIFY(layout.has_value());
    QCOMPARE(layout->field, ComboCompletion::Field::Layout);
    QCOMPARE(layout->typed, QStringLiteral("de"));
    QCOMPARE(layout->start, named.size() - 2);
    const QString unnamed = QStringLiteral("keybindings.custom = [{ keys = \"f9\", combo = \"layout ");
    QVERIFY(comboCompletionAt(unnamed, unnamed.size()).has_value());
    QCOMPARE(comboCompletionAt(unnamed, unnamed.size())->field, ComboCompletion::Field::Layout);

    // Not in the text of run, type or wait, in a closed string, another key
    // or another list.
    const QString command = QStringLiteral("interface.buttons = [\n    { icon = \"a\", combo = \"new-subtab => run cl");
    QVERIFY(!comboCompletionAt(command, command.size()).has_value());
    const QString pause = QStringLiteral("interface.buttons = [\n    { icon = \"a\", combo = \"wait 5");
    QVERIFY(!comboCompletionAt(pause, pause.size()).has_value());
    const QString closed = QStringLiteral("interface.buttons = [\n    { icon = \"a\", combo = \"new-tab\"");
    QVERIFY(!comboCompletionAt(closed, closed.size()).has_value());
    const QString other = QStringLiteral("interface.buttons = [\n    { icon = \"a\", run = \"new-s");
    QVERIFY(!comboCompletionAt(other, other.size()).has_value());
    const QString elsewhere = QStringLiteral("[font]\nfamily = [\n    { combo = \"new-s");
    QVERIFY(!comboCompletionAt(elsewhere, elsewhere.size()).has_value());
    QCOMPARE(comboKeywords().size(), std::size_t{4});
}

void TestConfig::customShortcuts()
{
    const ParseResult result = parseSettings(QStringLiteral(
        "[keybindings]\n"
        "custom = [\n"
        "    { keys = \"ctrl+alt+g\", run = \"git status\" },\n"
        "    { keys = [\"ctrl+alt+e\", \"f9\"], run = \"nano \", enter = false },\n"
        "    { keys = \"ctrl+alt+d\", layout = \"dev\" },\n"
        "]\n\n"
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
    ));

    QCOMPARE(result.count(Severity::Error), 0);
    QCOMPARE(result.count(Severity::Warning), 0);
    QCOMPARE(result.settings.customShortcuts.size(), std::size_t{3});
    const CustomShortcut& git = result.settings.customShortcuts.at(0);
    QCOMPARE(git.keys, std::vector{QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_G)});
    QCOMPARE(git.command, (ButtonCommand{.kind = ButtonKind::Run, .command = QStringLiteral("git status"), .enter = true}));
    QCOMPARE(result.settings.customShortcuts.at(1).keys.size(), std::size_t{2});
    QVERIFY(!result.settings.customShortcuts.at(1).command.enter);
    QCOMPARE(result.settings.customShortcuts.at(2).command.kind, ButtonKind::Layout);

    // Formatting reads back the same.
    const QString written = QStringLiteral("[keybindings]\ncustom = ") + formatCustomShortcuts(result.settings.customShortcuts)
        + QStringLiteral("\n\n[layouts.dev]\nshape = \"a | b\"\n");
    QCOMPARE(parseSettings(written).settings.customShortcuts, result.settings.customShortcuts);

    // A layout the file doesn't have: a warning, the shortcut left out.
    const ParseResult missing = parseSettings(QStringLiteral("[keybindings]\ncustom = [ { keys = \"ctrl+alt+d\", layout = \"nope\" } ]\n"));
    QCOMPARE(missing.count(Severity::Warning), 1);
    QVERIFY(missing.settings.customShortcuts.empty());

    // No keys, no command, an action: warnings, left out.
    QCOMPARE(parseSettings(QStringLiteral("[keybindings]\ncustom = [ { run = \"ls\" } ]\n")).count(Severity::Warning), 1);
    QCOMPARE(parseSettings(QStringLiteral("[keybindings]\ncustom = [ { keys = \"f9\" } ]\n")).count(Severity::Warning), 1);
    const ParseResult action = parseSettings(QStringLiteral("[keybindings]\ncustom = [ { keys = \"f9\", action = \"new-tab\" } ]\n"));
    QVERIFY(action.count(Severity::Warning) >= 1);
    QVERIFY(action.settings.customShortcuts.empty());

    // Wrong types: errors.
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\ncustom = 5\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\ncustom = [ 5 ]\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\ncustom = [ { keys = \"shift+t\", run = \"ls\" } ]\n")).hasErrors());

    // A key an action has (by default or from the file), or an earlier
    // shortcut: an error, and the key dropped.
    const ParseResult taken = parseSettings(QStringLiteral(
        "[keybindings]\n"
        "split-up = \"f2\"\n"
        "custom = [\n"
        "    { keys = \"ctrl+shift+t\", run = \"ls\" },\n"
        "    { keys = [\"f2\", \"f3\"], run = \"pwd\" },\n"
        "    { keys = \"f3\", run = \"top\" },\n"
        "]\n"
    ));

    QCOMPARE(taken.count(Severity::Error), 3);
    QCOMPARE(taken.settings.customShortcuts.size(), std::size_t{1});
    QCOMPARE(taken.settings.customShortcuts.front().keys, std::vector{QKeyCombination(Qt::NoModifier, Qt::Key_F3)});
    QCOMPARE(taken.settings.keysFor(Action::NewTab), defaultKeys(Action::NewTab));

    // Double taps work for shortcuts too.
    const ParseResult tap = parseSettings(QStringLiteral("[keybindings]\ncustom = [ { keys = \"ctrl ctrl\", run = \"ls\" } ]\n"));
    QVERIFY(!tap.hasErrors());
    QCOMPARE(doubleTapKey(tap.settings.customShortcuts.front().keys.front()), std::optional(Qt::Key_Control));

    // So do gestures, for actions and shortcuts, and they conflict like keys.
    const ParseResult gestures = parseSettings(QStringLiteral(
        "[keybindings]\n"
        "scroll-to-top = \"middle up\"\n"
        "scroll-to-bottom = [\"middle down\", \"f9\"]\n"
        "custom = [ { keys = \"middle left-right\", run = \"ls\" } ]\n"
    ));

    QVERIFY(!gestures.hasErrors());
    QCOMPARE(gestures.settings.keysFor(Action::ScrollToTop), std::vector{gestureKey(Gesture::Up)});
    QCOMPARE(gestures.settings.keysFor(Action::ScrollToBottom).front(), gestureKey(Gesture::Down));
    QCOMPARE(gestures.settings.customShortcuts.front().keys, std::vector{gestureKey(Gesture::LeftRight)});
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\nnew-tab = \"middle up\"\nclose-tab = \"middle up\"\n")).hasErrors());
    QVERIFY(parseSettings(QStringLiteral("[keybindings]\nnew-tab = \"middle sideways\"\n")).hasErrors());

    // The reference documents it without setting it.
    QVERIFY(buildReference(nullptr).text.contains(QStringLiteral("# custom = [")));

    // Completion: a shortcut's layout being typed, on the list's own line or
    // below it, in the dotted form too; nowhere else.
    const QString typing = QStringLiteral("[keybindings]\ncustom = [\n    { keys = \"f9\", run = \"ls\" },\n    { keys = \"f8\", layout = \"de");
    const auto layout = customShortcutCompletionAt(typing, typing.size());
    QVERIFY(layout.has_value());
    QCOMPARE(layout->typed, QStringLiteral("de"));
    QCOMPARE(layout->start, typing.size() - 2);
    const QString dotted = QStringLiteral("keybindings.custom = [{ keys = \"f8\", layout = \"");
    QVERIFY(customShortcutCompletionAt(dotted, dotted.size()).has_value());
    const QString run = QStringLiteral("[keybindings]\ncustom = [\n    { keys = \"f9\", run = \"l");
    QVERIFY(!customShortcutCompletionAt(run, run.size()).has_value());
    const QString button = QStringLiteral("interface.buttons = [\n    { icon = \"a\", layout = \"d");
    QVERIFY(!customShortcutCompletionAt(button, button.size()).has_value());

    // The layouts it offers: the file's sections, read even while it doesn't parse.
    const QString file = QStringLiteral("[layouts.dev]\nshape = \"a\"\n[layouts.dev.panes]\n[layouts.\"two words\"]  # x\n") + typing;
    QCOMPARE(layoutIdsIn(file), (QStringList{QStringLiteral("dev"), QStringLiteral("two words")}));
}

void TestConfig::setKeyBindingsRewritesSection()
{
    const QKeyCombination f2(Qt::NoModifier, Qt::Key_F2);
    const QKeyCombination f3(Qt::NoModifier, Qt::Key_F3);
    const std::vector<CustomShortcut> git = {
        CustomShortcut{.keys = {QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_G)}, .command = {.kind = ButtonKind::Run, .command = QStringLiteral("git status"), .enter = true}},
    };

    // No file: a new section, only what differs from the defaults.
    const auto fresh = setKeyBindings(QString(), {{Action::NewTab, {f2}}, {Action::Copy, defaultKeys(Action::Copy)}}, git);
    QVERIFY2(fresh, fresh ? "" : qPrintable(fresh.error()));
    QCOMPARE(*fresh, QStringLiteral("[keybindings]\nnew-tab = \"f2\"\ncustom = [\n    { keys = \"ctrl+alt+g\", run = \"git status\" },\n]\n"));

    // An existing section: unchanged lines and comments stay, a changed one
    // gets its value, one back to its default goes, new ones go at its end,
    // and the rest of the file is left alone.
    const QString file = QStringLiteral(
        "font.size = 13.0\n\n"
        "[keybindings]\n"
        "# mine\n"
        "split-up = \"f3\"  # handy\n"
        "new-tab = \"f2\"\n"
        "paste = \"\"\n\n"
        "[layouts.dev]\n"
        "shape = \"a | b\"\n"
    );

    const auto edited = setKeyBindings(file, {{Action::SplitUp, {f3}}, {Action::NewTab, {f2, QKeyCombination(Qt::NoModifier, Qt::Key_F4)}}, {Action::Copy, {}}}, {});
    QVERIFY2(edited, edited ? "" : qPrintable(edited.error()));

    QCOMPARE(
        *edited,
        QStringLiteral(
            "font.size = 13.0\n\n"
            "[keybindings]\n"
            "# mine\n"
            "split-up = \"f3\"  # handy\n"
            "new-tab = [\"f2\", \"f4\"]\n"
            "copy = \"\"\n\n"
            "[layouts.dev]\n"
            "shape = \"a | b\"\n"
        )
    );

    // Shortcuts replaced in place, and removed.
    const auto withGit = setKeyBindings(*edited, {}, git);
    QVERIFY(withGit);
    QCOMPARE(parseSettings(*withGit).settings.customShortcuts, git);
    QVERIFY(withGit->contains(QStringLiteral("[layouts.dev]")));
    const auto without = setKeyBindings(*withGit, {}, {});
    QVERIFY(without);
    QVERIFY(!without->contains(QStringLiteral("custom")));
    QVERIFY(parseSettings(*without).settings.keyBindings.empty());

    // A file with errors, or keybindings written another way, is left alone.
    QVERIFY(!setKeyBindings(QStringLiteral("font.size = \"x\"\n"), {}, git));
    QVERIFY(!setKeyBindings(QStringLiteral("keybindings = { new-tab = \"f2\" }\n"), {}, git));
}

void TestConfig::insertAddsDottedLine()
{
    const SettingSpec& size = *findSetting(u"font", u"size");
    const auto empty = insertSetting(QString(), size, Settings{});
    QVERIFY(empty);
    QCOMPARE(empty->text, QStringLiteral("font.size = 11.0\n"));
    QCOMPARE(empty->text.mid(empty->position, 4), QStringLiteral("11.0"));
    QVERIFY(empty->inserted);

    // Above the first section and the comment right above it: below a header
    // the line would belong to that section.
    const auto above = insertSetting(QStringLiteral("# intro\n\n# mine\n[colors]\ncursor = \"#ffffff\"\n"), size, Settings{});
    QVERIFY(above);
    QCOMPARE(above->text, QStringLiteral("# intro\n\nfont.size = 11.0\n\n# mine\n[colors]\ncursor = \"#ffffff\"\n"));
    QCOMPARE(above->text.mid(above->position, 4), QStringLiteral("11.0"));
    QVERIFY(parseSettings(above->text).diagnostics.size() == 1);

    // After the top-level settings already there, other tables' included.
    const auto beside = insertSetting(QStringLiteral("cursor.blink = false\n\n[keybindings]\nnew-tab = \"f2\"\n"), size, Settings{});
    QVERIFY(beside);
    QCOMPARE(beside->text, QStringLiteral("cursor.blink = false\nfont.size = 11.0\n\n[keybindings]\nnew-tab = \"f2\"\n"));
    QCOMPARE(beside->text.mid(beside->position, 4), QStringLiteral("11.0"));
    QCOMPARE(parseSettings(beside->text).count(Severity::Warning), 0);

    // A multi-line value ends at its last line, whatever that line looks like.
    const auto multi = insertSetting(QStringLiteral("terminal.shell = \"\"\"\nfish\n# not a comment\"\"\"\n"), size, Settings{});
    QVERIFY(multi);
    QVERIFY(multi->text.endsWith(QStringLiteral("# not a comment\"\"\"\nfont.size = 11.0\n")));

    // The palette goes in whole, with its full name.
    const auto palette = insertSetting(QStringLiteral("[keybindings]\n"), *findSetting(u"colors", u"palette"), Settings{});
    QVERIFY(palette);
    QVERIFY(palette->text.startsWith(QStringLiteral("colors.palette = [\n")));
    QVERIFY(palette->text.endsWith(QStringLiteral("]\n\n[keybindings]\n")));
    QCOMPARE(parseSettings(palette->text).settings.palette, Settings{}.palette);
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
    QCOMPARE(table->text, QStringLiteral("# only a comment\n\nfont.family = \"JetBrains Mono\"\n"));

    const auto dotted = insertSetting(QStringLiteral("cursor.blink = false"), family, Settings{});
    QVERIFY(dotted);
    QCOMPARE(dotted->text, QStringLiteral("cursor.blink = false\nfont.family = \"JetBrains Mono\"\n"));
    QCOMPARE(dotted->text.mid(dotted->position, 1), QStringLiteral("\""));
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
