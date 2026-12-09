// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

// The GUI's screen model and renderer, without a daemon.

#include "client/screen_model.h"
#include "client/screenshots.h"
#include "client/terminal_renderer.h"
#include "client/theme.h"

#include <QTest>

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
    void metricsAreWholeDevicePixels();
    void boxDrawingHasNoSeams();
    void sampleScreenIsValid();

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

    // A page fetched for an older state is ignored.
    page.rows = {line(50, QStringLiteral("stale"))};
    model.storeHistory(page);
    QVERIFY(model.rowAt(50) == nullptr);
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

    // New width: the daemon reflowed, cached row numbers are meaningless.
    model.apply(update(20, 3, 6, true));
    QVERIFY(model.rowAt(5) == nullptr);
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

void TestClientRender::sampleScreenIsValid()
{
    // The screenshot sample must pass the same validation as real updates.
    const auto sample = client::sampleScreen(QSize(90, 14));
    QVERIFY(protocol::ScreenUpdate::fromJson(sample.toJson()).has_value());
    const auto small = client::sampleScreen(QSize(20, 4));
    QVERIFY(protocol::ScreenUpdate::fromJson(small.toJson()).has_value());
}

QTEST_MAIN(TestClientRender)
#include "test_client_render.moc"
