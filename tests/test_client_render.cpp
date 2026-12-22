// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// The GUI's screen model and renderer, without a daemon.

#include "client/controls.h"
#include "client/drop_text.h"
#include "client/fonts.h"
#include "client/popup_menu.h"
#include "client/screen_model.h"
#include "client/screenshots.h"
#include "client/tab_badge.h"
#include "client/terminal_renderer.h"
#include "client/theme.h"
#include "config/tab_symbols.h"
#include "client/url_detect.h"

#include <QApplication>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QFontInfo>
#include <QLabel>
#include <QMimeData>
#include <QPainter>
#include <QRawFont>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QUrl>
#include <QWindow>

#include <cstdlib>

using namespace matute;
using client::ScreenModel;
using client::TerminalRenderer;

class TestClientRender : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void fullUpdateReplacesRows();
    void partialUpdateDamagesRows();
    void historyCacheAndScrolling();
    void historyInvalidatedByReflow();
    void historyShiftsWhenRowsAreDropped();
    void characterSelection();
    void wordAndLineSelection();
    void rectangleSelection();
    void bundledFontsAreAvailable();
    void metricsAreWholeDevicePixels();
    void boxDrawingHasNoSeams();
    void powerlineSeparatorsFillTheCell();
    void brailleAndSextantsAreDrawnOnTheCellGrid();
    void missingFontFamilyFallsBackToBundled();
    void translucentBackgroundDoesNotStack();
    void sampleScreenIsValid();
    void tipGuardKeepsTipsOffThePointer();
    void shellQuoting();
    void dropPastesQuotedPaths();
    void urlDetection();
    void tabBadges();
    void colorPicker();
    void popupMenuStaysAtItsPosition();

private:
    static protocol::ScreenUpdate update(std::uint16_t cols, std::uint16_t rows, std::uint32_t history, bool full);
    static protocol::Line line(std::uint32_t y, const QString& text);
};

protocol::ScreenUpdate TestClientRender::update(std::uint16_t cols, std::uint16_t rows, std::uint32_t history, bool full)
{
    protocol::ScreenUpdate out;
    out.pane = 1;
    out.full = full;
    out.cols = cols;
    out.rows = rows;
    out.historyRows = history;
    out.styles = {protocol::Style{}};
    return out;
}

protocol::Line TestClientRender::line(std::uint32_t y, const QString& text)
{
    protocol::Line out;
    out.y = y;
    protocol::Run run;

    for (const QChar c : text) {
        run.appendCell(QStringView(&c, 1));
    }

    out.runs.push_back(run);
    return out;
}

void TestClientRender::fullUpdateReplacesRows()
{
    ScreenModel model;
    QVERIFY(!model.ready());
    auto first = update(10, 3, 0, true);
    first.lines = {line(0, QStringLiteral("abc")), line(2, QStringLiteral("xyz"))};
    const auto damage = model.apply(first);
    QVERIFY(damage.all);
    QVERIFY(model.ready());
    QCOMPARE(model.rowAt(0)->runs.at(0).run.text, QStringLiteral("abc"));
    QVERIFY(model.rowAt(1)->runs.empty());

    // A full update clears rows it doesn't mention.
    auto second = update(10, 3, 0, true);
    second.lines = {line(1, QStringLiteral("mid"))};
    model.apply(second);
    QVERIFY(model.rowAt(0)->runs.empty());
    QVERIFY(model.rowAt(2)->runs.empty());
    QCOMPARE(model.rowAt(1)->runs.at(0).run.text, QStringLiteral("mid"));
}

void TestClientRender::partialUpdateDamagesRows()
{
    ScreenModel model;
    model.apply(update(10, 3, 0, true));
    auto partial = update(10, 3, 0, false);
    partial.lines = {line(1, QStringLiteral("new"))};
    const auto damage = model.apply(partial);
    QVERIFY(!damage.all);
    QCOMPARE(damage.rows, (std::vector<bool>{false, true, false}));

    // A size change is a full repaint even without full: true.
    const auto resized = model.apply(update(12, 3, 0, false));
    QVERIFY(resized.all);
}

void TestClientRender::historyCacheAndScrolling()
{
    ScreenModel model;
    model.apply(update(10, 3, 100, true));
    QCOMPARE(model.viewTop(), 100U);
    QVERIFY(model.following());

    // Scrollback isn't there until fetched.
    QVERIFY(model.rowAt(99) == nullptr);
    QCOMPARE(model.missingHistory(97, 5), (std::vector<std::uint32_t>{97, 98, 99}));
    protocol::RowsPage page;
    page.totalRows = 103;
    page.historyRows = 100;
    page.styles = {protocol::Style{}};
    page.rows = {line(98, QStringLiteral("old98")), line(99, QStringLiteral("old99"))};
    model.storeHistory(page);
    QCOMPARE(model.rowAt(99)->runs.at(0).run.text, QStringLiteral("old99"));
    QCOMPARE(model.missingHistory(97, 5), (std::vector<std::uint32_t>{97}));

    QVERIFY(model.scrollBy(-2));
    QVERIFY(!model.following());
    QCOMPARE(model.viewTop(), 98U);

    // While scrolled back, new output doesn't move the view.
    model.apply(update(10, 3, 104, false));
    QCOMPARE(model.viewTop(), 98U);

    // Scrolling past the live screen follows again; past the top clamps.
    QVERIFY(model.scrollBy(1000));
    QVERIFY(model.following());
    QVERIFY(model.scrollBy(-1000));
    QCOMPARE(model.viewTop(), 0U);
    model.scrollToBottom();
    QCOMPARE(model.viewTop(), 104U);

    // A page read before the scrollback grew is still numbered the same
    // (the pane printed meanwhile): its scrollback rows are kept, not the
    // rows that were on the screen when it was read.
    page.rows = {line(50, QStringLiteral("older")), line(101, QStringLiteral("screen"))};
    model.storeHistory(page);
    QCOMPARE(model.rowAt(50)->runs.at(0).run.text, QStringLiteral("older"));
    QVERIFY(model.rowAt(101) == nullptr);

    // One read after it grew further: only what is scrollback here already.
    page.historyRows = 110;
    page.rows = {line(60, QStringLiteral("newer")), line(105, QStringLiteral("ahead"))};
    model.storeHistory(page);
    QCOMPARE(model.rowAt(60)->runs.at(0).run.text, QStringLiteral("newer"));
    model.apply(update(10, 3, 110, false));
    QVERIFY(model.rowAt(105) == nullptr);
}

