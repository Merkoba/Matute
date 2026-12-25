// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/screenshots.h"
#include "client/web_access.h"

#include "client/about.h"
#include "client/action_buttons.h"
#include "client/background_switcher.h"
#include "client/buttons_window.h"
#include "client/background_view.h"
#include "client/code_editor.h"
#include "client/command_palette.h"
#include "client/controls.h"
#include "client/find_bar.h"
#include "client/icon_picker.h"
#include "client/key_bindings_window.h"
#include "client/icons.h"
#include "client/layouts_window.h"
#include "client/main_window.h"
#include "client/overlay.h"
#include "client/pane_frame.h"
#include "client/popup_menu.h"
#include "client/settings_store.h"
#include "client/settings_window.h"
#include "client/shortcuts.h"
#include "client/tab_list.h"
#include "client/tab_peek.h"
#include "client/screen_model.h"
#include "client/sidebar.h"
#include "client/terminal_area.h"
#include "client/terminal_view.h"
#include "client/terminal_renderer.h"
#include "client/theme.h"
#include "client/title_bar.h"
#include "config/color_themes.h"
#include "config/config_file.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QDir>
#include <QLabel>
#include <QSettings>
#include <QTemporaryDir>
#include <QHBoxLayout>
#include <QImage>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTextStream>

#include <array>
#include <utility>

namespace matute::client {

namespace {

using protocol::Rgb;
using protocol::Style;
namespace flag = protocol::styleflag;

// The settings window's screenshot size.
constexpr QSize kSettingsWindowSize(900, 640);
constexpr QSize kLayoutsWindowSize(940, 740);

// Logical size of the terminal screenshots.
constexpr QSize kScreenshotSize(820, 420);

protocol::Rgb rgb(QRgb color)
{
    return Rgb{static_cast<std::uint8_t>(qRed(color)), static_cast<std::uint8_t>(qGreen(color)), static_cast<std::uint8_t>(qBlue(color))};
}

protocol::Rgb palette(int index)
{
    return rgb(theme::settings().palette.at(static_cast<std::size_t>(index)));
}

std::uint16_t underline(protocol::Underline kind)
{
    return static_cast<std::uint16_t>(static_cast<unsigned>(kind) << flag::kUnderlineShift);
}

// Builds lines run by run, keeping the style table and the column.
class LineBuilder {
public:
    LineBuilder(protocol::ScreenUpdate& update, std::uint32_t y)
        : m_update(update)
    {
        m_line.y = y;
    }

    LineBuilder& text(const QString& text, const Style& style = {}, std::uint8_t width = 1)
    {
        protocol::Run run;
        run.x = m_column;
        run.style = styleIndex(style);
        run.width = width;
        qsizetype offset = 0;

        while (offset < text.size()) {
            const qsizetype length = text[offset].isHighSurrogate() ? 2 : 1;
            run.appendCell(QStringView(text).sliced(offset, length));
            offset += length;
        }

        m_column = static_cast<std::uint16_t>(m_column + run.columns());
        m_line.runs.push_back(std::move(run));
        return *this;
    }

    // Skips columns (left blank).
    LineBuilder& gap(int columns)
    {
        m_column = static_cast<std::uint16_t>(m_column + columns);
        return *this;
    }

    [[nodiscard]] std::uint16_t column() const { return m_column; }

    void finish()
    {
        // Drop anything past the grid (the sample is wider than small grids).
        std::erase_if(m_line.runs, [this](const protocol::Run& run) {
            return run.x + run.columns() > m_update.cols;
        });

        m_update.lines.push_back(std::move(m_line));
    }

private:
    std::uint16_t styleIndex(const Style& style)
    {
        for (std::size_t i = 0; i < m_update.styles.size(); ++i) {
            if (m_update.styles[i] == style) {
                return static_cast<std::uint16_t>(i);
            }
        }

        m_update.styles.push_back(style);
        return static_cast<std::uint16_t>(m_update.styles.size() - 1);
    }

    protocol::ScreenUpdate& m_update;
    protocol::Line m_line;
    std::uint16_t m_column = 0;
};

Style fg(int index, std::uint16_t flags = 0)
{
    return Style{palette(index), std::nullopt, std::nullopt, flags};
}

Style bg(Rgb color)
{
    return Style{std::nullopt, color, std::nullopt, 0};
}

int saveImage(const QImage& image, const QString& path)
{
    if (!image.save(path)) {
        QTextStream(stderr) << "could not write " << path << '\n';
        return 1;
    }

    QTextStream(stdout) << path << '\n';
    return 0;
}

// Renders a widget (not shown) into an image at a device pixel ratio.
QImage grabWidget(QWidget& widget, qreal scale)
{
    widget.ensurePolished();

    if (QLayout* layout = widget.layout()) {
        layout->activate();
    }

    QImage image((QSizeF(widget.size()) * scale).toSize(), QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(scale);
    image.fill(Qt::transparent);
    widget.render(&image);
    return image;
}

// Grabs a widget at a scale (1 or 2) into <dir>/<name>-<scale>x.png; 1 if
// that failed, else 0.
int shoot(QWidget& widget, qreal scale, const QString& dir, const QString& name)
{
    return saveImage(grabWidget(widget, scale), QStringLiteral("%1/%2-%3x.png").arg(dir, name, QString::number(scale)));
}

// A sheet of the painted controls and icons on the sidebar and card backgrounds.
class ControlsSheet : public QWidget {
public:
    ControlsSheet()
    {
        resize(560, 200);
        auto* newTab = new TextButton(QStringLiteral("New Tab"), TextButton::Kind::Flat, this);
        newTab->setIcon(Icon::Plus);
        newTab->setTextAlignment(Qt::AlignLeft);
        newTab->setGeometry(16, 16, 114, theme::kActionRowHeight);
        (new IconButton(Icon::GoBack, this))->setGeometry(136, 16, 32, 32);
        (new IconButton(Icon::SplitRight, this))->setGeometry(172, 16, 32, 32);
        (new IconButton(Icon::SplitDown, this))->setGeometry(208, 16, 32, 32);
        auto* cancel = new TextButton(QStringLiteral("Cancel"), TextButton::Kind::Normal, this);
        cancel->setGeometry(QRect(QPoint(296, 136), cancel->sizeHint()));
        auto* close = new TextButton(QStringLiteral("Close Tab"), TextButton::Kind::Destructive, this);
        close->setGeometry(QRect(QPoint(392, 136), close->sizeHint()));
        auto* reconnect = new TextButton(QStringLiteral("Reconnect"), TextButton::Kind::Primary, this);
        reconnect->setGeometry(QRect(QPoint(296, 96), reconnect->sizeHint()));
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), theme::color(theme::kBgSidebar));
        painter.fillRect(QRect(0, 64, 256, height() - 64), theme::color(theme::kBgTerminal));
        paintCard(painter, QRectF(280, 72, 260, 112));
        int x = 16;

        for (const Icon icon : {Icon::Plus, Icon::X, Icon::ChevronDown, Icon::ChevronLeft, Icon::ChevronRight, Icon::Check, Icon::GoBack, Icon::SplitRight, Icon::SplitDown}) {
            paintIcon(painter, QRectF(x, 80, 24, 24), icon, theme::kIconSize, theme::color(theme::kText));
            x += 36;
        }

        // The window buttons, under the wordmark.
        x = 16;

        for (const Icon icon : {Icon::Minimize, Icon::Maximize, Icon::Restore}) {
            paintIcon(painter, QRectF(x, 168, 24, 24), icon, theme::kIconSize, theme::color(theme::kText));
            x += 36;
        }

        paintIcon(painter, QRectF(16, 120, 40, 40), Icon::AppIcon, 40);
        painter.setPen(theme::color(theme::kText));
        painter.setFont(theme::uiFont(theme::kUiTitlePx, QFont::DemiBold));
        painter.drawText(QRectF(64, 120, 180, 40), Qt::AlignVCenter, QStringLiteral("Matute"));
    }
};

// Logical size of the window screenshots.
constexpr QSize kWindowSize(1100, 640);

// A tab of the sample session.
protocol::TabLayout sampleTab(protocol::TabId id, const QString& name, protocol::LayoutNode root, protocol::PaneId focused)
{
    return protocol::TabLayout{.id = id, .name = name, .customName = false, .focusedPane = focused, .root = std::move(root)};
}

QJsonObject sampleMeta(protocol::PaneId pane, const QString& title, const QString& cwd, protocol::AgentState state = protocol::AgentState::None, const QString& message = {})
{
    return {
        {QStringLiteral("pane"), static_cast<qint64>(pane)},
        {QStringLiteral("title"), title},
        {QStringLiteral("cwd"), cwd},
        {QStringLiteral("agent"),
         QJsonObject{
             {QStringLiteral("state"), protocol::agentStateName(state)},
             {QStringLiteral("name"), QStringLiteral("claude")},
             {QStringLiteral("message"), message},
         }},
    };
}

// Fills every visible view with the sample screen at its own grid size, as if
// it had `historyRows` rows of scrollback above it.
void fillViews(MainWindow& window, const protocol::Layout& layout, std::uint32_t historyRows = 0)
{
    QCoreApplication::processEvents();

    for (const protocol::TabLayout& tab : layout.tabs) {
        for (const protocol::PaneId pane : protocol::panesInOrder(tab.root)) {
            TerminalView* view = window.terminalArea().viewFor(pane);

            if (view == nullptr || !view->isVisible()) {
                continue;
            }

            protocol::ScreenUpdate update = sampleScreen(view->fitGrid());
            update.pane = pane;
            update.historyRows = historyRows;
            view->applyUpdate(update);
        }
    }

    QCoreApplication::processEvents();
}

// An agent asking for permission at the bottom of its pane (the tab peek's
// sample), on a grid of `cols` columns.
protocol::ScreenUpdate peekScreen(std::uint16_t cols)
{
    protocol::ScreenUpdate update;
    update.full = true;
    update.cols = cols;
    update.rows = 30;
    update.colors = protocol::ScreenColors{rgb(theme::settings().foreground), rgb(theme::settings().background), std::nullopt};
    update.cursor.visible = false;
    std::uint32_t y = 0;
    const QString rule = QString(cols - 2, QChar(0x2500));

