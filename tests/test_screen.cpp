// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "protocol/screen.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTest>

using namespace matute::protocol;

class TestScreen : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void rgbNames();
    void runCells();
    void runSwitchesToClusters();
    void updateRoundTrip();
    void rejectsRunPastLastColumn();
    void rejectsOverlappingRuns();
    void rejectsBadStyleIndex();
    void rejectsUnorderedLines();
    void rejectsCursorOutsideGrid();
    void rowsPageRoundTrip();
    void themeRoundTrip();
    void keyInputValidation();
    void textInputLimits();
    void mouseInputValidation();
    void readRowsBounds();
    void selectionRoundTrip();
    void searchResultRoundTrip();
    void hyperlinkRoundTrip();
    void binaryRoundTrip();
    void binaryRejectsTruncationAndTrailingBytes();
    void binaryAppliesSameValidation();
    void binaryBoundsAllocations();

private:
    static ScreenUpdate sampleUpdate();
    static QJsonObject reparse(const QJsonObject& json);
};

ScreenUpdate TestScreen::sampleUpdate()
{
    ScreenUpdate update;
    update.pane = 7;
    update.seq = 3;
    update.full = true;
    update.cols = 10;
    update.rows = 3;
    update.historyRows = 42;
    update.historyDropped = 123456;
    update.cursor = Cursor{2, 1, true, true, CursorStyle::Bar, true, false};
    update.modes = Modes{true, MouseMotion::Drag, false, true, true, false};
    update.colors = ScreenColors{Rgb{1, 2, 3}, Rgb{4, 5, 6}, std::nullopt};
    update.styles = {Style{}, Style{Rgb{255, 0, 0}, std::nullopt, Rgb{0, 0, 255}, styleflag::kBold | (2U << styleflag::kUnderlineShift)}};

    Run plain;
    plain.x = 0;
    plain.style = 0;
    plain.appendCell(u"h");
    plain.appendCell(u"i");

    Run wide;
    wide.x = 3;
    wide.style = 1;
    wide.width = 2;
    wide.appendCell(u"日");
    wide.appendCell(u"本");

    Run graphemes;
    graphemes.x = 8;
    graphemes.style = 0;
    graphemes.appendCell(u"é");

    update.lines = {
        Line{0, true, {plain, wide}},
        Line{2, false, {graphemes}},
    };

    return update;
}

QJsonObject TestScreen::reparse(const QJsonObject& json)
{
    // Through bytes, like the socket.
    return QJsonDocument::fromJson(QJsonDocument(json).toJson(QJsonDocument::Compact)).object();
}

void TestScreen::rgbNames()
{
    QCOMPARE(rgbName(Rgb{0x0e, 0x10, 0xff}), QStringLiteral("#0e10ff"));
    QCOMPARE(parseRgb(u"#0E10ff"), std::optional<Rgb>(Rgb{0x0e, 0x10, 0xff}));
    QVERIFY(!parseRgb(u"0e10ff").has_value());
    QVERIFY(!parseRgb(u"#0e10f").has_value());
    QVERIFY(!parseRgb(u"#0e10fg").has_value());
}

void TestScreen::runCells()
{
    Run run;
    run.appendCell(u"a");
    run.appendCell(u"");
    run.appendCell(u"\U0001F600");
    QCOMPARE(run.cellCount(), 3);
    QVERIFY(run.clusters.empty());
    const auto cells = run.cells();
    QCOMPARE(cells.size(), std::size_t{3});
    QCOMPARE(cells[1].toString(), QStringLiteral(" "));
    QCOMPARE(cells[2].toString(), QStringLiteral("\U0001F600"));
}

void TestScreen::runSwitchesToClusters()
{
    Run run;
    run.appendCell(u"a");
    run.appendCell(u"\U0001F600");
    run.appendCell(u"é");
    run.appendCell(u"b");
    QCOMPARE(run.cellCount(), 4);
    QCOMPARE(run.clusters, (std::vector<std::uint16_t>{1, 2, 2, 1}));
    const auto cells = run.cells();
    QCOMPARE(cells[2].toString(), QStringLiteral("é"));
    QCOMPARE(cells[3].toString(), QStringLiteral("b"));
}