void TestClientRender::historyInvalidatedByReflow()
{
    ScreenModel model;
    model.apply(update(10, 3, 10, true));
    protocol::RowsPage page;
    page.historyRows = 10;
    page.styles = {protocol::Style{}};
    page.rows = {line(5, QStringLiteral("x"))};
    model.storeHistory(page);
    QVERIFY(model.rowAt(5) != nullptr);

    // New width: the daemon reflowed, cached row numbers are meaningless,
    // and so is a page asked for before that (the epoch tells).
    const std::uint64_t epoch = model.historyEpoch();
    model.apply(update(20, 3, 6, true));
    QVERIFY(model.rowAt(5) == nullptr);
    QVERIFY(model.historyEpoch() != epoch);

    // So do new colors, a scrollback that shrank and a counter that went
    // back (another daemon); plain output doesn't.
    std::uint64_t last = model.historyEpoch();
    model.apply(update(20, 3, 8, false));
    QCOMPARE(model.historyEpoch(), last);
    model.clearHistory();
    QVERIFY(model.historyEpoch() != last);
    last = model.historyEpoch();
    model.apply(update(20, 3, 2, false));
    QVERIFY(model.historyEpoch() != last);
    last = model.historyEpoch();
    auto dropped = update(20, 3, 2, false);
    dropped.historyDropped = 5;
    model.apply(dropped);
    QCOMPARE(model.historyEpoch(), last);
    dropped.historyDropped = 0;
    model.apply(dropped);
    QVERIFY(model.historyEpoch() != last);
    last = model.historyEpoch();

    // A view scrolled back when the numbering starts over doesn't land on
    // the oldest row of the new one: it follows the output again.
    model.apply(update(20, 3, 50, false));
    QVERIFY(model.scrollBy(-10));
    dropped = update(20, 3, 50, false);
    dropped.historyDropped = 7;
    model.apply(dropped);
    QCOMPARE(model.viewTop(), 33U);
    dropped.historyDropped = 2;
    model.apply(dropped);
    QVERIFY(model.following());
    last = model.historyEpoch();
    model.reset();
    QVERIFY(model.historyEpoch() != last);
}

void TestClientRender::historyShiftsWhenRowsAreDropped()
{
    // A full scrollback: 100 rows, staying at 100 as old ones are dropped.
    ScreenModel model;
    model.apply(update(10, 3, 100, true));
    protocol::RowsPage page;
    page.historyRows = 100;
    page.styles = {protocol::Style{}};
    page.rows = {line(2, QStringLiteral("gone")), line(50, QStringLiteral("kept")), line(51, QStringLiteral("next"))};
    model.storeHistory(page);
    QVERIFY(model.scrollBy(-50));
    QCOMPARE(model.viewTop(), 50U);
    model.startSelection({0, 50}, client::SelectionMode::Character, false);
    model.extendSelection({3, 51});

    // Ten rows dropped: the same text now sits ten rows higher, and the view
    // and the selection stay on it.
    auto dropped = update(10, 3, 100, false);
    dropped.historyDropped = 10;
    model.apply(dropped);
    QCOMPARE(model.rowAt(40)->runs.at(0).run.text, QStringLiteral("kept"));
    QCOMPARE(model.rowAt(41)->runs.at(0).run.text, QStringLiteral("next"));
    QVERIFY(model.rowAt(50) == nullptr);
    QCOMPARE(model.viewTop(), 40U);
    QCOMPARE(model.selectionRange()->first, (protocol::ScreenPoint{0, 40}));

    // A page read with the old numbering lands ten rows higher, and what it
    // read of the dropped rows is left out; one with the new is kept as is.
    page.rows = {line(4, QStringLiteral("dropped")), line(30, QStringLiteral("before"))};
    model.storeHistory(page);
    QCOMPARE(model.rowAt(20)->runs.at(0).run.text, QStringLiteral("before"));
    QVERIFY(model.rowAt(4) == nullptr);
    page.historyDropped = 10;
    page.rows = {line(60, QStringLiteral("stale"))};
    model.storeHistory(page);
    QCOMPARE(model.rowAt(60)->runs.at(0).run.text, QStringLiteral("stale"));

    // A page read after rows the model hasn't heard of were dropped lands
    // lower, where the next update's shift picks it up.
    page.historyDropped = 13;
    page.rows = {line(67, QStringLiteral("early"))};
    model.storeHistory(page);
    QCOMPARE(model.rowAt(70)->runs.at(0).run.text, QStringLiteral("early"));

    // Dropping the rows under the view stops it at the oldest row left; a
    // selection that lost its rows goes away.
    dropped.historyDropped = 55;
    model.apply(dropped);
    QCOMPARE(model.viewTop(), 0U);
    QVERIFY(!model.hasSelection());
    QCOMPARE(model.rowAt(15)->runs.at(0).run.text, QStringLiteral("stale"));
}