    // A box row: the text, padded to the box's width.
    const auto boxed = [&update, cols](std::uint32_t row, const QString& text, const Style& style = {}) {
        LineBuilder line(update, row);
        line.text(QStringLiteral("\u2502 "), fg(8)).text(text, style);
        line.gap(cols - 3 - static_cast<int>(text.size()));
        line.text(QStringLiteral("\u2502"), fg(8));
        line.finish();
    };

    LineBuilder(update, y++).text(QStringLiteral("\u25CF "), fg(2)).text(QStringLiteral("Read"), fg(15, flag::kBold)).text(QStringLiteral("(src/daemon/screen_flusher.cpp)")).finish();
    LineBuilder(update, y++).text(QStringLiteral("  \u23BF  Read 341 lines"), fg(8)).finish();
    ++y;
    LineBuilder(update, y++).text(QStringLiteral("\u25CF "), fg(2)).text(QStringLiteral("Update"), fg(15, flag::kBold)).text(QStringLiteral("(src/daemon/screen_flusher.cpp)")).finish();
    LineBuilder(update, y++).text(QStringLiteral("  \u23BF  1 addition, 1 removal"), fg(8)).finish();
    LineBuilder(update, y++).text(QStringLiteral("      84   "), fg(8)).text(QStringLiteral("    Client* entry = findClient(client);")).finish();
    LineBuilder(update, y++).text(QStringLiteral("      85 - "), fg(1)).text(QStringLiteral("    if (entry == nullptr || entry->follow != Follow::Watched) {"), bg(Rgb{0x4a, 0x22, 0x26})).finish();
    LineBuilder(update, y++).text(QStringLiteral("      85 + "), fg(2)).text(QStringLiteral("    if (entry == nullptr) {"), bg(Rgb{0x1f, 0x3d, 0x2a})).finish();
    LineBuilder(update, y++).text(QStringLiteral("      86   "), fg(8)).text(QStringLiteral("        return;")).finish();
    ++y;
    LineBuilder(update, y++).text(QStringLiteral("\u256D") + rule + QStringLiteral("\u256E"), fg(8)).finish();
    boxed(y++, QStringLiteral("Edit file"), fg(12, flag::kBold));
    boxed(y++, QString());
    boxed(y++, QStringLiteral("Do you want to make this edit to screen_flusher.cpp?"));
    boxed(y++, QStringLiteral("\u276F 1. Yes"), fg(12));
    boxed(y++, QStringLiteral("  2. Yes, allow all edits during this session"));
    boxed(y++, QStringLiteral("  3. No, and say what to do differently (esc)"));
    LineBuilder(update, y++).text(QStringLiteral("\u2570") + rule + QStringLiteral("\u256F"), fg(8)).finish();
    return update;
}

// The main window with a canned session (no daemon), at 1x: the terminal
// views keep their own backing images at the screen's scale.
int renderWindowScreenshots(const QString& dir, bool light)
{
    // Default preferences (sidebar width etc.), not the user's.
    const QTemporaryDir settingsDir;
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsDir.path());
    int failures = 0;

    // Keep the (virtual) pointer away from the window, so nothing renders hovered.
    QCursor::setPos(-1000, -1000);
    MainWindow window;
    window.resize(kWindowSize);
    window.show();

    // Tab 1 is split three ways (claude | vim over a shell) with pane 1
    // focused; tab 2 is split too; tab 4 has a long name and a deep directory.
    const auto makeSplit = [](protocol::NodeId id, protocol::Orientation orientation, std::vector<protocol::LayoutNode> children, std::vector<double> ratios) {
        protocol::LayoutNode node;
        node.id = id;
        node.orientation = orientation;
        node.children = std::move(children);
        node.ratios = std::move(ratios);
        return node;
    };

    const protocol::LayoutNode stacked = makeSplit(101, protocol::Orientation::Vertical, {protocol::LayoutNode::leaf(6), protocol::LayoutNode::leaf(7)}, {0.6, 0.4});
    const protocol::LayoutNode first = makeSplit(100, protocol::Orientation::Horizontal, {protocol::LayoutNode::leaf(1), stacked}, {0.55, 0.45});
    const protocol::LayoutNode second = makeSplit(102, protocol::Orientation::Horizontal, {protocol::LayoutNode::leaf(2), protocol::LayoutNode::leaf(5)}, {0.5, 0.5});