void TestScreen::updateRoundTrip()
{
    const ScreenUpdate update = sampleUpdate();
    const QJsonObject json = reparse(update.toJson());
    auto decoded = ScreenUpdate::fromJson(json);
    QVERIFY2(decoded.has_value(), decoded ? "" : qPrintable(decoded.error()));
    QCOMPARE(decoded->pane, update.pane);
    QCOMPARE(decoded->seq, update.seq);
    QCOMPARE(decoded->full, true);
    QCOMPARE(decoded->historyRows, 42U);
    QCOMPARE(decoded->historyDropped, 123456U);
    QCOMPARE(decoded->cursor, update.cursor);
    QCOMPARE(decoded->modes, update.modes);
    QCOMPARE(decoded->colors, update.colors);
    QCOMPARE(decoded->styles, update.styles);
    QCOMPARE(decoded->lines, update.lines);
    QCOMPARE(decoded->styles[1].underline(), Underline::Double);

    // Single-codepoint runs travel as a plain string, clusters as an array.
    const QJsonArray lines = json.value(QLatin1String("lines")).toArray();
    const QJsonObject firstRun = lines[0].toObject().value(QLatin1String("runs")).toArray()[0].toObject();
    QCOMPARE(firstRun.value(QLatin1String("t")).toString(), QStringLiteral("hi"));
    const QJsonObject clusterRun = lines[1].toObject().value(QLatin1String("runs")).toArray()[0].toObject();
    QVERIFY(clusterRun.value(QLatin1String("g")).isArray());
}

void TestScreen::rejectsRunPastLastColumn()
{
    ScreenUpdate update = sampleUpdate();

    // Two wide cells starting at column 7 need columns 7..10, but cols is 10.
    update.lines[0].runs[1].x = 7;
    update.lines[0].runs[1].style = 0;
    QVERIFY(!ScreenUpdate::fromJson(reparse(update.toJson())).has_value());
}

void TestScreen::rejectsOverlappingRuns()
{
    ScreenUpdate update = sampleUpdate();
    update.lines[0].runs[1].x = 1;
    QVERIFY(!ScreenUpdate::fromJson(reparse(update.toJson())).has_value());
}

void TestScreen::rejectsBadStyleIndex()
{
    ScreenUpdate update = sampleUpdate();
    update.lines[0].runs[0].style = 2;
    QVERIFY(!ScreenUpdate::fromJson(reparse(update.toJson())).has_value());
}

void TestScreen::rejectsUnorderedLines()
{
    ScreenUpdate update = sampleUpdate();
    std::swap(update.lines[0], update.lines[1]);
    QVERIFY(!ScreenUpdate::fromJson(reparse(update.toJson())).has_value());

    update = sampleUpdate();
    update.lines[1].y = 3;
    QVERIFY(!ScreenUpdate::fromJson(reparse(update.toJson())).has_value());
}

void TestScreen::rejectsCursorOutsideGrid()
{
    ScreenUpdate update = sampleUpdate();
    update.cursor.x = 10;
    QVERIFY(!ScreenUpdate::fromJson(reparse(update.toJson())).has_value());
}

void TestScreen::rowsPageRoundTrip()
{
    RowsPage page;
    page.totalRows = 1000;
    page.historyRows = 976;
    page.historyDropped = 77;
    page.styles = {Style{}};
    Run run;
    run.appendCell(u"x");
    page.rows = {Line{5, false, {run}}, Line{900, true, {}}};
    auto decoded = RowsPage::fromJson(reparse(page.toJson()), 80);
    QVERIFY2(decoded.has_value(), decoded ? "" : qPrintable(decoded.error()));
    QCOMPARE(decoded->totalRows, 1000U);
    QCOMPARE(decoded->historyDropped, 77U);
    QCOMPARE(decoded->rows, page.rows);
}

void TestScreen::themeRoundTrip()
{
    TerminalTheme theme;
    theme.foreground = Rgb{1, 1, 1};
    theme.background = Rgb{2, 2, 2};
    theme.cursor = Rgb{3, 3, 3};
    theme.palette.fill(Rgb{9, 8, 7});
    auto decoded = TerminalTheme::fromJson(reparse(theme.toJson()));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->palette[15], (Rgb{9, 8, 7}));

    QJsonObject shortPalette = theme.toJson();
    shortPalette.insert(QStringLiteral("palette"), QJsonArray{QStringLiteral("#000000")});
    QVERIFY(!TerminalTheme::fromJson(shortPalette).has_value());
}