void TestClientRender::characterSelection()
{
    ScreenModel model;
    auto screen = update(10, 4, 0, true);
    screen.lines = {line(0, QStringLiteral("abcdefghij")), line(1, QStringLiteral("klmnopqrst"))};
    model.apply(screen);

    // Dragged backwards: the range is still in reading order.
    model.startSelection({4, 1}, client::SelectionMode::Character, false);
    model.extendSelection({7, 0});
    const auto range = model.selectionRange();
    QVERIFY(range.has_value());
    QCOMPARE(range->first, (protocol::ScreenPoint{7, 0}));
    QCOMPARE(range->second, (protocol::ScreenPoint{4, 1}));
    QCOMPARE(model.selectedColumns(0), (std::optional<std::pair<int, int>>{{7, 9}}));
    QCOMPARE(model.selectedColumns(1), (std::optional<std::pair<int, int>>{{0, 4}}));
    QVERIFY(!model.selectedColumns(2).has_value());

    // A new width (reflow) drops the selection.
    model.apply(update(12, 4, 0, true));
    QVERIFY(!model.hasSelection());
}

void TestClientRender::wordAndLineSelection()
{
    ScreenModel model;
    auto screen = update(30, 2, 0, true);
    screen.lines = {line(0, QStringLiteral("ls ~/src/bar.txt done"))};
    model.apply(screen);
    QCOMPARE(model.cellText(0, 9).toString(), QStringLiteral("b"));
    QVERIFY(model.cellText(0, 25).isEmpty());

    // Double-click inside a path selects the whole path.
    model.startSelection({10, 0}, client::SelectionMode::Word, false);
    auto range = model.selectionRange();
    QCOMPARE(range->first, (protocol::ScreenPoint{3, 0}));
    QCOMPARE(range->second, (protocol::ScreenPoint{15, 0}));

    // On a space the word is just that cell.
    model.startSelection({2, 0}, client::SelectionMode::Word, false);
    range = model.selectionRange();
    QCOMPARE(range->first, range->second);

    model.startSelection({5, 0}, client::SelectionMode::Line, false);
    model.extendSelection({1, 1});
    range = model.selectionRange();
    QCOMPARE(range->first, (protocol::ScreenPoint{0, 0}));
    QCOMPARE(range->second, (protocol::ScreenPoint{29, 1}));
}

void TestClientRender::rectangleSelection()
{
    ScreenModel model;
    model.apply(update(10, 4, 0, true));
    model.startSelection({6, 3}, client::SelectionMode::Character, true);
    model.extendSelection({2, 1});
    QVERIFY(model.selectionIsRectangle());
    const auto range = model.selectionRange();
    QCOMPARE(range->first, (protocol::ScreenPoint{2, 1}));
    QCOMPARE(range->second, (protocol::ScreenPoint{6, 3}));
    QCOMPARE(model.selectedColumns(2), (std::optional<std::pair<int, int>>{{2, 6}}));
}

void TestClientRender::bundledFontsAreAvailable()
{
    // Either the bundled copy or an installed one: the default look must not
    // depend on what the system happens to ship.
    client::loadBundledFonts();

    for (const client::BundledFont& font : client::bundledFonts()) {
        QVERIFY2(QFontDatabase::hasFamily(font.family), qPrintable(font.family));

        for (const char* path : font.files) {
            QVERIFY2(QFile::exists(QString::fromLatin1(path)), path);
        }
    }

    // The primary font sets the cell metrics; the symbols font only fills in.
    QCOMPARE(QFontInfo(client::theme::terminalFont()).family(), QStringLiteral("JetBrains Mono"));
    QVERIFY(QFontInfo(client::theme::terminalFont()).fixedPitch());
    QCOMPARE(QFontInfo(client::theme::uiFont(13)).family(), QStringLiteral("Inter"));

    // A Nerd Font icon (Private Use Area, nf-dev-git) has a real glyph.
    QVERIFY(QRawFont::fromFont(QFont(QStringLiteral("Symbols Nerd Font Mono"))).supportsCharacter(QChar(0xE702)));
}

void TestClientRender::metricsAreWholeDevicePixels()
{
    TerminalRenderer renderer(client::theme::terminalFont());

    for (const qreal dpr : {1.0, 1.25, 1.5, 1.75, 2.0}) {
        renderer.setDevicePixelRatio(dpr);
        const auto& metrics = renderer.metrics();
        QVERIFY(metrics.cellWidth > 0 && metrics.cellHeight > 0);
        QVERIFY(metrics.baseline > 0 && metrics.baseline < metrics.cellHeight);

        // Cell (3, 2) starts exactly on a device pixel.
        const QRectF cell = metrics.cellRect(3, 2);
        QCOMPARE(cell.left() * dpr, static_cast<qreal>(metrics.padding + (3 * metrics.cellWidth)));
        QCOMPARE(cell.top() * dpr, static_cast<qreal>(metrics.padding + (2 * metrics.cellHeight)));
    }
}

void TestClientRender::boxDrawingHasNoSeams()
{
    // A vertical line stacked over three rows, and full blocks side by side,
    // must leave no background pixels between cells at fractional scales.
    for (const qreal dpr : {1.0, 1.25, 1.5}) {
        TerminalRenderer renderer(client::theme::terminalFont());
        renderer.setDevicePixelRatio(dpr);
        const auto& m = renderer.metrics();
        auto screen = update(4, 3, 0, true);
        screen.lines = {line(0, QStringLiteral("│███")), line(1, QStringLiteral("│███")), line(2, QStringLiteral("│███"))};
        screen.cursor.visible = false;
        ScreenModel model;
        model.apply(screen);
        const QSize logical(static_cast<int>(((2 * m.padding) + (4 * m.cellWidth)) / dpr) + 1, static_cast<int>(((2 * m.padding) + (3 * m.cellHeight)) / dpr) + 1);
        const QImage image = renderer.renderScreen(model, logical, true);
        const QRgb background = QColor(0x0E, 0x10, 0x14).rgb();

        // Down the middle of the line's column, through every row boundary.
        const int lineX = m.padding + (m.cellWidth / 2);

        for (int y = m.padding; y < m.padding + (3 * m.cellHeight); ++y) {
            QVERIFY2(image.pixel(lineX, y) != background, qPrintable(QStringLiteral("gap in │ at y=%1, dpr %2").arg(y).arg(dpr)));
        }

        // Across the blocks, through every cell and row boundary.
        for (int y = m.padding; y < m.padding + (3 * m.cellHeight); ++y) {
            for (int x = m.padding + m.cellWidth; x < m.padding + (4 * m.cellWidth); ++x) {
                QVERIFY2(image.pixel(x, y) != background, qPrintable(QStringLiteral("gap in █ at %1,%2, dpr %3").arg(x).arg(y).arg(dpr)));
            }
        }
    }
}