    const protocol::Layout layout{
        .tabs = {
            sampleTab(1, QStringLiteral("claude"), first, 1),
            // A color picked from the tab menu (the others are automatic).
            [&second] {
                protocol::TabLayout tab = sampleTab(2, QStringLiteral("vim README.md"), second, 2);
                tab.color = QStringLiteral("purple");
                return tab;
            }(),
            sampleTab(3, QStringLiteral("htop"), protocol::LayoutNode::leaf(3), 3),
            sampleTab(4, QStringLiteral("cargo build --release --all-features"), protocol::LayoutNode::leaf(4), 4),
        },
        .activeTab = 1,
    };

    const QString home = QDir::homePath();

    // A pane running a program (its symbol shows on the tab's icon).
    const auto running = [](QJsonObject meta, const QString& program) {
        meta.insert(QStringLiteral("program"), program);
        return meta;
    };

    const QList<QJsonObject> panes = {
        sampleMeta(1, QStringLiteral("claude"), home + QStringLiteral("/code/matute")),
        running(sampleMeta(2, QStringLiteral("vim README.md"), home + QStringLiteral("/code/matute/docs")), QStringLiteral("nvim")),
        running(sampleMeta(3, QStringLiteral("htop"), home), QStringLiteral("htop")),
        sampleMeta(4, QStringLiteral("cargo"), home + QStringLiteral("/projects/some/very/deeply/nested/workspace/crates/engine")),
        sampleMeta(5, QStringLiteral("zsh"), home + QStringLiteral("/code/matute")),
        sampleMeta(6, QStringLiteral("vim"), home + QStringLiteral("/code/matute")),
        sampleMeta(7, QStringLiteral("zsh"), home + QStringLiteral("/code/matute")),
    };

    window.preview(layout, panes);
    fillViews(window, layout);