void TestScreen::keyInputValidation()
{
    KeyInput key;
    key.pane = 1;
    key.action = KeyAction::Repeat;
    key.code = QStringLiteral("KeyA");
    key.mods = mods::kCtrl | mods::kShift;
    key.text = QStringLiteral("a\x01\x7f");
    key.unshifted = 'a';
    auto decoded = KeyInput::fromJson(reparse(key.toJson()));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->action, KeyAction::Repeat);
    QCOMPARE(decoded->mods, key.mods);

    // Control characters never reach the encoder as text.
    QCOMPARE(decoded->text, QStringLiteral("a"));

    key.code = QStringLiteral("Key A");
    QVERIFY(!KeyInput::fromJson(key.toJson()).has_value());
    key.code = QStringLiteral("KeyA");
    QJsonObject json = key.toJson();
    json.insert(QStringLiteral("mods"), 0x400);
    QVERIFY(!KeyInput::fromJson(json).has_value());
    json = key.toJson();
    json.insert(QStringLiteral("action"), QStringLiteral("smash"));
    QVERIFY(!KeyInput::fromJson(json).has_value());
}

void TestScreen::textInputLimits()
{
    TextInput paste{3, QString(kMaxInputText + 1, QLatin1Char('x')), true};
    auto decoded = TextInput::fromJson(paste.toJson(true), true);
    QVERIFY(decoded.has_value());
    QVERIFY(decoded->primary);

    // The same text is too long for an IME commit.
    QVERIFY(!TextInput::fromJson(paste.toJson(false), false).has_value());

    QJsonObject json = paste.toJson(true);
    json.insert(QStringLiteral("source"), QStringLiteral("elsewhere"));
    QVERIFY(!TextInput::fromJson(json, true).has_value());
}

void TestScreen::mouseInputValidation()
{
    MouseInput mouse;
    mouse.pane = 2;
    mouse.action = MouseAction::Motion;
    mouse.button = MouseButton::WheelLeft;
    mouse.x = -12.5;
    mouse.y = 300.25;
    mouse.buttonsDown = true;
    auto decoded = MouseInput::fromJson(reparse(mouse.toJson()));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->button, MouseButton::WheelLeft);
    QCOMPARE(decoded->x, -12.5);
    QVERIFY(!decoded->cells);

    // A position in cells says so; pixels are the default and stay unmarked.
    QVERIFY(!mouse.toJson().contains(QLatin1String("cells")));
    mouse.cells = true;
    decoded = MouseInput::fromJson(reparse(mouse.toJson()));
    QVERIFY(decoded.has_value());
    QVERIFY(decoded->cells);
    mouse.cells = false;

    QJsonObject json = mouse.toJson();
    json.insert(QStringLiteral("y"), 1e12);
    QVERIFY(!MouseInput::fromJson(json).has_value());
    json = mouse.toJson();
    json.remove(QStringLiteral("x"));
    QVERIFY(!MouseInput::fromJson(json).has_value());
}

void TestScreen::readRowsBounds()
{
    QVERIFY(ReadRowsRequest::fromJson(ReadRowsRequest{1, 0, 500}.toJson()).has_value());
    QVERIFY(!ReadRowsRequest::fromJson(ReadRowsRequest{1, 0, 501}.toJson()).has_value());
    QVERIFY(!ReadRowsRequest::fromJson(ReadRowsRequest{1, 0, 0}.toJson()).has_value());
}

void TestScreen::selectionRoundTrip()
{
    const SelectionRequest request{4, ScreenPoint{3, 4000000000U}, ScreenPoint{0, 1}, true, std::nullopt};
    auto decoded = SelectionRequest::fromJson(reparse(request.toJson()));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->start, request.start);
    QCOMPARE(decoded->end, request.end);
    QVERIFY(decoded->rectangle);
    QVERIFY(!decoded->historyDropped.has_value());

    // The dropped-rows counter is optional and round-trips when present.
    SelectionRequest numbered = request;
    numbered.historyDropped = 51200;
    auto withDropped = SelectionRequest::fromJson(reparse(numbered.toJson()));
    QVERIFY(withDropped.has_value());
    QCOMPARE(withDropped->historyDropped, std::optional<std::uint64_t>{51200});

    QJsonObject negative = numbered.toJson();
    negative.insert(QStringLiteral("history_dropped"), -1);
    QVERIFY(!SelectionRequest::fromJson(negative).has_value());
}