void TestClientRender::powerlineSeparatorsFillTheCell()
{
    // A solid right arrow (U+E0B0) after a full block: its flat side spans
    // the whole cell height, its tip reaches the right edge at mid height,
    // and the corners beyond the slanted sides stay background.
    for (const qreal dpr : {1.0, 1.25, 1.5}) {
        TerminalRenderer renderer(client::theme::terminalFont());
        renderer.setDevicePixelRatio(dpr);
        const auto& m = renderer.metrics();
        auto screen = update(3, 1, 0, true);
        screen.lines = {line(0, QStringLiteral("█\ue0b0 "))};
        screen.cursor.visible = false;
        ScreenModel model;
        model.apply(screen);
        const QSize logical(static_cast<int>(((2 * m.padding) + (3 * m.cellWidth)) / dpr) + 1, static_cast<int>(((2 * m.padding) + m.cellHeight) / dpr) + 1);
        const QImage image = renderer.renderScreen(model, logical, true);
        const QRgb background = QColor(0x0E, 0x10, 0x14).rgb();
        const int left = m.padding + m.cellWidth;
        const int right = left + m.cellWidth - 1;
        const int top = m.padding;
        const int bottom = top + m.cellHeight - 1;

        // The outermost pixel rows hold only a sliver of the slanted sides.
        for (int y = top + 1; y < bottom; ++y) {
            QVERIFY2(image.pixel(left, y) != background, qPrintable(QStringLiteral("gap beside the arrow at y=%1, dpr %2").arg(y).arg(dpr)));
        }

        QVERIFY(image.pixel(right - 1, top + (m.cellHeight / 2)) != background);
        QCOMPARE(image.pixel(right, top), background);
        QCOMPARE(image.pixel(right, bottom), background);
    }
}

void TestClientRender::brailleAndSextantsAreDrawnOnTheCellGrid()
{
    for (const qreal dpr : {1.0, 1.25, 1.5}) {
        TerminalRenderer renderer(client::theme::terminalFont());
        renderer.setDevicePixelRatio(dpr);
        const auto& m = renderer.metrics();
        auto screen = update(6, 1, 0, true);

        // Cells: all eight dots twice, dot 1 alone, the empty pattern, then
        // sextant-235 (U+1FB14, just past the skipped left half block) and
        // sextant-1 (U+1FB00). Sextants are surrogate pairs: one cell each.
        protocol::Line row = line(0, QStringLiteral("⣿⣿⠁⠀"));
        row.runs.back().appendCell(QStringView(u"\U0001FB14"));
        row.runs.back().appendCell(QStringView(u"\U0001FB00"));
        screen.lines = {row};
        screen.cursor.visible = false;
        ScreenModel model;
        model.apply(screen);
        const QSize logical(static_cast<int>(((2 * m.padding) + (6 * m.cellWidth)) / dpr) + 1, static_cast<int>(((2 * m.padding) + m.cellHeight) / dpr) + 1);
        const QImage image = renderer.renderScreen(model, logical, true);
        const QRgb background = QColor(0x0E, 0x10, 0x14).rgb();
        const int top = m.padding;

        // Whether a pixel of the given cell, relative to its corner, has ink.
        const auto ink = [&](int column, int x, int y) {
            return image.pixel(m.padding + (column * m.cellWidth) + x, top + y) != background;
        };

        // Ink inside a part of a cell given in halves of its width and nths of its height.
        const auto inkIn = [&](int column, int half, int part, int parts) {
            for (int y = (m.cellHeight * part) / parts; y < (m.cellHeight * (part + 1)) / parts; ++y) {
                for (int x = (m.cellWidth * half) / 2; x < (m.cellWidth * (half + 1)) / 2; ++x) {
                    if (ink(column, x, y)) {
                        return true;
                    }
                }
            }

            return false;
        };

        // Full braille: a dot in every eighth, the same pixels in both cells
        // (an even pitch), and gaps between the dots.
        int inked = 0;

        for (int y = 0; y < m.cellHeight; ++y) {
            for (int x = 0; x < m.cellWidth; ++x) {
                QCOMPARE(ink(0, x, y), ink(1, x, y));
                inked += ink(0, x, y) ? 1 : 0;
            }
        }

        QVERIFY(inked > 0 && inked < (m.cellWidth * m.cellHeight) / 2);

        for (int part = 0; part < 4; ++part) {
            QVERIFY(inkIn(0, 0, part, 4) && inkIn(0, 1, part, 4));
        }

        // Dot 1 is the top left one; U+2800 is blank.
        QVERIFY(inkIn(2, 0, 0, 4));
        QVERIFY(!inkIn(2, 1, 0, 4) && !inkIn(2, 0, 1, 4) && !inkIn(2, 0, 3, 4) && !inkIn(2, 1, 3, 4));

        for (int part = 0; part < 4; ++part) {
            QVERIFY(!inkIn(3, 0, part, 4) && !inkIn(3, 1, part, 4));
        }

        // Sextant-235: top right, middle left, bottom left; blocks are solid.
        QVERIFY(!inkIn(4, 0, 0, 3) && inkIn(4, 1, 0, 3));
        QVERIFY(inkIn(4, 0, 1, 3) && !inkIn(4, 1, 1, 3));
        QVERIFY(inkIn(4, 0, 2, 3) && !inkIn(4, 1, 2, 3));
        QVERIFY(ink(4, 0, m.cellHeight - 1) && ink(4, m.cellWidth - 1, 0));

        // Sextant-1: only the top left block.
        QVERIFY(inkIn(5, 0, 0, 3) && ink(5, 0, 0));
        QVERIFY(!inkIn(5, 1, 0, 3) && !inkIn(5, 0, 1, 3) && !inkIn(5, 1, 1, 3) && !inkIn(5, 0, 2, 3) && !inkIn(5, 1, 2, 3));
    }
}