    // The light interface (interface.theme): the same window, its main menu,
    // the command palette and a dialog are enough to judge the palette.
    if (light) {
        failures += shoot(window, 1.0, dir, QStringLiteral("window-light"));
        failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-light"));
        window.openMainMenu(false);
        QCoreApplication::processEvents();
        failures += shoot(window.mainMenu(), 2.0, dir, QStringLiteral("menu-main-light"));
        window.mainMenu().close();
        window.openCommandPalette();
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("palette-light"));
        window.commandPalette()->dismiss();
        window.showOverlay(window.createConfirmation(QStringLiteral("Close tab \u201Cclaude\u201D?"), QStringLiteral("3 panes \u00B7 running: claude, vim"), QStringLiteral("Close Tab"), [] {}), false);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("dialog-close-tab-light"));
        window.overlay()->dismiss();
        QCoreApplication::processEvents();
        return failures;
    }

    failures += shoot(window, 1.0, dir, QStringLiteral("window"));
    failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar"));

    // The find bar over the focused pane, with "matute" found in both
    // prompts of the sample screen and the bar on the last one.
    if (TerminalView* view = window.terminalArea().viewFor(1); view != nullptr) {
        view->openFind();
        view->findBar()->setText(QStringLiteral("matute"));

        view->showSearchResult(protocol::SearchResult{
            .total = 4,
            .historyDropped = 0,
            .matches = {
                protocol::SearchMatch{{4, 0}, {9, 0}},
                protocol::SearchMatch{{18, 0}, {23, 0}},
                protocol::SearchMatch{{4, 11}, {9, 11}},
                protocol::SearchMatch{{18, 11}, {23, 11}},
            },
        });

        view->findBar()->field()->deselect();
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("window-find"));
        failures += shoot(*view->findBar(), 2.0, dir, QStringLiteral("find-bar"));
        view->closeFind();
    }

    // terminal.scrollbar = "always": every pane with its bar in a strip of
    // its own, a few screens of history above the live output.
    {
        // A copy on purpose: theme::settings() is the global this replaces below.
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)
        config::Settings withScrollbar = previous;
        withScrollbar.scrollbar = QStringLiteral("always");
        theme::setSettings(withScrollbar);
        window.terminalArea().applySettings();
        fillViews(window, layout, 120);
        failures += shoot(window, 1.0, dir, QStringLiteral("window-scrollbar"));
        failures += shoot(window, 2.0, dir, QStringLiteral("window-scrollbar"));
        theme::setSettings(previous);
        window.terminalArea().applySettings();
        fillViews(window, layout);
    }

    // A pane scrolled back a page in its history: the Bottom button shows in
    // its corner (the rows above have no daemon to come from and stay blank).
    if (TerminalView* view = window.terminalArea().viewFor(1); view != nullptr) {
        fillViews(window, layout, 120);
        view->runAction(config::Action::ScrollPageUp);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("window-jump-to-bottom"));
        view->runAction(config::Action::ScrollToBottom);
        fillViews(window, layout);
    }

    // The command palette, unfiltered and narrowed to the split actions.
    window.openCommandPalette();
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("palette"));
    window.commandPalette()->field()->setText(QStringLiteral("split"));
    QCoreApplication::processEvents();
    failures += shoot(window, 2.0, dir, QStringLiteral("palette-filter"));
    window.commandPalette()->dismiss();
    QCoreApplication::processEvents();

    // Agent states: tab 1 has a working pane and one that needs input (the
    // tab shows the more urgent; the split pane gets the attention line),
    // tab 2 is done, tab 3 working, tab 4 idle (no indicator). Animations
    // are frozen mid-turn / mid-pulse.
    const QList<QJsonObject> agentPanes = {
        sampleMeta(1, QStringLiteral("claude"), home + QStringLiteral("/code/matute"), protocol::AgentState::Working),
        sampleMeta(2, QStringLiteral("claude"), home + QStringLiteral("/code/matute/docs"), protocol::AgentState::Done),
        sampleMeta(3, QStringLiteral("claude"), home, protocol::AgentState::Working),
        sampleMeta(4, QStringLiteral("cargo"), home + QStringLiteral("/projects/some/very/deeply/nested/workspace/crates/engine"), protocol::AgentState::Idle),
        sampleMeta(5, QStringLiteral("zsh"), home + QStringLiteral("/code/matute")),
        sampleMeta(6, QStringLiteral("claude"), home + QStringLiteral("/code/matute"), protocol::AgentState::NeedsInput, QStringLiteral("Permission: Bash")),
        sampleMeta(7, QStringLiteral("zsh"), home + QStringLiteral("/code/matute")),
    };

    window.tabList().freezeAnimations(500);
    window.preview(layout, agentPanes);
    fillViews(window, layout);
    failures += shoot(window, 1.0, dir, QStringLiteral("window-agents"));
    failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-agents"));
    failures += shoot(window.titleBar(), 2.0, dir, QStringLiteral("titlebar-agents"));

    // The tab peek (tabs.peek on): the pointer on tab 3, whose agent asks
    // for permission.
    {
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization): a snapshot to restore; setSettings overwrites what settings() refers to
        config::Settings withPeek = previous;
        withPeek.tabPeek = true;
        theme::setSettings(withPeek);

        if (TerminalView* view = window.terminalArea().viewFor(3)) {
            protocol::ScreenUpdate update = peekScreen(78);
            update.pane = 3;
            view->applyUpdate(update);
        }

        QList<QJsonObject> asking = agentPanes;
        asking[2] = sampleMeta(3, QStringLiteral("claude"), home, protocol::AgentState::NeedsInput, QStringLiteral("Permission: Edit"));
        window.preview(layout, asking);
        window.tabPeek().showFor(3);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("window-peek"));
        failures += shoot(window, 2.0, dir, QStringLiteral("window-peek"));

        // The last tab: the same card, with its arrow lower down its edge.
        if (TerminalView* view = window.terminalArea().viewFor(4)) {
            protocol::ScreenUpdate update = peekScreen(78);
            update.pane = 4;
            view->applyUpdate(update);
        }

        window.tabPeek().showFor(4);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("window-peek-low"));

        // tabs.peek-size = "small", on the same tab.
        config::Settings small = withPeek;
        small.tabPeekSize = QStringLiteral("small");
        theme::setSettings(small);
        window.tabPeek().showFor(4);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("window-peek-small"));
        theme::setSettings(previous);
        window.tabPeek().dismiss();
        window.preview(layout, agentPanes);
    }

    // Buttons of the user's own (interface.buttons) after two of the
    // default ones.
    {
        using Kind = config::ButtonDefinition::Kind;

        window.titleBar().actions().setButtons({
            config::ButtonDefinition{.icon = QStringLiteral("cod-reply"), .kind = Kind::Action, .command = QStringLiteral("go-back"), .enter = true},
            config::ButtonDefinition{.icon = QStringLiteral("cod-add"), .kind = Kind::Action, .command = QStringLiteral("new-tab"), .enter = true},
            config::ButtonDefinition{.icon = QStringLiteral("fa-play"), .kind = Kind::Run, .command = QStringLiteral("make test"), .enter = true},
            config::ButtonDefinition{.icon = QStringLiteral("fa-git"), .kind = Kind::Run, .command = QStringLiteral("git status"), .enter = true},
            config::ButtonDefinition{.icon = QStringLiteral("D"), .kind = Kind::Layout, .command = QStringLiteral("dev"), .enter = true},
        });
    }

    QCoreApplication::processEvents();
    failures += shoot(window.titleBar(), 2.0, dir, QStringLiteral("titlebar-buttons"));
    window.updateCustomButtons();
    QCoreApplication::processEvents();

    // A narrow window cuts the title bar's info: status and pill go first,
    // then the directory elides from the left.
    window.resize(560, kWindowSize.height());
    QCoreApplication::processEvents();
    failures += shoot(window.titleBar(), 2.0, dir, QStringLiteral("titlebar-narrow"));
    window.resize(kWindowSize);
    QCoreApplication::processEvents();

    // interface.titlebar = false: the menu button and the action buttons at
    // the top of the sidebar; at the default width only the app icon shows,
    // a wider sidebar has room for the wordmark too.
    window.titleBar().hide();
    window.sidebar().setHeaderVisible(true);
    QCoreApplication::processEvents();
    failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-header"));
    const QSize sidebarSize = window.sidebar().size();
    window.sidebar().resize(320, sidebarSize.height());
    QCoreApplication::processEvents();
    failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-header-wide"));
    window.sidebar().resize(sidebarSize);
    window.sidebar().setHeaderVisible(false);
    window.titleBar().show();
    QCoreApplication::processEvents();

    // The focused pane is inside ssh: OSC 7 names the remote host.
    QList<QJsonObject> remotePanes = agentPanes;
    remotePanes[0] = sampleMeta(1, QStringLiteral("htop"), home + QStringLiteral("/code/matute"));

    remotePanes[0].insert(
        QStringLiteral("remote"),
        QJsonObject{{QStringLiteral("host"), QStringLiteral("buildbox")}, {QStringLiteral("cwd"), QStringLiteral("/srv/builds/nightly")}}
    );

    window.preview(layout, remotePanes);
    failures += shoot(window.titleBar(), 2.0, dir, QStringLiteral("titlebar-remote"));
    window.preview(layout, panes);

    // The close-tab confirmation, as MainWindow::closeTab builds it.
    window.showOverlay(window.createConfirmation(QStringLiteral("Close tab \u201Cclaude\u201D?"), QStringLiteral("3 panes · running: claude, vim"), QStringLiteral("Close Tab"), {}), false);
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("dialog-close-tab"));
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-close-tab"));

    // Closing a tab that has subtabs: the tab, its subtabs or the group.
    window.showOverlay(
        window.createGroupCloseDialog(QStringLiteral("claude"), 2, QStringLiteral("3 panes · running: claude, vim"), QStringLiteral("5 panes · running: claude, vim, make"), {}, {}, {}),
        false
    );

    QCoreApplication::processEvents();
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-close-group"));
    window.overlay()->dismiss();
    QCoreApplication::processEvents();

    // The main menu, the About card and one license text.
    window.openMainMenu(false);
    QCoreApplication::processEvents();
    failures += shoot(window.mainMenu(), 2.0, dir, QStringLiteral("menu-main"));
    window.mainMenu().close();
    // The color theme menu with a group's submenu open (its preview only
    // changes the terminals' colors, and closing the menu undoes it).
    window.openColorThemeMenu(false);
    window.mainMenu().setCurrentItem(4, 3);
    QCoreApplication::processEvents();
    failures += shoot(window.mainMenu(), 2.0, dir, QStringLiteral("menu-color-theme"));
    window.mainMenu().close();
    const auto show = [&window](Overlay* overlay) {
        window.showOverlay(overlay, false);
    };

    show(createAboutDialog(&window, show));
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("dialog-about"));
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-about"));
    show(createShortcutsDialog(&window, [] {}));
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("dialog-shortcuts"));
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-shortcuts"));
    // The Web Access card in its states: on the tailnet (a made-up address
    // and token), only served here (with Tailscale to ask, without it, and
    // after Tailscale refused), and off.
    WebAccess access;
    access.enabled = true;
    access.port = 7717;
    access.tailscale = true;
    access.token = QStringLiteral("k7m2p-x9qtd-4hw8n-b3rvz");
    access.address = QStringLiteral("https://desk.tail1234.ts.net");
    show(createWebAccessDialog(&window, access, {}));
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("dialog-web-access"));
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-web-access"));
    access.address.reset();
    show(createWebAccessDialog(&window, access, {}));
    QCoreApplication::processEvents();
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-web-access-local"));

    access.problem = QStringLiteral(
        "Access denied: serve config denied\n\n"
        "Use 'sudo tailscale serve --bg 7717' or 'tailscale up --operator=$USER' to not require root."
    );

    show(createWebAccessDialog(&window, access, {}));
    QCoreApplication::processEvents();
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-web-access-problem"));
    access.problem.clear();
    access.tailscale = false;
    show(createWebAccessDialog(&window, access, {}));
    QCoreApplication::processEvents();
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-web-access-no-tailscale"));
    access.enabled = false;
    show(createWebAccessDialog(&window, access, {}));
    QCoreApplication::processEvents();
    failures += shoot(*window.overlay(), 2.0, dir, QStringLiteral("dialog-web-access-off"));
    show(createLicenseViewer(&window, thirdPartyComponents().front(), show));
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("dialog-license"));
    window.overlay()->dismiss();
    QCoreApplication::processEvents();

    // The settings window on a file with a typo and a bad color (problem
    // list closed, then open), its reference tab, and the banner the main
    // window shows for such a file.
    {
        // The file sits where it would in a real home, and HOME points at the
        // temp dir while these render, so the window's path label reads
        // ~/.config/matute/config.toml instead of a temp path.
        const QTemporaryDir homeDir;
        const QByteArray savedHome = qgetenv("HOME");
        qputenv("HOME", homeDir.path().toLocal8Bit());
        QDir(homeDir.path()).mkpath(QStringLiteral(".config/matute"));
        const QString path = homeDir.filePath(QStringLiteral(".config/matute/config.toml"));

        const QString sample = QStringLiteral(
            "# Matute settings (TOML).\n"
            "\n"
            "font.family = \"Iosevka Term\"\n"
            "font.szie = 13\n"
            "\n"
            "colors.background = \"#101216\"\n"
            "colors.selection = \"#8a93ff5\"  # one digit short\n"
            "\n"
            "terminal.scrollback-lines = 50000\n"
        );

        if (auto written = config::writeConfigText(path, sample); !written) {
            qWarning().noquote() << "screenshots: cannot write the sample config:" << written.error();
            ++failures;
        }

        SettingsStore store(path);
        store.load();
        SettingsWindow settings(store);
        settings.resize(kSettingsWindowSize);
        settings.show();
        settings.showFile(5, 1);
        QCoreApplication::processEvents();
        failures += shoot(settings, 1.0, dir, QStringLiteral("settings-file"));
        settings.setProblemsShown(true);
        QCoreApplication::processEvents();
        failures += shoot(settings, 1.0, dir, QStringLiteral("settings-problems"));
        settings.setProblemsShown(false);
        settings.showReference();
        settings.referenceView().setTextCursor(settings.referenceView().document()->find(QStringLiteral("font.size = ")));
        settings.referenceView().centerCursor();
        QCoreApplication::processEvents();
        failures += shoot(settings, 1.0, dir, QStringLiteral("settings-reference"));

        // Completing a Nerd Font name under [tabs.symbols] (not saved): the
        // last letter is a real key press, which is what opens the list.
        settings.showFile(9, 1);
        CodeEditor& editor = settings.fileEditor();
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText(QStringLiteral("\n[tabs.symbols]\njabo = \"md-rock"));
        QKeyEvent press(QEvent::KeyPress, Qt::Key_E, Qt::NoModifier, QStringLiteral("e"));
        QCoreApplication::sendEvent(&editor, &press);

        // The list opens a moment after the key; asking for it opens it now.
        static_cast<void>(editor.completionItems());
        QCoreApplication::processEvents();
        failures += shoot(settings, 1.0, dir, QStringLiteral("settings-completion"));
        settings.close();
        window.settingsBanner().setMessage(SettingsBanner::messageFor(store, true), store.rejected());
        window.settingsBanner().show();
        window.settingsBanner().reposition();
        fillViews(window, layout);
        failures += shoot(window, 1.0, dir, QStringLiteral("window-settings-banner"));
        window.settingsBanner().hide();

        if (savedHome.isNull()) {
            qunsetenv("HOME");
        } else {
            qputenv("HOME", savedHome);
        }
    }

    // The Layouts window: a layout with details selected, and with no
    // layouts yet.
    {
        const QTemporaryDir configDir;
        const QString path = configDir.filePath(QStringLiteral("config.toml"));

        const QString sample = QStringLiteral(
            "font.size = 13.0\n"
            "\n"
            "[layouts.dev]\n"
            "shape = \"editor:60 | (shell / logs / monitor)\"\n"
            "name = \"Dev\"\n"
            "color = \"teal\"\n"
            "icon = \"md-rocket\"\n"
            "background = \"aurora\"\n"
            "cwd = \"~/code/app\"\n"
            "focus = \"shell\"\n"
            "subtabs = [\"notes\", \"servers\"]\n"
            "\n"
            "[layouts.dev.panes]\n"
            "editor = { command = \"nvim .\" }\n"
            "logs = { command = \"tail -f dev.log\", cwd = \"log\" }\n"
            "monitor = { command = \"htop\", exec = true, hold = true }\n"
            "\n"
            "[layouts.servers]\n"
            "shape = \"api | web | db\"\n"
            "\n"
            "[layouts.notes]\n"
            "shape = \"_ / _:30\"\n"
        );

        if (auto written = config::writeConfigText(path, sample); !written) {
            qWarning().noquote() << "screenshots: cannot write the sample layouts:" << written.error();
            ++failures;
        }

        SettingsStore store(path);
        store.load();
        LayoutsWindow layouts(store);
        layouts.resize(kLayoutsWindowSize);
        layouts.show();
        layouts.selectPane({1, 1});
        QCoreApplication::processEvents();
        failures += shoot(layouts, 1.0, dir, QStringLiteral("layouts-window"));
        failures += shoot(layouts, 2.0, dir, QStringLiteral("layouts-window"));

        while (!layouts.layouts().empty()) {
            layouts.removeLayout();
        }

        QCoreApplication::processEvents();
        failures += shoot(layouts, 1.0, dir, QStringLiteral("layouts-window-empty"));
        layouts.revert();
        layouts.close();

        // The Buttons window, on the same file plus its own buttons: a shell
        // command selected (the README's img/buttons.png is the 2x one),
        // then a Matute command.
        const QString withButtons = QStringLiteral(
            "interface.buttons = [\n"
            "    { icon = \"cod-reply\", action = \"go-back\" },\n"
            "    { icon = \"cod-add\", action = \"new-tab\" },\n"
            "    { icon = \"fa-play\", run = \"make test\", middle = { run = \"make clean\" } },\n"
            "    { icon = \"fa-git\", run = \"git status\" },\n"
            "    { icon = \"md-view_split_vertical\", action = \"split-right\", middle = { action = \"split-left\" } },\n"
            "    { icon = \"D\", layout = \"dev\" },\n"
            "]\n\n"
        );

        if (auto saved = store.save(withButtons + sample); !saved) {
            qWarning().noquote() << "screenshots: cannot write the sample buttons:" << saved.error();
            ++failures;
        }

        ButtonsWindow buttons(store);
        buttons.show();
        buttons.setCurrentRow(2);
        QCoreApplication::processEvents();
        failures += shoot(buttons, 1.0, dir, QStringLiteral("buttons-window"));
        failures += shoot(buttons, 2.0, dir, QStringLiteral("buttons-window"));
        buttons.setCurrentRow(4);
        QCoreApplication::processEvents();
        failures += shoot(buttons, 1.0, dir, QStringLiteral("buttons-window-command"));
        failures += shoot(buttons, 2.0, dir, QStringLiteral("buttons-window-command"));

        // The same button's middle click.
        buttons.setEditingMiddle(true);
        QCoreApplication::processEvents();
        failures += shoot(buttons, 1.0, dir, QStringLiteral("buttons-window-middle"));

        // And as a combo (not saved: the window closes with its edits).
        buttons.setCommand(config::ButtonKind::Combo, QStringLiteral("new-subtab => run claude"));
        QCoreApplication::processEvents();
        failures += shoot(buttons, 1.0, dir, QStringLiteral("buttons-window-combo"));

        // With the choices for its next step (Ctrl+Space in the field).
        buttons.setCommand(config::ButtonKind::Combo, QStringLiteral("new-subtab => "));
        buttons.comboField().setFocus();
        buttons.comboField().end(false);
        QKeyEvent ask(QEvent::KeyPress, Qt::Key_Space, Qt::ControlModifier);
        QCoreApplication::sendEvent(&buttons.comboField(), &ask);
        QCoreApplication::processEvents();
        failures += shoot(buttons, 1.0, dir, QStringLiteral("buttons-window-combo-list"));
        buttons.revert();
        buttons.close();

        // The Key Bindings window, on the same file plus a rebound action
        // and shortcuts of its own: an action, then a shortcut, then a key
        // being recorded.
        const QString withKeys = QStringLiteral(
            "[keybindings]\n"
            "split-up = \"ctrl+shift+u\"\n"
            "custom = [\n"
            "    { keys = \"ctrl+alt+g\", run = \"git status\" },\n"
            "    { keys = [\"ctrl+alt+d\", \"shift shift\"], layout = \"dev\" },\n"
            "]\n\n"
        );

        if (auto saved = store.save(withKeys + sample); !saved) {
            qWarning().noquote() << "screenshots: cannot write the sample key bindings:" << saved.error();
            ++failures;
        }

        KeyBindingsWindow keys(store);
        keys.show();
        keys.selectAction(config::Action::SplitUp);
        QCoreApplication::processEvents();
        failures += shoot(keys, 1.0, dir, QStringLiteral("key-bindings-window"));
        failures += shoot(keys, 2.0, dir, QStringLiteral("key-bindings-window"));
        keys.selectShortcut(0);
        QCoreApplication::processEvents();
        failures += shoot(keys, 1.0, dir, QStringLiteral("key-bindings-window-shortcut"));
        keys.selectShortcut(1);
        QCoreApplication::processEvents();
        failures += shoot(keys, 1.0, dir, QStringLiteral("key-bindings-window-layout"));
        keys.showShortcuts(false);
        QCoreApplication::processEvents();
        failures += shoot(keys, 1.0, dir, QStringLiteral("key-bindings-window-shortcuts"));

        if (auto* card = keys.findChild<Overlay*>(); card != nullptr) {
            card->dismiss();
        }

        keys.startCapture();
        QCoreApplication::processEvents();
        failures += shoot(keys, 1.0, dir, QStringLiteral("key-bindings-window-capture"));
        keys.close();
    }

    // The connection cards (the window keeps its last terminals behind them).
    const std::array<std::pair<DaemonClient::State, QString>, 3> cards = {
        std::pair{DaemonClient::State::Disconnected, QStringLiteral("disconnected")},
        std::pair{DaemonClient::State::TakenOver, QStringLiteral("taken-over")},
        std::pair{DaemonClient::State::Incompatible, QStringLiteral("incompatible")},
    };

    const QString incompatible = QStringLiteral("The running Matute daemon (version 0.1.0, protocol 2) is not compatible with this "
                                                "Matute (version 2.8.0, protocol 5).");

    for (const auto& [state, name] : cards) {
        const QString detail = state == DaemonClient::State::Incompatible ? incompatible : QString();
        window.showOverlay(window.createConnectionCard(state, detail), false);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("card-%1").arg(name));
    }

    window.overlay()->dismiss();
    QCoreApplication::processEvents();

    // A bell on tab 3 (mid-flash), a sticky bell on tab 4, and the inline rename of tab 2.
    window.tabList().flashBell(3);
    window.tabList().markBell(4);
    window.tabList().startRename(2);
    failures += shoot(window.sidebar(), 1.0, dir, QStringLiteral("sidebar-rename-bell"));
    window.tabList().clearBells();
    window.tabList().setFocus();
    QCoreApplication::processEvents();

    // The tab context menu, fully faded in.
    auto* menu = window.tabList().findChild<PopupMenu*>();
    window.tabList().openContextMenu(2, window.tabList().mapToGlobal(QPoint(60, 60)), false);
    failures += shoot(*menu, 2.0, dir, QStringLiteral("menu-tab"));

    // Its Color submenu, open on the tab's own color (purple).
    menu->setCurrentItem(1, 8);
    failures += shoot(*menu, 2.0, dir, QStringLiteral("menu-tab-color"));
    menu->close();

    // Its Icon… dialog: on a chosen icon (searched by its name), and empty
    // (the built-in symbols).
    const std::array<std::pair<QString, QString>, 2> iconDialogs = {
        std::pair{QStringLiteral("\U000F0463"), QStringLiteral("dialog-tab-icon")},
        std::pair{QString(), QStringLiteral("dialog-tab-icon-empty")},
    };

    for (const auto& [value, name] : iconDialogs) {
        window.showOverlay(createIconPickerDialog(&window, QStringLiteral("Tab Icon"), value, [](const QString&) {}), false);
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, name);
        failures += shoot(*window.overlay(), 2.0, dir, name);
        window.overlay()->dismiss();
        QCoreApplication::processEvents();
    }

    // The pane context menu, on a split tab so Zoom Pane is shown too.
    window.openPaneContextMenu(1, window.mapToGlobal(QPoint(360, 180)), false);
    failures += shoot(window.paneMenu(), 2.0, dir, QStringLiteral("menu-pane"));
    window.paneMenu().close();

    // The divider menu (the same popup), for the first divider of the tab's root split.
    const protocol::Layout& shown = window.currentLayout();
    const auto shownTab = std::ranges::find(shown.tabs, shown.activeTab, &protocol::TabLayout::id);
    window.openDividerMenu(shownTab == shown.tabs.end() ? 0 : shownTab->root.id, 1, window.mapToGlobal(QPoint(360, 180)), false);
    failures += shoot(window.paneMenu(), 2.0, dir, QStringLiteral("menu-divider"));
    window.paneMenu().close();

    // A pane dragged by its header: the half of another pane it would take
    // and the sidebar's slot for a tab of its own (one or the other in real
    // use; both marks at once here).
    if (shownTab != shown.tabs.end() && !shownTab->root.isLeaf()) {
        const std::vector<protocol::PaneId> tabPanes = protocol::panesInOrder(shownTab->root);
        TerminalArea& area = window.terminalArea();
        const QWidget* target = area.frameFor(tabPanes.front());
        const QPoint nearRightEdge = target->mapTo(&area, QPoint(target->width() - 20, target->height() / 2));

        if (const auto zone = area.dropZoneAt(tabPanes.back(), nearRightEdge); zone) {
            area.showDropZone(zone->area);
        }

        window.tabList().setPaneDrop({.kind = TabList::PaneDrop::Kind::NewTab});
        QCoreApplication::processEvents();
        failures += shoot(window, 1.0, dir, QStringLiteral("window-pane-drag"));
        area.showDropZone({});
        window.tabList().setPaneDrop({});
    }

    // The New Tab layout picker, with two layouts.
    {
        // A copy on purpose: theme::settings() is the global this replaces below.
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)
        config::Settings withLayouts = previous;

        withLayouts.layouts = config::parseSettings(QStringLiteral("[layouts.dev]\nshape = \"editor:60 / (shell | logs | tests)\"\n"
                                                                   "[layouts.review]\nshape = \"diff | notes\"\n"))
                                  .settings.layouts;

        theme::setSettings(withLayouts);
        window.openNewTab(false);
        auto* picker = window.findChild<PopupMenu*>(QString(), Qt::FindDirectChildrenOnly);
        failures += shoot(*picker, 2.0, dir, QStringLiteral("menu-new-tab"));
        picker->close();
        theme::setSettings(previous);
    }

    // The sidebar's background switcher on "drift", and its menu. Only the
    // theme changes: the terminals (and the GL background) stay as they are.
    {
        // A copy on purpose: theme::settings() is the global this replaces below.
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)
        config::Settings drift = previous;
        drift.backgroundAnimation = QStringLiteral("drift");
        theme::setSettings(drift);
        BackgroundSwitcher& switcher = *window.sidebar().backgroundSwitcher();
        switcher.refresh();
        failures += shoot(switcher, 2.0, dir, QStringLiteral("sidebar-background-switcher"));
        switcher.tips().showFor(switcher.previousButton());
        failures += shoot(switcher.tips().label(), 2.0, dir, QStringLiteral("tooltip-above"));
        switcher.tips().label().hide();
        switcher.openMenu(false);
        failures += shoot(*switcher.menu(), 2.0, dir, QStringLiteral("menu-background"));
        switcher.menu()->close();
        theme::setSettings(previous);
        switcher.refresh();
    }

    // Cancel the rename from above (Escape), then a Shift+click range from
    // the active tab down to tab 3.
    TabList& tabs = window.tabList();

    if (auto* editor = tabs.findChild<QLineEdit*>(); editor != nullptr && editor->isVisible()) {
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(editor, &escape);
    }

    const QPointF rangeEnd = tabs.rowRect(3).center();
    QMouseEvent shiftPress(QEvent::MouseButtonPress, rangeEnd, tabs.mapToGlobal(rangeEnd), Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
    QCoreApplication::sendEvent(&tabs, &shiftPress);
    failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-selection"));
    tabs.clearSelection();

    // Filtering, then a filter nothing matches.
    window.sidebar().filterField()->setText(QStringLiteral("vim"));
    failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-filter"));
    window.sidebar().filterField()->setText(QStringLiteral("nothing like this"));
    failures += shoot(window.sidebar(), 1.0, dir, QStringLiteral("sidebar-filter-empty"));
    window.sidebar().filterField()->clear();

    // Subtabs: the first tab's show under it, one of them active; the
    // second tab's group is collapsed to its row, which carries their
    // count and the working agent of one of them.
    {
        protocol::Layout grouped = layout;
        const auto subtab = [](protocol::TabId id, const QString& name, protocol::PaneId pane, protocol::TabId parent) {
            protocol::TabLayout tab = sampleTab(id, name, protocol::LayoutNode::leaf(pane), pane);
            tab.parent = parent;
            return tab;
        };

        grouped.tabs.insert(grouped.tabs.begin() + 2, subtab(12, QStringLiteral("claude"), 10, 2));
        grouped.tabs.insert(grouped.tabs.begin() + 1, {subtab(10, QStringLiteral("make test"), 8, 1), subtab(11, QStringLiteral("journalctl -f"), 9, 1)});
        std::ranges::find(grouped.tabs, protocol::TabId{2}, &protocol::TabLayout::id)->collapsed = true;
        grouped.activeTab = 10;
        QList<QJsonObject> groupedPanes = panes;
        groupedPanes.append(sampleMeta(8, QStringLiteral("make test"), home + QStringLiteral("/code/matute/build")));
        groupedPanes.append(sampleMeta(9, QStringLiteral("journalctl"), home + QStringLiteral("/code/matute")));
        groupedPanes.append(sampleMeta(10, QStringLiteral("claude"), home + QStringLiteral("/code/matute/docs"), protocol::AgentState::Working));
        window.preview(grouped, groupedPanes);
        QCoreApplication::processEvents();
        failures += shoot(window.sidebar(), 2.0, dir, QStringLiteral("sidebar-subtabs"));
        tabs.openContextMenu(10, tabs.mapToGlobal(tabs.rowRect(10).center()), false);

        if (auto* tabMenu = tabs.findChild<PopupMenu*>(); tabMenu != nullptr) {
            failures += shoot(*tabMenu, 2.0, dir, QStringLiteral("menu-subtab"));
            tabMenu->close();
        }

        window.preview(layout, panes);
        QCoreApplication::processEvents();
    }

    // Sidebar hidden: the terminal takes the whole window.
    window.setSidebarVisible(false);
    fillViews(window, layout);
    failures += shoot(window, 1.0, dir, QStringLiteral("window-no-sidebar"));
    window.setSidebarVisible(true);

    // The animated backgrounds behind translucent terminals, a few seconds
    // in (the feedback presets need history). Last before the empty state:
    // the GL widget switches the window to GPU composition for good. The
    // offscreen platform has no usable OpenGL (GLX aborts), so these only
    // render on a real one (QT_QPA_PLATFORM=wayland).
    if (QGuiApplication::platformName() == QLatin1StringView("offscreen")) {
        qInfo().noquote() << "screenshots: skipping window-background-*: no OpenGL on the offscreen platform";
    } else {
        // A copy on purpose: theme::settings() is the global this replaces below.
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)

        for (const QLatin1StringView preset : config::kBackgroundPresets) {
            config::Settings animated = previous;
            animated.backgroundAnimation = preset;
            theme::setSettings(animated);
            window.terminalArea().applySettings();
            window.sidebar().backgroundSwitcher()->refresh();
            fillViews(window, layout);

            if (BackgroundView* background = window.terminalArea().background()) {
                background->advance(240);
            }

            failures += shoot(window, 1.0, dir, QStringLiteral("window-background-%1").arg(preset));
        }

        theme::setSettings(previous);
        window.terminalArea().applySettings();
        window.sidebar().backgroundSwitcher()->refresh();
        fillViews(window, layout);
    }

    // Every tab closed: the empty state.
    window.preview(protocol::Layout{}, {});
    QCoreApplication::processEvents();
    failures += shoot(window, 1.0, dir, QStringLiteral("window-empty"));
    return failures;
}

} // namespace