void TestScreen::searchResultRoundTrip()
{
    SearchResult result;
    result.total = 7000;
    result.historyDropped = 12;
    result.matches = {SearchMatch{{3, 10}, {8, 10}}, SearchMatch{{78, 4000000000U}, {2, 4000000001U}}};
    const auto decoded = SearchResult::fromJson(reparse(result.toJson()));
    QVERIFY2(decoded.has_value(), decoded ? "" : qPrintable(decoded.error()));
    QCOMPARE(*decoded, result);

    // A match that ends before it starts, a column past the grid, a short
    // tuple, a fraction, and more matches than a result may carry.
    const auto withMatch = [&result](const QJsonArray& match) {
        QJsonObject json = result.toJson();
        json.insert(QStringLiteral("matches"), QJsonArray{match});
        return SearchResult::fromJson(json).has_value();
    };

    QVERIFY(withMatch(QJsonArray{1, 2, 3, 2}));
    QVERIFY(!withMatch(QJsonArray{5, 2, 3, 2}));
    QVERIFY(!withMatch(QJsonArray{1, 3, 3, 2}));
    QVERIFY(!withMatch(QJsonArray{1, 2, kMaxGridCols, 2}));
    QVERIFY(!withMatch(QJsonArray{1, 2, 3}));
    QVERIFY(!withMatch(QJsonArray{1.5, 2, 3, 2}));
    QVERIFY(!withMatch(QJsonArray{-1, 2, 3, 2}));
    QJsonArray many;

    for (int i = 0; i <= kMaxSearchMatches; ++i) {
        many.append(QJsonArray{0, i, 1, i});
    }

    QJsonObject tooMany = result.toJson();
    tooMany.insert(QStringLiteral("matches"), many);
    QVERIFY(!SearchResult::fromJson(tooMany).has_value());
    QVERIFY(!SearchResult::fromJson(QJsonObject{}).has_value());
}

void TestScreen::hyperlinkRoundTrip()
{
    CellRequest request{9, ScreenPoint{4, 77}, std::nullopt};
    auto cell = CellRequest::fromJson(reparse(request.toJson()));
    QVERIFY(cell.has_value());
    QCOMPARE(cell->pane, PaneId{9});
    QCOMPARE(cell->cell, request.cell);
    QVERIFY(!cell->historyDropped.has_value());
    request.historyDropped = 5;
    cell = CellRequest::fromJson(reparse(request.toJson()));
    QVERIFY(cell.has_value());
    QCOMPARE(cell->historyDropped, std::optional<std::uint64_t>{5});
    QVERIFY(!CellRequest::fromJson(QJsonObject{{QStringLiteral("pane"), 9}}).has_value());

    Hyperlink link;
    link.uri = QStringLiteral("https://example.com/a?b=c");
    link.historyDropped = 3;
    link.spans = {Hyperlink::Span{10, 70, 79}, Hyperlink::Span{11, 0, 12}};
    const auto decoded = Hyperlink::fromJson(reparse(link.toJson()));
    QVERIFY2(decoded.has_value(), decoded ? "" : qPrintable(decoded.error()));
    QCOMPARE(*decoded, link);

    // No link: an empty uri without spans is valid.
    QVERIFY(Hyperlink::fromJson(reparse(Hyperlink{}.toJson())).has_value());

    const auto withSpan = [&link](const QJsonArray& span) {
        QJsonObject json = link.toJson();
        json.insert(QStringLiteral("spans"), QJsonArray{span});
        return Hyperlink::fromJson(json).has_value();
    };

    QVERIFY(withSpan(QJsonArray{1, 2, 2}));
    QVERIFY(!withSpan(QJsonArray{1, 3, 2}));
    QVERIFY(!withSpan(QJsonArray{1, 2, kMaxGridCols}));
    QVERIFY(!withSpan(QJsonArray{-1, 2, 3}));
    QVERIFY(!withSpan(QJsonArray{1, 2}));
    QJsonObject longUri = link.toJson();
    longUri.insert(QStringLiteral("uri"), QString(kMaxHyperlinkUri + 1, QLatin1Char('a')));
    QVERIFY(!Hyperlink::fromJson(longUri).has_value());
}