void TestClientRender::missingFontFamilyFallsBackToBundled()
{
    const config::Settings previous = client::theme::settings(); // NOLINT(performance-unnecessary-copy-initialization): a snapshot to restore; setSettings overwrites what settings() refers to
    config::Settings changed = previous;
    changed.fontFamily = QStringLiteral("No Such Font Family 7f3a");
    client::theme::setSettings(changed);
    QCOMPARE(QFontInfo(client::theme::terminalFont()).family(), QStringLiteral("JetBrains Mono"));

    // An empty family asks for the system's monospace, not the bundled font first.
    changed.fontFamily.clear();
    client::theme::setSettings(changed);
    QCOMPARE(client::theme::terminalFont().families().constFirst(), QStringLiteral("monospace"));

    // A generic name is the system's font for it, not skipped in favor of
    // the bundled one (which is what Qt does with an alias in a family list).
    for (const QString& generic : {QStringLiteral("monospace"), QStringLiteral("sans-serif")}) {
        const QString expected = QFontInfo(QFont(generic)).family();
        changed.fontFamily = generic;
        client::theme::setSettings(changed);
        QCOMPARE(QFontInfo(client::theme::terminalFont()).family(), expected);
    }

    client::theme::setSettings(previous);
}

void TestClientRender::translucentBackgroundDoesNotStack()
{
    const config::Settings previous = client::theme::settings(); // NOLINT(performance-unnecessary-copy-initialization): a snapshot to restore; setSettings overwrites what settings() refers to
    config::Settings animated = previous;
    animated.backgroundOpacity = 0.5;

    // Without an animation the opacity setting doesn't apply.
    client::theme::setSettings(animated);
    QCOMPARE(client::theme::terminalBackgroundAlpha(), 1.0);
    QCOMPARE(qAlpha(TerminalRenderer(client::theme::terminalFont()).renderScreen(ScreenModel(), QSize(40, 40), true).pixel(1, 1)), 255);

    animated.backgroundAnimation = QStringLiteral("drift");
    client::theme::setSettings(animated);
    TerminalRenderer renderer(client::theme::terminalFont());
    const auto& m = renderer.metrics();
    auto screen = update(4, 2, 0, true);
    screen.lines = {line(0, QStringLiteral("    "))};
    screen.cursor.visible = false;
    ScreenModel model;
    model.apply(screen);
    const QSize logical((2 * m.padding) + (4 * m.cellWidth), (2 * m.padding) + (2 * m.cellHeight));
    QImage image(logical, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    // Rows repaint over themselves many times; the alpha must stay put.
    {
        QPainter painter(&image);
        renderer.paintPadding(painter, logical, model.colors());

        for (int i = 0; i < 5; ++i) {
            renderer.paintRow(painter, 0, model.rowAt(0), model.cols(), model.colors());
        }
    }

    const int padAlpha = qAlpha(image.pixel(0, 0));
    const int rowAlpha = qAlpha(image.pixel(m.padding + 1, m.padding + 1));
    client::theme::setSettings(previous);
    QVERIFY2(std::abs(padAlpha - 128) <= 1, qPrintable(QString::number(padAlpha)));
    QVERIFY2(std::abs(rowAlpha - 128) <= 1, qPrintable(QString::number(rowAlpha)));
}

void TestClientRender::sampleScreenIsValid()
{
    // The screenshot sample must pass the same validation as real updates.
    const auto sample = client::sampleScreen(QSize(90, 14));
    QVERIFY(protocol::ScreenUpdate::fromJson(sample.toJson()).has_value());
    const auto small = client::sampleScreen(QSize(20, 4));
    QVERIFY(protocol::ScreenUpdate::fromJson(small.toJson()).has_value());
}

void TestClientRender::tipGuardKeepsTipsOffThePointer()
{
    QWidget window;
    window.resize(400, 300);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    client::TipGuard guard;
    QApplication::instance()->installEventFilter(&guard);
    const QPoint origin = window.mapToGlobal(QPoint(0, 0));
    QLabel tip(QStringLiteral("Split Right"), &window, Qt::ToolTip);
    tip.adjustSize();

    // Where QToolTip puts it with a too small cursor size: pushed down clear
    // of the cursor, and the pointer can't enter it.
    QCursor::setPos(origin + QPoint(50, 50));
    tip.move(origin + QPoint(52, 52));
    tip.show();
    QVERIFY(tip.windowHandle()->flags().testFlag(Qt::WindowTransparentForInput));
    QCOMPARE(tip.y(), origin.y() + 50 + 24);
    QCOMPARE(tip.x(), origin.x() + 52);
    tip.hide();

    // No room below inside the window: flipped above the pointer.
    QCursor::setPos(origin + QPoint(50, 290));
    tip.move(origin + QPoint(52, 292));
    tip.show();
    QCOMPARE(tip.geometry().bottom(), origin.y() + 290 - 7);
    tip.hide();

    // Already above the pointer (TipAbove's placement): left alone.
    tip.move(origin + QPoint(20, 100));
    tip.show();
    QCOMPARE(tip.pos(), origin + QPoint(20, 100));
}

void TestClientRender::shellQuoting()
{
    QCOMPARE(client::shellQuote(u"/home/me/shot.png"), QStringLiteral("/home/me/shot.png"));
    QCOMPARE(client::shellQuote(u"/tmp/año-1+2=3@x%,y:z"), QStringLiteral("/tmp/año-1+2=3@x%,y:z"));
    QCOMPARE(client::shellQuote(u"/tmp/my shot.png"), QStringLiteral("'/tmp/my shot.png'"));
    QCOMPARE(client::shellQuote(u"/tmp/it's $HOME"), QStringLiteral("/tmp/it\\'s\\ \\$HOME"));
    QCOMPARE(client::shellQuote(u"/tmp/it's.png"), QStringLiteral("/tmp/it\\'s.png"));
    QCOMPARE(client::shellQuote(u""), QStringLiteral("''"));

    // A non-BMP character keeps its surrogate pair whole when escaping.
    QCOMPARE(client::shellQuote(u"/tmp/it's \U0001F600.png"), QStringLiteral("/tmp/it\\'s\\ \U0001F600.png"));
}

void TestClientRender::dropPastesQuotedPaths()
{
    // Files (Claude Code attaches dropped image paths): quoted local paths,
    // each followed by a space; remote URLs as they are.
    QMimeData files;

    files.setUrls({
        QUrl::fromLocalFile(QStringLiteral("/tmp/shot one.png")),
        QUrl::fromLocalFile(QStringLiteral("/tmp/b.jpg")),
        QUrl(QStringLiteral("https://example.com/c.png")),
    });

    files.setText(QStringLiteral("ignored"));
    QCOMPARE(client::dropPasteText(files), QStringLiteral("'/tmp/shot one.png' /tmp/b.jpg https://example.com/c.png "));

    // Plain text pastes as it is.
    QMimeData text;
    text.setText(QStringLiteral("echo hi"));
    QCOMPARE(client::dropPasteText(text), QStringLiteral("echo hi"));

    // Neither: nothing to paste.
    QMimeData empty;
    empty.setData(QStringLiteral("application/octet-stream"), QByteArray("x"));
    QVERIFY(client::dropPasteText(empty).isEmpty());
}

void TestClientRender::urlDetection()
{
    ScreenModel model;
    auto frame = update(30, 6, 0, true);
    frame.lines.push_back(line(0, QStringLiteral("see (https://example.com/a).")));
    frame.lines.push_back(line(1, QStringLiteral("https://en.wikipedia.org/wiki/")));
    frame.lines.back().wrapped = true;
    frame.lines.push_back(line(2, QStringLiteral("Foo_(bar), ok")));
    frame.lines.push_back(line(3, QStringLiteral("bare https:/// nope")));
    frame.lines.push_back(line(4, QStringLiteral("│HTTPS://example.com/b│nick")));
    frame.lines.push_back(line(5, QStringLiteral("http://[::1]:8080/ok")));
    model.apply(frame);

    // Parenthesized URL with trailing period: trims both "." and unmatched ")".
    const auto first = client::urlAtCell(model, protocol::ScreenPoint{10, 0});
    QVERIFY(first.has_value());
    QCOMPARE(first->url, QStringLiteral("https://example.com/a"));
    QCOMPARE(first->spans.size(), std::size_t{1});
    QCOMPARE(first->spans.front().firstColumn, 5);
    QCOMPARE(first->spans.front().lastColumn, 25);

    // Outside the trimmed URL (on ")" or "."): nothing.
    QVERIFY(!client::urlAtCell(model, protocol::ScreenPoint{0, 0}).has_value());
    QVERIFY(!client::urlAtCell(model, protocol::ScreenPoint{26, 0}).has_value());
    QVERIFY(!client::urlAtCell(model, protocol::ScreenPoint{27, 0}).has_value());

    // Soft-wrapped URL with balanced parentheses and trailing comma.
    const auto wrapped = client::urlAtCell(model, protocol::ScreenPoint{2, 2});
    QVERIFY(wrapped.has_value());
    QCOMPARE(wrapped->url, QStringLiteral("https://en.wikipedia.org/wiki/Foo_(bar)"));
    QCOMPARE(wrapped->spans.size(), std::size_t{2});
    QCOMPARE(wrapped->spans.at(0), (client::DetectedUrl::Span{.row = 1, .firstColumn = 0, .lastColumn = 29}));
    QCOMPARE(wrapped->spans.at(1), (client::DetectedUrl::Span{.row = 2, .firstColumn = 0, .lastColumn = 8}));

    // Hostless scheme: ignored.
    QVERIFY(!client::urlAtCell(model, protocol::ScreenPoint{7, 3}).has_value());

    // TUI box-drawing border stops the URL cleanly; uppercase scheme works.
    const auto bordered = client::urlAtCell(model, protocol::ScreenPoint{5, 4});
    QVERIFY(bordered.has_value());
    QCOMPARE(bordered->url, QStringLiteral("HTTPS://example.com/b"));
    QCOMPARE(bordered->spans.size(), std::size_t{1});
    QCOMPARE(bordered->spans.front().firstColumn, 1);
    QCOMPARE(bordered->spans.front().lastColumn, 21);

    // IPv6 host in brackets stays intact.
    const auto ipv6 = client::urlAtCell(model, protocol::ScreenPoint{10, 5});
    QVERIFY(ipv6.has_value());
    QCOMPARE(ipv6->url, QStringLiteral("http://[::1]:8080/ok"));
}

void TestClientRender::tabBadges()
{
    const QString home = QDir::homePath();
    protocol::TabLayout tab;
    tab.name = QStringLiteral("zsh");

    // An automatic name: the directory's last segment, home and root as such.
    QCOMPARE(client::tabBadgeKey(tab, QStringLiteral("/mnt/code/matute/")), QStringLiteral("matute"));
    QCOMPARE(client::tabBadgeKey(tab, home), QStringLiteral("~"));
    QCOMPARE(client::tabBadgeKey(tab, QStringLiteral("/")), QStringLiteral("/"));
    QCOMPARE(client::tabBadgeKey(tab, QString()), QStringLiteral("zsh"));

    // A custom name wins over the directory.
    tab.name = QStringLiteral("Real Enough Records");
    tab.customName = true;
    QCOMPARE(client::tabBadgeKey(tab, QStringLiteral("/mnt/code/jabo")), QStringLiteral("Real Enough Records"));

    // A letter (the first letter or digit), in the key's own color.
    client::TabBadge badge = client::tabBadge(tab, {});
    QCOMPARE(badge.text, QStringLiteral("R"));
    QVERIFY(!badge.symbol);
    QCOMPARE(badge.color, client::automaticTabColor(QStringLiteral("real enough records")));
    tab.name = QStringLiteral("4get");
    QCOMPARE(client::tabBadge(tab, {}).text, QStringLiteral("4"));

    // A known word anywhere in the key gives a symbol, whatever its case.
    for (const QString& name : {QStringLiteral("SSH"), QStringLiteral("my-nix-box"), QStringLiteral("WeeChat")}) {
        tab.name = name;
        QVERIFY2(client::tabBadge(tab, {}).symbol, qPrintable(name));
    }

    // Home gets a symbol too.
    tab.customName = false;
    QVERIFY(client::tabBadge(tab, home).symbol);

    // A chosen color wins; the automatic one is stable and always a tab color.
    tab.color = QStringLiteral("pink");
    QCOMPARE(client::tabBadge(tab, home).color, QStringLiteral("pink"));
    QCOMPARE(client::automaticTabColor(QStringLiteral("Matute")), client::automaticTabColor(QStringLiteral("matute")));

    for (const QString& key : {QStringLiteral("a"), QStringLiteral("gsick"), QStringLiteral("~"), QString()}) {
        QVERIFY(protocol::isTabColor(client::automaticTabColor(key)));
    }

    // Every built-in word's glyph is in the generated table and drawn by the
    // bundled font (a font update that drops one fails here, while the app
    // falls back to the letter).
    client::loadBundledFonts();
    const QRawFont symbols = QRawFont::fromFont(client::theme::symbolFont(14));
    tab.customName = true;
    tab.color.clear();

    for (const config::TabSymbolWord& entry : config::builtinTabSymbolWords()) {
        const QString word = QString::fromLatin1(entry.word);
        QVERIFY2(config::nerdFontGlyph(QString::fromLatin1(entry.glyph)).has_value(), entry.glyph.data());
        tab.name = word;
        badge = client::tabBadge(tab, {});
        QVERIFY2(badge.symbol, qPrintable(word));
        const QList<uint> codePoints = badge.text.toUcs4();
        QCOMPARE(codePoints.size(), 1);
        QVERIFY2(symbols.supportsCharacter(codePoints.front()), qPrintable(word));
    }

    // [tabs.symbols]: the whole name first, then a word, before the built-in
    // words; a letter shows as a letter; a glyph the font can't draw (here a
    // snowman, U+2603) is skipped for the next choice.
    const std::map<QString, QString> mine = {
        {QStringLiteral("real enough records"), QStringLiteral("\U000F0025")},
        {QStringLiteral("ssh"), QStringLiteral("x")},
        {QStringLiteral("jabo"), QStringLiteral("\u2603")},
    };

    tab.name = QStringLiteral("Real Enough Records");
    QCOMPARE(client::tabBadge(tab, {}, {}, mine).text, QStringLiteral("\U000F0025"));
    tab.name = QStringLiteral("ssh box");
    badge = client::tabBadge(tab, {}, {}, mine);
    QCOMPARE(badge.text, QStringLiteral("X"));
    QVERIFY(!badge.symbol);
    tab.name = QStringLiteral("Jabo");
    QCOMPARE(client::tabBadge(tab, {}, {}, mine).text, QStringLiteral("J"));

    // A running program wins for an automatic name (not a custom one), but
    // the color stays the directory's; an unknown program changes nothing.
    tab.name = QStringLiteral("Weechat");
    const QString nvim = client::tabBadge(tab, {}, QStringLiteral("nvim")).text;
    QCOMPARE(nvim, client::tabBadge(tab, {}).text);
    tab.customName = false;
    const QString project = QStringLiteral("/mnt/code/gsick");
    badge = client::tabBadge(tab, project, QStringLiteral("nvim"));
    QVERIFY(badge.symbol);
    QCOMPARE(badge.color, client::automaticTabColor(QStringLiteral("gsick")));
    QCOMPARE(client::tabBadge(tab, project, QStringLiteral("frobnicate")).text, QStringLiteral("G"));
    QCOMPARE(client::tabBadge(tab, project).text, QStringLiteral("G"));

    // The tab's own icon wins over its program, its name and [tabs.symbols]
    // (a letter shows uppercase); one the font can't draw is skipped.
    tab.icon = QStringLiteral("\uF135");
    QCOMPARE(client::tabBadge(tab, project, QStringLiteral("nvim"), mine).text, QStringLiteral("\uF135"));
    tab.icon = QStringLiteral("q");
    badge = client::tabBadge(tab, project, QStringLiteral("nvim"));
    QCOMPARE(badge.text, QStringLiteral("Q"));
    QVERIFY(!badge.symbol);
    tab.icon = QStringLiteral("\u2603");
    QCOMPARE(client::tabBadge(tab, project).text, QStringLiteral("G"));
    tab.icon.clear();
    QVERIFY(client::iconBadge(QStringLiteral("\uF135")).has_value());
    QVERIFY(!client::iconBadge(QStringLiteral("\u2603")).has_value());

    // [tabs.colors]: the whole key first, then a word; the tab's own color
    // wins; the program never picks it.
    const std::map<QString, QString> colors = {
        {QStringLiteral("gsick"), QStringLiteral("teal")},
        {QStringLiteral("real enough records"), QStringLiteral("orange")},
        {QStringLiteral("records"), QStringLiteral("blue")},
        {QStringLiteral("nvim"), QStringLiteral("red")},
    };

    QCOMPARE(client::tabBadge(tab, project, QStringLiteral("nvim"), {}, colors).color, QStringLiteral("teal"));
    QCOMPARE(client::tabBadge(tab, QStringLiteral("/mnt/old-records"), {}, {}, colors).color, QStringLiteral("blue"));
    QCOMPARE(client::tabBadge(tab, QStringLiteral("/mnt/elsewhere"), {}, {}, colors).color, client::automaticTabColor(QStringLiteral("elsewhere")));
    tab.customName = true;
    tab.name = QStringLiteral("Real Enough Records");
    QCOMPARE(client::tabBadge(tab, {}, {}, {}, colors).color, QStringLiteral("orange"));
    tab.color = QStringLiteral("purple");
    QCOMPARE(client::tabBadge(tab, {}, {}, {}, colors).color, QStringLiteral("purple"));
    tab.color.clear();

    // [tabs.backgrounds] matches like [tabs.colors]; the tab's own wins,
    // and one this version doesn't have counts as none.
    const std::map<QString, QString> backgrounds = {
        {QStringLiteral("records"), QStringLiteral("ink")},
        {QStringLiteral("real enough records"), QStringLiteral("kaleido")},
    };

    QCOMPARE(client::tabBackground(tab, {}, backgrounds), QStringLiteral("kaleido"));
    tab.background = QStringLiteral("off");
    QCOMPARE(client::tabBackground(tab, {}, backgrounds), QStringLiteral("off"));
    tab.background = QStringLiteral("gone-preset");
    QCOMPARE(client::tabBackground(tab, {}, backgrounds), QStringLiteral("kaleido"));
    tab.background.clear();
    tab.customName = false;
    QCOMPARE(client::tabBackground(tab, QStringLiteral("/mnt/old-records"), backgrounds), QStringLiteral("ink"));
    QVERIFY(client::tabBackground(tab, QStringLiteral("/mnt/elsewhere"), backgrounds).isEmpty());
    tab.customName = true;

    for (const QLatin1StringView color : protocol::kTabColors) {
        QVERIFY(client::theme::tabColor(color).isValid());
    }

    QVERIFY(!client::theme::tabColor(QStringLiteral("chartreuse")).isValid());
}

void TestClientRender::colorPicker()
{
    client::ColorPicker picker;
    picker.resize(picker.sizeHint());
    QSignalSpy picked(&picker, &client::ColorPicker::colorPicked);

    // Unknown colors show as automatic; setColor doesn't emit.
    picker.setColor(QStringLiteral("chartreuse"));
    QVERIFY(picker.color().isEmpty());
    picker.setColor(QStringLiteral("blue"));
    QCOMPARE(picker.color(), QStringLiteral("blue"));
    QCOMPARE(picked.count(), 0);

    // Swatch 1 is the first color, 0 is automatic.
    QTest::mouseClick(&picker, Qt::LeftButton, {}, picker.swatchRect(1).center());
    QCOMPARE(picker.color(), QStringLiteral("red"));
    QTest::mouseClick(&picker, Qt::LeftButton, {}, picker.swatchRect(0).center());
    QVERIFY(picker.color().isEmpty());
    QCOMPARE(picked.count(), 2);

    // The arrows step through them and stop at the ends.
    QTest::keyClick(&picker, Qt::Key_Left);
    QVERIFY(picker.color().isEmpty());
    QTest::keyClick(&picker, Qt::Key_Right);
    QCOMPARE(picker.color(), QStringLiteral("red"));
    QCOMPARE(picked.count(), 3);
}

// A menu with a long submenu is a tall window. Opened low on the screen the
// window has to move up to fit, but the main card stays where it was asked
// for, and the submenu still fits inside the window.
void TestClientRender::popupMenuStaysAtItsPosition()
{
    using matute::client::MenuItem;
    QWidget parent;
    matute::client::PopupMenu menu(&parent);
    std::vector<MenuItem> sub;
    sub.reserve(20);

    for (int i = 0; i < 20; ++i) {
        sub.push_back(MenuItem{.label = QStringLiteral("Tab %1").arg(i)});
    }

    std::vector<MenuItem> items;
    items.push_back(MenuItem{.label = QStringLiteral("Rename")});
    items.push_back(MenuItem{.label = QStringLiteral("Make Subtab Of"), .submenu = std::move(sub)});
    menu.setItems(std::move(items));
    QVERIFY(menu.height() > 4 * menu.cardSize().height());
    const QRect screen = QGuiApplication::primaryScreen()->availableGeometry();

    // Near the top there is room below: nothing moves.
    const QPoint high = screen.topLeft() + QPoint(40, 40);
    menu.popup(high, false);
    QCOMPARE(menu.cardPosition(), high);
    menu.hide();

    // Low on the screen the window moves up, the card does not.
    const QPoint low(screen.left() + 40, screen.bottom() - menu.cardSize().height() - 60);
    menu.popup(low, false);
    QVERIFY(menu.y() < low.y() - menu.cardSize().height());
    QCOMPARE(menu.cardPosition(), low);
    menu.setCurrentItem(1, 0);
    QCOMPARE(menu.openSubmenu(), 1);
    menu.hide();
}

QTEST_MAIN(TestClientRender)
#include "test_client_render.moc"