protocol::ScreenUpdate sampleScreen(QSize grid)
{
    protocol::ScreenUpdate update;
    update.pane = 1;
    update.full = true;
    update.cols = static_cast<std::uint16_t>(grid.width());
    update.rows = static_cast<std::uint16_t>(grid.height());
    update.colors = protocol::ScreenColors{rgb(theme::settings().foreground), rgb(theme::settings().background), std::nullopt};
    std::uint32_t y = 0;

    const auto prompt = [&update](std::uint32_t row, const QString& command) {
        LineBuilder line(update, row);
        line.text(QStringLiteral("dev@matute"), fg(2, flag::kBold)).text(QStringLiteral(":")).text(QStringLiteral("~/code/matute"), fg(4, flag::kBold));
        line.text(QStringLiteral("$ ")).text(command);
        const std::uint16_t end = line.column();
        line.finish();
        return end;
    };

    prompt(y++, QStringLiteral("ls --color"));

    LineBuilder(update, y++)
        .text(QStringLiteral("CMakeLists.txt  "))
        .text(QStringLiteral("docs"), fg(4, flag::kBold))
        .text(QStringLiteral("  "))
        .text(QStringLiteral("src"), fg(4, flag::kBold))
        .text(QStringLiteral("  "))
        .text(QStringLiteral("run.sh"), fg(2, flag::kBold))
        .text(QStringLiteral("  README.md  "))
        .text(QStringLiteral("matute.tar.gz"), fg(1, flag::kBold))
        .finish();