void TestScreen::binaryRoundTrip()
{
    ScreenUpdate update = sampleUpdate();
    update.colors->cursor = Rgb{9, 9, 9};
    const QByteArray bytes = update.toBinary();
    QCOMPARE(static_cast<std::uint8_t>(bytes.at(0)), kBinaryScreenUpdate);
    auto decoded = ScreenUpdate::fromBinary(bytes);
    QVERIFY2(decoded.has_value(), decoded ? "" : qPrintable(decoded.error()));
    QCOMPARE(decoded->pane, update.pane);
    QCOMPARE(decoded->seq, update.seq);
    QCOMPARE(decoded->full, update.full);
    QCOMPARE(decoded->historyRows, update.historyRows);
    QCOMPARE(decoded->historyDropped, update.historyDropped);
    QCOMPARE(decoded->cursor, update.cursor);
    QCOMPARE(decoded->modes, update.modes);
    QCOMPARE(decoded->colors, update.colors);
    QCOMPARE(decoded->styles, update.styles);
    QCOMPARE(decoded->lines, update.lines);

    // Smaller than the JSON form.
    QVERIFY(bytes.size() < QJsonDocument(update.toJson()).toJson(QJsonDocument::Compact).size());
}

void TestScreen::binaryRejectsTruncationAndTrailingBytes()
{
    const QByteArray bytes = sampleUpdate().toBinary();

    for (qsizetype length = 0; length < bytes.size(); ++length) {
        QVERIFY2(!ScreenUpdate::fromBinary(bytes.first(length)).has_value(), qPrintable(QStringLiteral("prefix %1 accepted").arg(length)));
    }

    QVERIFY(!ScreenUpdate::fromBinary(bytes + '\0').has_value());
}

void TestScreen::binaryAppliesSameValidation()
{
    ScreenUpdate update = sampleUpdate();
    update.lines[0].runs[1].x = 1;
    QVERIFY(!ScreenUpdate::fromBinary(update.toBinary()).has_value());

    update = sampleUpdate();
    update.lines[0].runs[0].style = 2;
    QVERIFY(!ScreenUpdate::fromBinary(update.toBinary()).has_value());

    update = sampleUpdate();
    std::swap(update.lines[0], update.lines[1]);
    QVERIFY(!ScreenUpdate::fromBinary(update.toBinary()).has_value());

    update = sampleUpdate();
    update.cursor.y = 3;
    QVERIFY(!ScreenUpdate::fromBinary(update.toBinary()).has_value());

    // A cell count that doesn't match the text.
    update = sampleUpdate();
    update.lines[0].runs[0].count = 3;
    QVERIFY(!ScreenUpdate::fromBinary(update.toBinary()).has_value());
}

void TestScreen::binaryBoundsAllocations()
{
    // A run claiming a huge text must fail before allocating it, in both
    // text encodings (UTF-16 for "ā", Latin-1 for "a").
    for (const QString& cell : {QStringLiteral("ā"), QStringLiteral("a")}) {
        ScreenUpdate update;
        update.pane = 1;
        update.cols = 10;
        update.rows = 1;
        update.styles = {Style{}};
        Run run;
        run.appendCell(cell);
        update.lines = {Line{0, false, {run}}};
        QByteArray bytes = update.toBinary();
        QVERIFY(ScreenUpdate::fromBinary(bytes).has_value());

        // The text length varint (1) sits right before the text bytes.
        const qsizetype textBytes = cell == QLatin1String("a") ? 1 : 2;
        const qsizetype lengthAt = bytes.size() - textBytes - 1;
        QCOMPARE(static_cast<std::uint8_t>(bytes.at(lengthAt)), std::uint8_t{1});

        // A ten-byte varint whose last byte overflows bit 63 would otherwise
        // wrap back to the valid length 1.
        QByteArray overflowing = bytes;
        overflowing.replace(lengthAt, 1, QByteArray("\x81\x80\x80\x80\x80\x80\x80\x80\x80\x02", 10));
        QVERIFY(!ScreenUpdate::fromBinary(overflowing).has_value());

        bytes.replace(lengthAt, 1, QByteArray("\xff\xff\xff\xff\x0f", 5));
        QVERIFY(!ScreenUpdate::fromBinary(bytes).has_value());
    }
}

QTEST_GUILESS_MAIN(TestScreen)
#include "test_screen.moc"