    // Box drawing and blocks: any seam between cells or rows shows up here.
    LineBuilder(update, y++).text(QStringLiteral("┌──────────┬──────────┐ ████████ ▀▀▀▀ ░▒▓█ ╭────╮ ┏━━━━┓ ╔════╗ ┄┄┄┄ ▛▀▜")).finish();
    LineBuilder(update, y++).text(QStringLiteral("│ seamless ├──────────┤ ████████ ▄▄▄▄ ░▒▓█ │ ok │ ┃ ok ┃ ║ ok ║ ┆ ╳ ╱ ▌▐▐")).finish();
    LineBuilder(update, y++).text(QStringLiteral("└──────────┴──────────┘ ████████ ▀▀▀▀ ░▒▓█ ╰────╯ ┗━━━━┛ ╚════╝ ┈┈┈┈ ▙▄▟")).finish();

    LineBuilder(update, y++)
        .text(QStringLiteral("bold"), Style{{}, {}, {}, flag::kBold})
        .gap(1)
        .text(QStringLiteral("italic"), Style{{}, {}, {}, flag::kItalic})
        .gap(1)
        .text(QStringLiteral("bold-italic"), Style{{}, {}, {}, flag::kBold | flag::kItalic})
        .gap(1)
        .text(QStringLiteral("faint"), Style{{}, {}, {}, flag::kFaint})
        .gap(1)
        .text(QStringLiteral("inverse"), Style{{}, {}, {}, flag::kInverse})
        .gap(1)
        .text(QStringLiteral("strike"), Style{{}, {}, {}, flag::kStrikethrough})
        .gap(1)
        .text(QStringLiteral("overline"), Style{{}, {}, {}, flag::kOverline})
        .finish();

    LineBuilder(update, y++)
        .text(QStringLiteral("single"), Style{{}, {}, {}, underline(protocol::Underline::Single)})
        .gap(1)
        .text(QStringLiteral("double"), Style{{}, {}, {}, underline(protocol::Underline::Double)})
        .gap(1)
        .text(QStringLiteral("curly"), Style{{}, {}, palette(1), underline(protocol::Underline::Curly)})
        .gap(1)
        .text(QStringLiteral("dotted"), Style{{}, {}, {}, underline(protocol::Underline::Dotted)})
        .gap(1)
        .text(QStringLiteral("dashed"), Style{{}, {}, {}, underline(protocol::Underline::Dashed)})
        .finish();

    // The 16 ANSI colors as text, then as backgrounds.
    LineBuilder colors(update, y++);

    for (int i = 0; i < 16; ++i) {
        colors.text(QStringLiteral("%1 ").arg(i, 2), fg(i));
    }

    colors.finish();
    LineBuilder swatches(update, y++);

    for (int i = 0; i < 16; ++i) {
        swatches.text(QStringLiteral("   "), bg(palette(i)));
    }

    swatches.finish();
    LineBuilder gradient(update, y++);

    for (int i = 0; i < 48; ++i) {
        gradient.text(QStringLiteral(" "), bg(Rgb{static_cast<std::uint8_t>(i * 5), static_cast<std::uint8_t>(60 + i * 2), static_cast<std::uint8_t>(200 - i * 3)}));
    }

    gradient.finish();

    LineBuilder(update, y++)
        .text(QStringLiteral("wide: "))
        .text(QStringLiteral("日本語のテキスト"), {}, 2)
        .text(QStringLiteral(" emoji: "))
        .text(QStringLiteral("🎉🚀"), {}, 2)
        .text(QStringLiteral(" ✓ ★ → λ é"))
        // Nerd Font icons (Private Use Area: git, folder, branch, powerline
        // arrow), drawn from the bundled Symbols Nerd Font Mono.
        .text(QStringLiteral(" \ue702 \uf07b \ue0a0 \ue0b0"))
        // Braille and sextants are drawn as shapes: even dots, no seams.
        .text(QStringLiteral(" ⣀⡠⠔⠊⠉⣿⣿ 🬞🬹🬱🬗🬻"))
        .finish();

    const std::uint16_t cursorX = prompt(y, QStringLiteral("cat README.md"));
    update.cursor = protocol::Cursor{cursorX, static_cast<std::uint16_t>(y), true, true, protocol::CursorStyle::Block, false, false};

    // Lines past the bottom of a small grid are dropped.
    std::erase_if(update.lines, [&update](const protocol::Line& line) {
        return line.y >= update.rows;
    });

    update.cursor.y = std::min<std::uint16_t>(update.cursor.y, static_cast<std::uint16_t>(update.rows - 1));
    update.cursor.x = std::min<std::uint16_t>(update.cursor.x, static_cast<std::uint16_t>(update.cols - 1));
    return update;
}

int renderScreenshots(const QString& dir)
{
    if (!QDir().mkpath(dir)) {
        QTextStream(stderr) << "cannot create " << dir << '\n';
        return 1;
    }

    // Common scales, including fractional ones where seams would appear.
    constexpr std::array<qreal, 4> kScales = {1.0, 1.25, 1.5, 2.0};
    TerminalRenderer renderer(theme::terminalFont());
    int failures = 0;

    for (const qreal scale : kScales) {
        renderer.setDevicePixelRatio(scale);
        ScreenModel model;
        model.apply(sampleScreen(renderer.metrics().gridSize(kScreenshotSize)));
        const QString name = QStringLiteral("%1/terminal-%2x.png").arg(dir, QString::number(scale));
        failures += saveImage(renderer.renderScreen(model, kScreenshotSize, true), name);

        if (scale == 1.0) {
            failures += saveImage(renderer.renderScreen(model, kScreenshotSize, false), dir + QStringLiteral("/terminal-unfocused-1x.png"));

            // A selection over the listing and the box below it.
            model.startSelection(protocol::ScreenPoint{16, 1}, SelectionMode::Character, false);
            model.extendSelection(protocol::ScreenPoint{10, 3});
            failures += saveImage(renderer.renderScreen(model, kScreenshotSize, true), dir + QStringLiteral("/terminal-selection-1x.png"));
        }
    }

    // Every color theme, with a selection, at 1x.
    {
        // A copy on purpose: theme::settings() is the global this replaces below.
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)

        for (const config::ColorTheme& colorTheme : config::colorThemes()) {
            config::Settings themed = previous;
            config::applyColorTheme(colorTheme, themed);
            theme::setSettings(themed);
            renderer.setDevicePixelRatio(1.0);
            ScreenModel model;
            model.apply(sampleScreen(renderer.metrics().gridSize(kScreenshotSize)));
            model.startSelection(protocol::ScreenPoint{16, 1}, SelectionMode::Character, false);
            model.extendSelection(protocol::ScreenPoint{10, 3});
            const QString name = QStringLiteral("%1/terminal-theme-%2-1x.png").arg(dir, QString(colorTheme.name));
            failures += saveImage(renderer.renderScreen(model, kScreenshotSize, true), name);
        }

        theme::setSettings(previous);
    }

    failures += renderWindowScreenshots(dir, false);

    // Once more in the light interface, with a light terminal theme to match.
    {
        // A copy on purpose: theme::settings() is the global this replaces below.
        const config::Settings previous = theme::settings(); // NOLINT(performance-unnecessary-copy-initialization)
        config::Settings lightSettings = previous;

        if (const config::ColorTheme* paper = config::findColorTheme(QStringLiteral("github-light"))) {
            config::applyColorTheme(*paper, lightSettings);
        }

        theme::setSettings(lightSettings);
        theme::setInterfaceTheme(theme::InterfaceTheme::Light);
        qApp->setStyleSheet(theme::applicationStyleSheet());
        failures += renderWindowScreenshots(dir, true);
        theme::setInterfaceTheme(theme::InterfaceTheme::Dark);
        qApp->setStyleSheet(theme::applicationStyleSheet());
        theme::setSettings(previous);
    }
    ControlsSheet sheet;

    for (const qreal scale : {1.0, 2.0}) {
        failures += shoot(sheet, scale, dir, QStringLiteral("controls"));
    }

    return failures == 0 ? 0 : 1;
}

} // namespace matute::client
