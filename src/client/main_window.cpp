// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/main_window.h"

#include "version.h"
#include "client/about.h"
#include "client/action_buttons.h"
#include "client/background_switcher.h"
#include "client/background_view.h"
#include "client/buttons_window.h"
#include "client/key_bindings_window.h"
#include "client/combo_runner.h"
#include "client/command_palette.h"
#include "client/icon_picker.h"
#include "client/layouts_window.h"
#include "client/modifier_taps.h"
#include "client/notifier.h"
#include "client/overlay.h"
#include "client/popup_menu.h"
#include "client/settings_store.h"
#include "client/settings_window.h"
#include "client/shortcuts.h"
#include "client/sidebar.h"
#include "client/splitter.h"
#include "client/tab_badge.h"
#include "client/tab_peek.h"
#include "client/terminal_area.h"
#include "client/terminal_view.h"
#include "client/theme.h"
#include "client/title_bar.h"
#include "client/web_access.h"
#include "client/window_frame.h"
#include "common/logging.h"
#include "common/web_token.h"
#include "config/color_themes.h"
#include "config/tab_symbols.h"
#include "ctl/layout_template.h"
#include "ctl/web_address.h"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLayout>
#include <QLineEdit>
#include <QMimeData>
#include <QStringList>
#include <QTimer>
#include <QKeyEvent>
#include <QSettings>

#include <algorithm>
#include <array>
#include <expected>
#include <memory>
#include <set>
#include <utility>

namespace matute::client {

namespace method = protocol::method;

namespace {

constexpr QSize kDefaultSize(1100, 700);

// False in a build without matute-web: Web Access is then left out of the
// menu and the command palette.
constexpr bool kHaveWebClient = MATUTE_BUILD_WEB != 0;

const QString kSizeKey = QStringLiteral("window/size");
const QString kMaximizedKey = QStringLiteral("window/maximized");
const QString kSidebarWidthKey = QStringLiteral("sidebar/width");
const QString kSidebarVisibleKey = QStringLiteral("sidebar/visible");

// The New Tab picker's choices by last use, most recent first: layout ids,
// and kSinglePaneChoice for a plain tab.
const QString kRecentLayoutsKey = QStringLiteral("layouts/recent");
const QString kSinglePaneChoice = QStringLiteral(":single");

// Longest shape shown next to a layout in the picker.
constexpr qsizetype kPickerShapeLength = 32;

// Moves a choice to the front of the remembered order.
void rememberLayoutChoice(const QString& choice)
{
    QSettings settings;
    QStringList recent = settings.value(kRecentLayoutsKey).toStringList();
    recent.removeAll(choice);
    recent.prepend(choice);
    settings.setValue(kRecentLayoutsKey, recent);
}

// The command palette's rows by last use, most recent first (their labels).
const QString kRecentCommandsKey = QStringLiteral("palette/recent");
constexpr qsizetype kMaxRecentCommands = 8;

// Moves a palette row to the front of the remembered ones.
void rememberCommand(const QString& label)
{
    QSettings settings;
    QStringList recent = settings.value(kRecentCommandsKey).toStringList();
    recent.removeAll(label);
    recent.prepend(label);

    while (recent.size() > kMaxRecentCommands) {
        recent.removeLast();
    }

    settings.setValue(kRecentCommandsKey, recent);
}

protocol::PaneId paneOf(const QJsonObject& meta)
{
    return static_cast<protocol::PaneId>(meta.value(QLatin1String("pane")).toInteger());
}

// Shows a tool window (Settings, Layouts, Buttons) in front of the others.
void bringToFront(QWidget* window)
{
    window->show();
    window->raise();
    window->activateWindow();
}

QJsonObject paneParams(protocol::PaneId pane)
{
    return {{QStringLiteral("pane"), static_cast<qint64>(pane)}};
}

// The params of a request about one tab, with any other fields it takes.
QJsonObject tabParams(protocol::TabId tab, QJsonObject extra = {})
{
    extra.insert(QStringLiteral("tab"), static_cast<qint64>(tab));
    return extra;
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QWidget(parent)
    , m_daemon(new DaemonClient(this))
    , m_titleBar(new TitleBar(this))
    , m_splitter(new Splitter(Qt::Horizontal, this))
    , m_sidebar(new Sidebar(m_splitter))
    , m_tabs(new TabList(m_sidebar))
    , m_area(new TerminalArea(*m_daemon, m_splitter))
    , m_frame(new WindowFrame(this))
    , m_taps(new ModifierTaps(this))
    , m_menu(new PopupMenu(this))
    , m_paneMenu(new PopupMenu(this))
    , m_settings(new SettingsStore(config::configFilePath(), this))
    , m_settingsBanner(new SettingsBanner(m_area))
    , m_visitTimer(new QTimer(this))
    , m_combos(new ComboRunner(m_daemon, [this](const config::ComboStep& step) { runComboStep(step); }, this))
{
    m_visitTimer->setSingleShot(true);
    m_visitTimer->setInterval(kTabVisitDelay);

    // The active tab stayed for the delay: it is now the most recent one.
    connect(m_visitTimer, &QTimer::timeout, this, [this] {
        const auto found = std::ranges::find(m_recentTabs, m_layout.activeTab);

        if (found != m_recentTabs.end()) {
            std::rotate(m_recentTabs.begin(), found, found + 1);
        }
    });

    setWindowFlag(Qt::FramelessWindowHint);
    setWindowTitle(QStringLiteral("Matute"));
    setFocusPolicy(Qt::StrongFocus);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_titleBar);
    layout->addWidget(m_splitter, 1);
    m_sidebar->setTabList(m_tabs);
    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(m_area);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);

    // The settings banner follows the terminal area's top-right corner.
    m_area->installEventFilter(this);

    connect(m_taps, &ModifierTaps::doubleTapped, this, [this](Qt::Key key) {
        if (const auto action = actionForDoubleTap(key)) {
            runActionInFocus(*action);
        } else if (const auto shortcut = customShortcutForDoubleTap(key)) {
            runCustomShortcut(*shortcut);
        }
    });

    connect(m_settings, &SettingsStore::settingsChanged, this, &MainWindow::applyUserSettings);
    connect(m_settings, &SettingsStore::fileReloaded, this, &MainWindow::updateSettingsBanner);

    connect(m_settingsBanner, &SettingsBanner::openRequested, this, [this] {
        // At the first problem, so the reason is on screen.
        const auto& diagnostics = m_settings->lastResult().diagnostics;
        const auto first = std::ranges::find_if(diagnostics, [](const config::Diagnostic& diagnostic) {
            return diagnostic.severity != config::Severity::Hint;
        });

        if (first != diagnostics.end()) {
            openSettings(first->line, first->column);
        } else {
            openSettings();
        }
    });

    // The grips go over everything else.
    m_frame->raiseGrips();
    restoreSettings();
    m_area->setStatusText(statusText());

    connect(m_splitter, &Splitter::dragFinished, this, [this] {
        m_sidebarWidth = m_sidebar->width();
    });

    // Double-clicking the sidebar divider restores the default width.
    connect(m_splitter, &Splitter::handleDoubleClicked, this, [this] {
        m_sidebarWidth = theme::kSidebarWidth;
        m_splitter->setSizes({m_sidebarWidth, std::max(0, m_splitter->width() - m_sidebarWidth)});
    });

    connect(m_tabs, &TabList::newTabRequested, this, [this] {
        runAction(Action::NewTab);
    });

    // The same buttons twice: the title bar's and, for when it is off, the
    // sidebar's.
    for (const ActionButtons* actions : {&m_titleBar->actions(), &m_sidebar->actions()}) {
        connect(actions, &ActionButtons::clicked, this, [this](int index) {
            runCustomButton(index);
        });

        connect(actions, &ActionButtons::middleClicked, this, [this](int index) {
            runCustomButton(index, true);
        });
    }

    connect(m_sidebar->backgroundSwitcher(), &BackgroundSwitcher::animationRequested, this, &MainWindow::setBackgroundAnimation);
    connect(m_area, &TerminalArea::backgroundPresetChanged, m_sidebar->backgroundSwitcher(), &BackgroundSwitcher::setShownPreset);

    for (AppHeader* header : {m_sidebar->header(), m_titleBar->menuButton()}) {
        connect(header, &AppHeader::menuRequested, this, [this] {
            openMainMenu();
        });
    }

    connect(m_menu, &PopupMenu::closed, this, [this] {
        m_sidebar->header()->setMenuOpen(false);
        m_titleBar->menuButton()->setMenuOpen(false);

        // The color theme menu went away without a choice: its preview too.
        // A chosen theme is settled by setColorTheme, with no flash of the
        // old colors in between.
        if (std::exchange(m_colorThemeMenu, false) && !m_menu->itemChosen()) {
            previewColorTheme({});
        }
    });

    // The color theme menu previews the theme under the highlight (its
    // items' highlight callbacks); on a category, or with the pointer off
    // the menu, the saved colors show again.
    connect(m_menu, &PopupMenu::highlightCleared, this, [this] {
        if (m_colorThemeMenu) {
            previewColorTheme({});
        }
    });

    updateTitleBar();

    // The second click of a double-click on the header (the first opened
    // the menu) maximizes, as a double-click on the header always does.
    connect(m_menu, &PopupMenu::doubleClickedThrough, this, [this] {
        setWindowState(windowState() ^ Qt::WindowMaximized);
    });

    connect(m_tabs, &TabList::activateRequested, this, &MainWindow::activateTab);

    // The Go Back button is dimmed while it has nowhere to go: a single tab,
    // or a filter showing no other tab. Every layout and filter change ends
    // up here.
    connect(m_tabs, &TabList::visibleTabsChanged, this, &MainWindow::updateGoBackButtons);

    // The x button and the tab menu always ask about running programs;
    // about idle tabs only while tabs.confirm-close is on.
    connect(m_tabs, &TabList::closeRequested, this, [this](protocol::TabId tab) {
        closeTab(tab, theme::settings().confirmTabClose);
    });

    connect(m_tabs, &TabList::quickCloseRequested, this, [this](protocol::TabId tab) {
        closeTab(tab, false);
    });

    connect(m_tabs, &TabList::closeSelectedRequested, this, [this](const std::vector<protocol::TabId>& tabs) {
        closeTabs(tabs, theme::settings().confirmTabClose);
    });

    connect(m_tabs, &TabList::renameRequested, this, [this](protocol::TabId tab, const QString& name) {
        m_daemon->request(method::kTabRename, tabParams(tab, {{QStringLiteral("name"), name}}));
    });

    connect(m_tabs, &TabList::colorRequested, this, [this](protocol::TabId tab, const QString& color) {
        m_daemon->request(method::kTabSetColor, tabParams(tab, {{QStringLiteral("color"), color}}));
    });

    connect(m_tabs, &TabList::backgroundRequested, this, [this](protocol::TabId tab, const QString& background) {
        // An older daemon doesn't know the method: the tab keeps the default.
        m_daemon->request(method::kTabSetBackground, tabParams(tab, {{QStringLiteral("background"), background}}), [](const DaemonClient::Reply& reply) {
            if (!reply) {
                qCWarning(lcUi) << "tab.set_background failed:" << reply.error().message;
            }
        });
    });

    connect(m_tabs, &TabList::iconRequested, this, [this](const std::vector<protocol::TabId>& tabs, const QString& current) {
        const QString title = tabs.size() == 1 ? QStringLiteral("Tab Icon") : QStringLiteral("Icon of %1 Tabs").arg(tabs.size());

        showOverlay(createIconPickerDialog(this, title, current, [this, tabs](const QString& value) {
            // The daemon keeps the icon text itself (one character), not
            // the name; empty is automatic.
            const QString icon = value.isEmpty() ? QString() : config::parseTabSymbol(value).value_or(QString());

            if (!value.isEmpty() && !protocol::isTabIcon(icon)) {
                return;
            }

            for (const protocol::TabId tab : tabs) {
                m_daemon->request(method::kTabSetIcon, tabParams(tab, {{QStringLiteral("icon"), icon}}));
            }
        }));
    });

    connect(m_tabs, &TabList::renameFinished, this, [this] {
        if (m_hideSidebarAfterRename) {
            m_hideSidebarAfterRename = false;
            setSidebarVisible(false);
        }
    });

    connect(m_tabs, &TabList::moveRequested, this, [this](protocol::TabId tab, int index) {
        m_daemon->request(method::kTabMove, tabParams(tab, {{QStringLiteral("index"), index}}));
    });

    connect(m_tabs, &TabList::subtabRequested, this, &MainWindow::newSubtab);

    connect(m_tabs, &TabList::collapseRequested, this, [this](protocol::TabId tab, bool collapsed) {
        m_daemon->request(method::kTabSetCollapsed, tabParams(tab, {{QStringLiteral("collapsed"), collapsed}}));
    });

    connect(m_tabs, &TabList::promoteRequested, this, [this](protocol::TabId tab) {
        m_daemon->request(method::kTabPromote, tabParams(tab));
    });

    connect(m_tabs, &TabList::parentRequested, this, [this](protocol::TabId tab, protocol::TabId under) {
        m_daemon->request(method::kTabSetParent, tabParams(tab, {{QStringLiteral("parent"), static_cast<qint64>(under)}}));
    });

    connect(m_tabs, &TabList::splitRequested, this, [this](protocol::TabId tab, bool right) {
        if (const protocol::TabLayout* found = findTab(tab)) {
            splitPane(found->focusedPane, right);
        }
    });

    connect(m_area, &TerminalArea::actionRequested, this, &MainWindow::runAction);
    connect(m_area, &TerminalArea::customShortcutRequested, this, &MainWindow::runCustomShortcut);
    connect(m_area, &TerminalArea::closeRequested, this, &MainWindow::closePane);
    connect(m_area, &TerminalArea::zoomChanged, this, &MainWindow::updateTitle);

    connect(m_area, &TerminalArea::urlActivated, this, [](const QUrl& url) {
        QDesktopServices::openUrl(url);
    });

    connect(m_area, &TerminalArea::contextMenuRequested, this, [this](protocol::PaneId pane, QPoint globalPosition) {
        openPaneContextMenu(pane, globalPosition);
    });

    connect(m_area, &TerminalArea::dividerMenuRequested, this, [this](protocol::NodeId node, int index, QPoint globalPosition) {
        openDividerMenu(node, index, globalPosition);
    });

    connect(m_area, &TerminalArea::focusRequested, this, [this](protocol::PaneId pane) {
        m_daemon->request(method::kPaneFocus, paneParams(pane));
    });

    // A pane header dragged: show where the pane would land, move it on the drop.
    connect(m_area, &TerminalArea::paneDragged, this, &MainWindow::markPaneDrop);
    connect(m_area, &TerminalArea::paneDragCancelled, this, &MainWindow::clearPaneDrop);

    connect(m_area, &TerminalArea::paneDropped, this, [this](protocol::PaneId pane, QPoint globalPosition) {
        const QJsonObject move = markPaneDrop(pane, globalPosition);
        clearPaneDrop();

        if (!move.isEmpty()) {
            m_daemon->request(method::kPaneMove, move);
        }
    });

    connect(m_area, &TerminalArea::ratiosChanged, this, [this](protocol::NodeId node, const std::vector<double>& ratios) {
        QJsonArray values;

        for (const double ratio : ratios) {
            values.append(ratio);
        }

        m_daemon->request(method::kSplitSetRatios, {{QStringLiteral("node"), static_cast<qint64>(node)}, {QStringLiteral("ratios"), values}});
    });
    connect(m_daemon, &DaemonClient::stateChanged, this, &MainWindow::onStateChanged);

    connect(m_daemon, &DaemonClient::attached, this, [this](const protocol::Layout& attachedLayout, const QList<QJsonObject>& panes) {
        // Another daemon than the one the shown layout came from (restarted,
        // or a new one after a crash): its ids start over and name other
        // tabs, panes and splits. Nothing of the old one may be reused for
        // them (a view and its cached scrollback, a zoom, a split's ratios),
        // so the old layout goes first. A takeover taken back keeps it all.
        const pid_t daemonPid = m_daemon->daemonPid();

        if (!m_layout.tabs.empty() && (daemonPid == 0 || daemonPid != m_layoutDaemon)) {
            applyLayout({});
        }

        m_layoutDaemon = daemonPid;
        m_panes.clear();
        m_tabs->clearBells();

        for (const QJsonObject& meta : panes) {
            storePaneMeta(meta);
        }

        applyLayout(attachedLayout);

        // The daemon may have kept other sizes while we were away.
        m_area->resendSizes();
    });

    connect(m_daemon, &DaemonClient::layoutChanged, this, &MainWindow::applyLayout);
    connect(m_daemon, &DaemonClient::screenUpdate, m_area, &TerminalArea::applyUpdate);

    // After the area's connection: the peek reads the views' screens.
    m_peek = new TabPeek(*m_daemon, *m_area, *m_tabs, m_layout, m_panes, this);
    connect(m_tabs, &TabList::hoverChanged, m_peek, &TabPeek::hoverChanged);

    connect(m_peek, &TabPeek::paneRequested, this, [this](protocol::PaneId pane) {
        m_daemon->request(method::kPaneFocus, paneParams(pane));
    });

    // A new attach starts with nothing watched.
    connect(m_daemon, &DaemonClient::stateChanged, m_peek, &TabPeek::dismiss);

    connect(m_daemon, &DaemonClient::paneMeta, this, [this](const QJsonObject& meta) {
        storePaneMeta(meta, true);
        updateTitle();
    });

    connect(m_daemon, &DaemonClient::paneNotification, this, &MainWindow::notifyFromPane);
    setNotifier(new DbusNotifier(this));

    // A bell flashes the tab row and (with tabs.bell = "sticky") leaves a
    // sticky indicator on inactive tabs until opened; "off" ignores bells.
    connect(m_daemon, &DaemonClient::paneBell, this, [this](protocol::PaneId pane) {
        const QString& mode = theme::settings().tabBell;

        if (mode == QLatin1String("off")) {
            return;
        }

        if (const protocol::TabId tab = tabOf(pane)) {
            m_tabs->flashBell(tab);

            if (mode == QLatin1String("sticky") && tab != m_layout.activeTab) {
                m_tabs->markBell(tab);
            }
        }
    });

    // OSC 52: a program in a pane set the clipboard (reads are always denied).
    connect(m_daemon, &DaemonClient::paneClipboard, this, [](protocol::PaneId /*pane*/, bool primary, const QString& text) {
        QClipboard* clipboard = QGuiApplication::clipboard();

        if (!primary || clipboard->supportsSelection()) {
            clipboard->setText(text, primary ? QClipboard::Selection : QClipboard::Clipboard);
        }
    });
}

MainWindow::~MainWindow()
{
    // The active tab's background is this window's business: a later
    // window starts from the setting until it has a layout.
    theme::setTabBackground({});
}

void MainWindow::start()
{
    // Settings first, so the attach carries them.
    m_settings->load();
    m_daemon->start();
}

void MainWindow::applyUserSettings(const config::Settings& settings)
{
    m_settingsApplied = true;
    const protocol::TerminalTheme previous = theme::terminalTheme();
    theme::setSettings(settings);

    // [tabs.backgrounds] may have changed: before the area applies the
    // background in effect.
    storeTabBackground();
    setKeyBindings(settings);
    m_sidebar->refreshShortcuts();
    m_titleBar->refreshShortcuts();
    updateCustomButtons();
    m_area->applySettings();
    m_tabs->settingsChanged();

    if (m_peek != nullptr) {
        m_peek->dismiss();
    }
    m_sidebar->backgroundSwitcher()->refresh();

    if (settings.tabBell != QLatin1String("sticky")) {
        m_tabs->clearBells();
    }

    // interface.shorten-home changes the directories shown everywhere.
    paneInfoChanged();
    updateTitle();

    updateTitleBar();
    configureSession(previous);
}

void MainWindow::configureSession(const protocol::TerminalTheme& previous)
{
    if (m_daemon->state() != DaemonClient::State::Attached) {
        return;
    }

    // An older daemon doesn't know session.configure; its panes keep the
    // colors, shell and scrollback from the attach.
    m_daemon->request(method::kSessionConfigure, theme::sessionSettings(), [](const DaemonClient::Reply& reply) {
        if (!reply) {
            qCWarning(lcUi) << "session.configure failed:" << reply.error().message;
        }
    });

    // After the request, so the rows are read with the new colors.
    if (previous != theme::terminalTheme()) {
        m_area->refetchHistory();
    }
}

void MainWindow::setBackgroundAnimation(const QString& animation)
{
    if (animation == theme::settings().backgroundAnimation) {
        return;
    }

    config::Settings settings = m_settings->settings();
    settings.backgroundAnimation = animation;
    writeSetting(u"background", u"animation", settings, u"background switcher");
}

namespace {

// The background the active tab shows instead of the setting: its own,
// else as a subtab its parent's (own or from [tabs.backgrounds]), else its
// own from [tabs.backgrounds] (tabBackground), like a tab's color. Empty
// for none, and for a name this version doesn't have.
QString activeTabBackground(const protocol::Layout& layout, const std::map<protocol::PaneId, PaneInfo>& panes)
{
    const auto byId = [&layout](protocol::TabId id) {
        const auto found = std::ranges::find(layout.tabs, id, &protocol::TabLayout::id);
        return found != layout.tabs.end() ? &*found : nullptr;
    };

    const protocol::TabLayout* tab = byId(layout.activeTab);

    if (tab != nullptr && !config::isBackgroundAnimation(tab->background) && tab->parent != 0) {
        if (const protocol::TabLayout* parent = byId(tab->parent)) {
            tab = parent;
        }
    }

    if (tab == nullptr) {
        return {};
    }

    const auto pane = panes.find(tab->focusedPane);
    return tabBackground(*tab, pane != panes.end() ? pane->second.cwd : QString(), theme::settings().tabBackgrounds);
}

} // namespace

void MainWindow::nextBackground()
{
    BackgroundView* background = m_area->background();

    // "random" stays random: only its pick changes (nothing is written).
    if (background != nullptr && theme::backgroundAnimation() == QLatin1StringView("random")) {
        background->rotate();
        return;
    }

    m_sidebar->backgroundSwitcher()->step(1);
}

void MainWindow::openColorThemeMenu(bool animate)
{
    const QString current = m_settings->settings().colorTheme;
    std::vector<MenuItem> items;
    int currentIndex = 0;
    int currentSubIndex = -1;

    for (const config::ColorTheme& colorTheme : config::colorThemes()) {
        const QString name = colorTheme.name;

        MenuItem item{
            .label = colorTheme.title,
            .shortcut = name == current ? QStringLiteral("✓") : QString(),
            .run =
                [this, name] {
                    setColorTheme(name);
                },
            .highlight =
                [this, name] {
                    previewColorTheme(name);
                },
        };

        // The default theme sits at the top; the others in a submenu per
        // group (a group's themes are consecutive).
        if (colorTheme.group.isEmpty()) {
            if (name == current) {
                currentIndex = static_cast<int>(items.size());
            }

            items.push_back(std::move(item));
            items.push_back(MenuItem::line());
            continue;
        }

        if (items.empty() || items.back().label != colorTheme.group) {
            items.push_back(MenuItem{.label = colorTheme.group});
        }

        if (name == current) {
            currentIndex = static_cast<int>(items.size()) - 1;
            currentSubIndex = static_cast<int>(items.back().submenu.size());
        }

        items.back().submenu.push_back(std::move(item));
    }

    // Colors the user's file sets itself win over any theme: say so, or
    // picking a theme looks like it only half works.
    const std::vector<const config::SettingSpec*>& present = m_settings->lastResult().present;

    const bool overridden = std::ranges::any_of(present, [](const config::SettingSpec* spec) {
        return spec->table == QLatin1String("colors") && spec->key != QLatin1String("theme");
    });

    if (overridden) {
        items.push_back(MenuItem::line());
        items.push_back(MenuItem{.label = QStringLiteral("Your colors.* settings override the theme's"), .enabled = false});
    }

    m_menu->setItems(std::move(items));
    popupAtMenuButton(animate);

    // No header double-click here: this menu doesn't open from a click on it.
    m_menu->setDoubleClickZone({});

    // Opens on the saved theme, inside its group.
    m_colorThemeMenu = true;
    m_menu->setCurrentItem(currentIndex, currentSubIndex);
}

void MainWindow::setColorTheme(const QString& name)
{
    config::Settings settings = m_settings->settings();
    settings.colorTheme = name;
    const bool saved = name != m_settings->settings().colorTheme && writeSetting(u"colors", u"theme", settings, u"color theme");

    // Saving applied the theme; otherwise a preview of it must go.
    if (!saved) {
        previewColorTheme({});
    }
}

void MainWindow::previewColorTheme(const QString& name)
{
    config::Settings settings = m_settings->settings();

    if (const config::ColorTheme* colorTheme = config::findColorTheme(name)) {
        // The [colors] keys the file sets stay, as they will once it is saved.
        std::vector<QLatin1StringView> keep;

        for (const config::SettingSpec* spec : m_settings->lastResult().present) {
            if (spec->table == QLatin1String("colors")) {
                keep.push_back(spec->key);
            }
        }

        settings.colorTheme = name;
        config::applyColorTheme(*colorTheme, settings, keep);
    }

    if (settings == theme::settings()) {
        return;
    }

    const protocol::TerminalTheme previous = theme::terminalTheme();
    theme::setSettings(settings);
    m_area->applySettings();
    configureSession(previous);
}

bool MainWindow::writeSetting(QStringView table, QStringView key, const config::Settings& settings, QStringView what)
{
    const config::SettingSpec* spec = config::findSetting(table, key);

    if (spec == nullptr) {
        return false;
    }

    const QString base = m_settings->text().isEmpty() ? config::newFileTemplate() : m_settings->text();
    const auto text = config::setSetting(base, *spec, settings);

    if (!text) {
        qCWarning(lcUi).noquote().nospace() << what << ": " << text.error();
        return false;
    }

    if (auto saved = m_settings->save(*text); !saved) {
        qCWarning(lcUi).noquote().nospace() << what << ": can't save the settings: " << saved.error();
        return false;
    }

    return true;
}

void MainWindow::updateSettingsBanner()
{
    const QString message = SettingsBanner::messageFor(*m_settings, m_settingsApplied);
    const bool error = m_settings->rejected();
    const SettingsWindow* settingsWindow = m_settingsWindow.data();

    // The settings window shows the same problems in place.
    if (message.isEmpty() || (settingsWindow != nullptr && settingsWindow->isVisible())) {
        m_settingsBanner->hide();
        return;
    }

    m_settingsBanner->setMessage(message, error);
    m_settingsBanner->show();
    m_settingsBanner->reposition();
}

void MainWindow::openSettings(int line, int column)
{
    if (m_settingsWindow == nullptr) {
        m_settingsWindow = new SettingsWindow(*m_settings, this);
        m_settingsWindow->setAttribute(Qt::WA_DeleteOnClose);
    }

    m_settingsBanner->hide();
    bringToFront(m_settingsWindow);
    m_settingsWindow->showFile(line, column);
}

SettingsWindow* MainWindow::settingsWindow() const
{
    return m_settingsWindow;
}

void MainWindow::saveTabAsLayout()
{
    const protocol::TabLayout* tab = findTab(m_layout.activeTab);

    if (tab == nullptr) {
        return;
    }

    std::map<protocol::PaneId, ctl::TabPane> panes;

    for (const protocol::PaneId pane : protocol::panesInOrder(tab->root)) {
        const auto info = m_panes.find(pane);

        // A pane on another host has no directory a new pane could start in.
        if (info != m_panes.end()) {
            panes.emplace(pane, ctl::TabPane{.name = info->second.program, .cwd = info->second.remoteHost.isEmpty() ? info->second.cwd : QString()});
        }
    }

    auto layout = ctl::layoutFromTab(*tab, panes);

    if (!layout) {
        auto* card = new Overlay(this);
        card->setTitle(QStringLiteral("This tab can\u2019t be a layout"));
        card->setMessage(layout.error());
        card->setButtons({Overlay::Button{.label = QStringLiteral("OK"), .kind = TextButton::Kind::Primary, .cancel = true, .accept = true}});
        showOverlay(card);
        return;
    }

    // The layout's name in the picker, from the tab's: "My Tab" -> "my-tab".
    for (const QChar c : tab->name.toLower()) {
        if (c.isLetterOrNumber()) {
            layout->id.append(c);
        } else if (!layout->id.isEmpty() && !layout->id.endsWith(QLatin1Char('-'))) {
            layout->id.append(QLatin1Char('-'));
        }
    }

    while (layout->id.endsWith(QLatin1Char('-'))) {
        layout->id.chop(1);
    }

    // A file whose layouts can't be edited says why in the window itself.
    openLayouts();
    m_layoutsWindow->addDraftLayout(std::move(*layout));
}

void MainWindow::openLayouts()
{
    if (m_layoutsWindow == nullptr) {
        m_layoutsWindow = new LayoutsWindow(*m_settings, this);
        m_layoutsWindow->setAttribute(Qt::WA_DeleteOnClose);

        connect(m_layoutsWindow, &LayoutsWindow::settingsRequested, this, [this] {
            openSettings();
        });
    }

    bringToFront(m_layoutsWindow);
}

LayoutsWindow* MainWindow::layoutsWindow() const
{
    return m_layoutsWindow;
}

void MainWindow::openButtons()
{
    if (m_buttonsWindow == nullptr) {
        m_buttonsWindow = new ButtonsWindow(*m_settings, this);
        m_buttonsWindow->setAttribute(Qt::WA_DeleteOnClose);
    }

    bringToFront(m_buttonsWindow);
}

ButtonsWindow* MainWindow::buttonsWindow() const
{
    return m_buttonsWindow;
}

void MainWindow::openKeyBindings()
{
    if (m_keyBindingsWindow == nullptr) {
        m_keyBindingsWindow = new KeyBindingsWindow(*m_settings, this);
        m_keyBindingsWindow->setAttribute(Qt::WA_DeleteOnClose);
    }

    bringToFront(m_keyBindingsWindow);
}

KeyBindingsWindow* MainWindow::keyBindingsWindow() const
{
    return m_keyBindingsWindow;
}

void MainWindow::updateCustomButtons()
{
    m_titleBar->actions().setButtons(theme::settings().buttons);
    m_sidebar->actions().setButtons(theme::settings().buttons);
}

void MainWindow::runActionInFocus(Action action)
{
    // Copy, Paste, Scroll…, the command actions and Find are the focused pane's own.
    TerminalView* view = m_area->viewFor(m_area->focusedPane());

    if (view != nullptr) {
        view->runAction(action);
    } else {
        runAction(action);
    }
}

void MainWindow::runCustomButton(int index, bool middle)
{
    const std::vector<config::ButtonDefinition>& buttons = theme::settings().buttons;

    if (index < 0 || std::cmp_greater_equal(index, buttons.size())) {
        return;
    }

    // A copy: running it may change the settings (and so the buttons).
    const config::ButtonDefinition definition = buttons.at(static_cast<std::size_t>(index));

    // A middle click runs the button's middle command, if it has one.
    if (const std::optional<config::ButtonCommand> chosen = middle ? definition.middle : definition.click()) {
        runButtonCommand(*chosen);
    }
}

void MainWindow::runCustomShortcut(int index)
{
    const std::vector<config::CustomShortcut>& shortcuts = theme::settings().customShortcuts;

    if (index < 0 || std::cmp_greater_equal(index, shortcuts.size())) {
        return;
    }

    // A copy, as for a button.
    const config::ButtonCommand command = shortcuts.at(static_cast<std::size_t>(index)).command;
    runButtonCommand(command);
}

void MainWindow::runButtonCommand(const config::ButtonCommand& button)
{
    const bool attached = m_preview || m_daemon->state() == DaemonClient::State::Attached;

    switch (button.kind) {
    case config::ButtonDefinition::Kind::Action:
        if (const config::ActionSpec* spec = config::findAction(button.command)) {
            // Like the palette: nothing that needs a session while there is none.
            const bool standalone = spec->action == Action::Settings || spec->action == Action::Shortcuts || spec->action == Action::Layouts || spec->action == Action::CommandPalette;

            if (!attached && !standalone) {
                break;
            }

            // The New Tab button offers the layouts when there are any.
            if (spec->action == Action::NewTab) {
                openNewTab();
            } else {
                runActionInFocus(spec->action);
            }
        }

        break;
    case config::ButtonDefinition::Kind::Layout: {
        const std::vector<config::LayoutDefinition>& layouts = theme::settings().layouts;
        const auto found = std::ranges::find(layouts, button.command, &config::LayoutDefinition::id);

        if (attached && found != layouts.end()) {
            newTabWithLayout(config::LayoutDefinition(*found));
        }

        break;
    }
    case config::ButtonDefinition::Kind::Run:
        if (TerminalView* view = m_area->viewFor(m_area->focusedPane())) {
            view->runCommand(button.command, button.enter);
            m_area->focusTerminal();
        }

        break;
    case config::ButtonDefinition::Kind::Combo:
        // Its steps wait for the daemon's answers, so it needs a real one
        // (not the screenshots' preview). The settings only keep combos
        // that parse.
        if (const auto steps = config::parseCombo(button.command); steps && m_daemon->state() == DaemonClient::State::Attached) {
            m_combos->start(*steps);
        }

        break;
    }
}

void MainWindow::runComboStep(const config::ComboStep& step)
{
    using Kind = config::ComboStep::Kind;

    switch (step.kind) {
    case Kind::Action:
        // A plain new tab: the layout picker of the New Tab button would
        // leave the next steps without the tab they are for.
        if (const config::ActionSpec* spec = config::findAction(step.text); spec != nullptr && spec->action == Action::NewTab) {
            runAction(Action::NewTab);
        } else {
            runButtonCommand(config::ButtonCommand{.kind = config::ButtonKind::Action, .command = step.text, .enter = true});
        }

        break;
    case Kind::Layout:
        runButtonCommand(config::ButtonCommand{.kind = config::ButtonKind::Layout, .command = step.text, .enter = true});
        break;
    case Kind::Run:
    case Kind::Type:
        runButtonCommand(config::ButtonCommand{.kind = config::ButtonKind::Run, .command = step.text, .enter = step.kind == Kind::Run});
        break;
    case Kind::Wait:
        break;
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_area && event->type() == QEvent::Resize) {
        m_settingsBanner->reposition();
    }

    return QWidget::eventFilter(watched, event);
}

void MainWindow::preview(const protocol::Layout& layout, const QList<QJsonObject>& panes)
{
    m_preview = true;
    m_area->setStatusText({});

    for (const QJsonObject& meta : panes) {
        storePaneMeta(meta);
    }

    applyLayout(layout);
}

void MainWindow::storePaneMeta(const QJsonObject& meta, bool live)
{
    const protocol::PaneId pane = paneOf(meta);
    PaneInfo& info = m_panes[pane];
    const protocol::AgentState previous = info.agentState;
    info.title = meta.value(QLatin1String("title")).toString();
    info.cwd = meta.value(QLatin1String("cwd")).toString();
    const QJsonObject remote = meta.value(QLatin1String("remote")).toObject();
    info.remoteHost = remote.value(QLatin1String("host")).toString();
    info.remoteCwd = remote.value(QLatin1String("cwd")).toString();
    info.program = meta.value(QLatin1String("program")).toString();
    const QJsonObject agent = meta.value(QLatin1String("agent")).toObject();
    info.agentState = protocol::agentStateFromString(agent.value(QLatin1String("state")).toString()).value_or(protocol::AgentState::None);
    info.agentName = agent.value(QLatin1String("name")).toString();
    info.agentMessage = agent.value(QLatin1String("message")).toString();

    // Done arriving in the pane the user is on is seen as it arrives: the
    // daemon is told, and the pane is kept idle here at once, as the daemon
    // will have it a moment later. Showing done until then would flash the
    // mark this is meant to spare.
    if (live && info.agentState == protocol::AgentState::Done && paneInFront(pane)) {
        info.agentState = protocol::AgentState::Idle;
        info.agentMessage.clear();
        m_daemon->request(method::kPaneAcknowledge, paneParams(pane));
    }

    // A new state is a new reason (or none) for Go Back to come here.
    if (info.agentState != previous) {
        m_attentionOffered.erase(pane);
        m_attentionSince.erase(pane);

        if (info.agentState == protocol::AgentState::NeedsInput || info.agentState == protocol::AgentState::Done) {
            m_attentionSince.emplace(pane, ++m_attentionCount);
        }
    }

    paneInfoChanged();

    if (live && info.agentState != previous) {
        notifyAgentChange(pane, previous);
    }
}

void MainWindow::setNotifier(Notifier* notifier)
{
    if (m_notifier != nullptr) {
        m_notifier->disconnect(this);
        m_notifier->deleteLater();
    }

    m_notifier = notifier;
    m_notifier->setParent(this);
    connect(m_notifier, &Notifier::activated, this, &MainWindow::onNotificationActivated);
}

bool MainWindow::paneVisible(protocol::PaneId pane) const
{
    return isActiveWindow() && !isMinimized() && tabOf(pane) != 0 && tabOf(pane) == m_layout.activeTab;
}

QString MainWindow::tabNameOf(protocol::PaneId pane) const
{
    const protocol::TabLayout* tab = findTab(tabOf(pane));
    return tab == nullptr || tab->name.isEmpty() ? QStringLiteral("Terminal") : tab->name;
}

void MainWindow::notifyAgentChange(protocol::PaneId pane, protocol::AgentState previous)
{
    const PaneInfo& info = m_panes.at(pane);
    const bool alerting = info.agentState == protocol::AgentState::NeedsInput || info.agentState == protocol::AgentState::Done;

    // Left needs_input/done (answered, acknowledged, working again): the
    // notification is stale.
    if (!alerting) {
        if (previous == protocol::AgentState::NeedsInput || previous == protocol::AgentState::Done) {
            m_notifier->withdraw(pane);
        }

        return;
    }

    // notifications.desktop turns all of them off, .done and .needs-input one kind.
    const config::Settings& settings = theme::settings();
    const bool wanted = info.agentState == protocol::AgentState::Done ? settings.notifyDone : settings.notifyNeedsInput;

    if (paneVisible(pane) || !settings.desktopNotifications || !wanted) {
        m_notifier->withdraw(pane);
        return;
    }

    const QString tab = tabNameOf(pane);
    m_notifier->show(pane, agentHeadline(info), info.agentMessage.isEmpty() ? tab : info.agentMessage + QLatin1Char('\n') + tab);
}

void MainWindow::notifyFromPane(protocol::PaneId pane, const QString& title, const QString& body, bool fromAgent)
{
    const protocol::TabId tab = tabOf(pane);

    // An agent that reports its state notifies through that; its own OSC
    // notifications would notify twice for one event.
    if (fromAgent || tab == 0) {
        return;
    }

    const QString& bellMode = theme::settings().tabBell;

    if (tab != m_layout.activeTab && bellMode != QLatin1String("off")) {
        m_tabs->flashBell(tab);

        if (bellMode == QLatin1String("sticky")) {
            m_tabs->markBell(tab);
        }
    }

    if (paneVisible(pane) || !theme::settings().desktopNotifications || !theme::settings().notifyPrograms) {
        return;
    }

    m_notifier->show(pane, title.isEmpty() ? tabNameOf(pane) : title, title.isEmpty() ? body : body + QLatin1Char('\n') + tabNameOf(pane));
}

void MainWindow::withdrawSeenNotifications()
{
    for (const protocol::PaneId pane : m_notifier->shownPanes()) {
        if (tabOf(pane) == 0 || paneVisible(pane)) {
            m_notifier->withdraw(pane);
        }
    }
}

bool MainWindow::paneInFront(protocol::PaneId pane) const
{
    // A preview has no daemon, and its staged states are there to be shown.
    if (m_preview || m_daemon->state() != DaemonClient::State::Attached || !isActiveWindow() || isMinimized()) {
        return false;
    }

    const protocol::TabLayout* active = findTab(m_layout.activeTab);
    return active != nullptr && active->focusedPane == pane;
}

void MainWindow::acknowledgeSeenAgent()
{
    const protocol::TabLayout* active = findTab(m_layout.activeTab);
    const auto found = active == nullptr ? m_panes.end() : m_panes.find(active->focusedPane);

    if (found != m_panes.end() && found->second.agentState == protocol::AgentState::Done && paneInFront(found->first)) {
        m_daemon->request(method::kPaneAcknowledge, paneParams(found->first));
    }
}

void MainWindow::onNotificationActivated(protocol::PaneId pane, const QString& token)
{
    if (tabOf(pane) == 0) {
        return;
    }

    // Qt's Wayland plugin hands XDG_ACTIVATION_TOKEN to xdg-activation on
    // requestActivate (and clears it). Without a token, or if the compositor
    // refuses, the window may stay in the background; the pane is still
    // selected for when the user gets there.
    if (!token.isEmpty()) {
        qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
    }

    if (isMinimized()) {
        showNormal();
    }

    raise();
    activateWindow();
    m_daemon->request(method::kPaneFocus, paneParams(pane));
}

bool MainWindow::storeTabBackground()
{
    const QString background = activeTabBackground(m_layout, m_panes);

    if (background == theme::tabBackground()) {
        return false;
    }

    theme::setTabBackground(background);
    return true;
}

void MainWindow::paneInfoChanged()
{
    // A [tabs.backgrounds] match follows the directory, like the tab's color.
    if (storeTabBackground()) {
        m_area->tabBackgroundChanged();
        m_sidebar->backgroundSwitcher()->refresh();
    }

    m_tabs->setPaneInfo(m_panes);

    if (m_peek != nullptr) {
        m_peek->paneInfoChanged();
    }
    std::set<protocol::PaneId> attention;
    std::map<protocol::PaneId, std::pair<QString, QString>> labels;

    for (const auto& [pane, info] : m_panes) {
        labels.emplace(pane, std::pair{info.title, displayDirectory(info.cwd)});

        if (info.agentState == protocol::AgentState::NeedsInput) {
            attention.insert(pane);
        }
    }

    m_area->setAttentionPanes(std::move(attention));
    m_area->setPaneLabels(std::move(labels));
    updateGoBackButtons();
}

const protocol::TabLayout* MainWindow::findTab(protocol::TabId tab) const
{
    const auto found = std::ranges::find(m_layout.tabs, tab, &protocol::TabLayout::id);
    return found == m_layout.tabs.end() ? nullptr : &*found;
}

protocol::TabId MainWindow::tabOf(protocol::PaneId pane) const
{
    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (protocol::containsPane(tab.root, pane)) {
            return tab.id;
        }
    }

    return 0;
}

void MainWindow::activateTab(protocol::TabId tab)
{
    if (tab == m_layout.activeTab) {
        m_area->focusTerminal();
        return;
    }

    m_daemon->request(method::kTabActivate, tabParams(tab));
}

Overlay* MainWindow::overlay() const
{
    // Dismissed overlays linger until their deleteLater runs; skip them.
    for (Overlay* open : findChildren<Overlay*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (open->isVisible()) {
            return open;
        }
    }

    return nullptr;
}

Overlay* MainWindow::createConfirmation(
    const QString& title,
    const QString& message,
    const QString& action,
    std::function<void()> run,
    std::function<void()> cancelled
)
{
    auto* dialog = new Overlay(this);
    dialog->setTitle(title);
    dialog->setMessage(message);

    dialog->setButtons({
        Overlay::Button{.label = QStringLiteral("Cancel"), .run = std::move(cancelled), .cancel = true},
        Overlay::Button{.label = action, .kind = TextButton::Kind::Destructive, .run = std::move(run), .accept = true},
    });

    return dialog;
}

void MainWindow::showOverlay(Overlay* overlay, bool animate)
{
    // One dialog at a time: a new one replaces what was open.
    for (Overlay* open : findChildren<Overlay*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (open != overlay) {
            open->dismiss();
        }
    }

    connect(overlay, &Overlay::finished, this, [this] {
        m_area->focusTerminal();
    });

    overlay->open(animate);
    m_frame->raiseGrips();
}

namespace {

// The programs running in a tab, from its tab.close_info reply.
QStringList runningOf(const QJsonObject& info)
{
    QStringList running;

    for (const auto& name : info.value(QLatin1String("running")).toArray()) {
        running.append(name.toString());
    }

    return running;
}

// Adds the names `into` doesn't have yet.
void mergeRunning(QStringList& into, const QStringList& running)
{
    for (const QString& name : running) {
        if (!into.contains(name)) {
            into.append(name);
        }
    }
}

// The name a close dialog calls a tab by.
QString closeName(const protocol::TabLayout& tab)
{
    return tab.name.isEmpty() ? QStringLiteral("Terminal") : tab.name;
}

// "2 panes · running: claude, vim" for what closing tabs would end.
QString closeDetail(qint64 panes, const QStringList& running)
{
    const QString count = panes == 1 ? QStringLiteral("1 pane") : QStringLiteral("%1 panes").arg(panes);
    return count + (running.isEmpty() ? QStringLiteral(" · nothing running") : QStringLiteral(" · running: %1").arg(running.join(QStringLiteral(", "))));
}

} // namespace

std::vector<protocol::TabId> MainWindow::subtabsOf(protocol::TabId tab) const
{
    std::vector<protocol::TabId> subtabs;

    for (const protocol::TabLayout& other : m_layout.tabs) {
        if (other.parent == tab) {
            subtabs.push_back(other.id);
        }
    }

    return subtabs;
}

void MainWindow::closeTabWithSubtabs(protocol::TabId tab, const std::vector<protocol::TabId>& subtabs)
{
    // Ask every tab of the group what would die; the last reply puts up the card.
    struct Pending {
        std::size_t waiting = 0;
        std::vector<protocol::TabId> subtabs;
        qint64 ownPanes = 0;
        QStringList ownRunning;
        qint64 panes = 0;
        QStringList running;
    };

    auto pending = std::make_shared<Pending>();
    pending->waiting = subtabs.size() + 1;
    std::vector<protocol::TabId> group = {tab};
    group.insert(group.end(), subtabs.begin(), subtabs.end());

    for (const protocol::TabId member : group) {
        const QJsonObject params = tabParams(member);

        m_daemon->request(method::kTabCloseInfo, params, [this, tab, member, pending](const DaemonClient::Reply& reply) {
            --pending->waiting;

            // Tabs that went away in the meantime are left out.
            if (reply && findTab(member) != nullptr) {
                const QJsonObject info = reply->toObject();
                const QStringList running = runningOf(info);
                pending->panes += info.value(QLatin1String("panes")).toInteger();
                mergeRunning(pending->running, running);

                if (member == tab) {
                    pending->ownPanes = info.value(QLatin1String("panes")).toInteger();
                    pending->ownRunning = running;
                } else {
                    pending->subtabs.push_back(member);
                }
            }

            if (pending->waiting > 0) {
                return;
            }

            const protocol::TabLayout* found = findTab(tab);

            if (found == nullptr) {
                return;
            }

            // The subtabs closed meanwhile: a tab like any other. Subtabs
            // still listed went unanswered (the daemon went away, or this
            // runs while not connected, where every request fails at once):
            // starting over would fail the same way, recursing without end.
            if (pending->subtabs.empty()) {
                if (subtabsOf(tab).empty()) {
                    closeTab(tab, theme::settings().confirmTabClose);
                }

                return;
            }

            const auto closeOne = [this, tab] {
                m_daemon->request(method::kTabClose, tabParams(tab));
            };

            // Already asked by this card: no second confirmation.
            const auto closeSubtabs = [this, closing = pending->subtabs] {
                for (const protocol::TabId id : closing) {
                    m_daemon->request(method::kTabClose, tabParams(id));
                }
            };

            // The subtabs first, so none of them is left heading the group.
            const auto closeGroup = [this, tab, closing = pending->subtabs] {
                for (const protocol::TabId id : closing) {
                    m_daemon->request(method::kTabClose, tabParams(id));
                }

                m_daemon->request(method::kTabClose, tabParams(tab));
            };

            showOverlay(createGroupCloseDialog(
                closeName(*found),
                static_cast<qint64>(pending->subtabs.size()),
                closeDetail(pending->ownPanes, pending->ownRunning),
                closeDetail(pending->panes, pending->running),
                closeOne,
                closeSubtabs,
                closeGroup
            ));
        });
    }
}

Overlay* MainWindow::createGroupCloseDialog(
    const QString& name,
    qint64 subtabs,
    const QString& own,
    const QString& group,
    std::function<void()> closeOne,
    std::function<void()> closeSubtabs,
    std::function<void()> closeGroup
)
{
    const QString count = subtabs == 1 ? QStringLiteral("1 subtab") : QStringLiteral("%1 subtabs").arg(subtabs);
    auto* dialog = new Overlay(this);
    dialog->setTitle(QStringLiteral("Close tab \u201C%1\u201D?").arg(name));
    dialog->setMessage(QStringLiteral("It has %1. Close this tab, its subtabs, or the whole group?\n\nThis tab: %2\nThe group: %3").arg(count, own, group));

    dialog->setButtons({
        Overlay::Button{.label = QStringLiteral("Cancel"), .cancel = true},
        Overlay::Button{.label = QStringLiteral("Close This"), .kind = TextButton::Kind::Normal, .run = std::move(closeOne)},
        Overlay::Button{.label = QStringLiteral("Close Subtabs"), .kind = TextButton::Kind::Normal, .run = std::move(closeSubtabs)},
        Overlay::Button{.label = QStringLiteral("Close Group"), .kind = TextButton::Kind::Destructive, .run = std::move(closeGroup), .accept = true},
    });

    return dialog;
}

void MainWindow::closeTab(protocol::TabId tab, bool askWhenIdle)
{
    // With subtabs there is a choice to make, so this one always asks.
    if (const std::vector<protocol::TabId> subtabs = subtabsOf(tab); !subtabs.empty()) {
        closeTabWithSubtabs(tab, subtabs);
        return;
    }

    const QJsonObject params = tabParams(tab);

    m_daemon->request(method::kTabCloseInfo, params, [this, tab, params, askWhenIdle](const DaemonClient::Reply& reply) {
        const protocol::TabLayout* found = findTab(tab);

        if (!reply || found == nullptr) {
            return;
        }

        const QJsonObject info = reply->toObject();
        const QStringList running = runningOf(info);
        const QString detail = closeDetail(info.value(QLatin1String("panes")).toInteger(), running);
        const QString name = closeName(*found);

        const auto close = [this, params] {
            m_daemon->request(method::kTabClose, params);
        };

        if (!askWhenIdle && running.isEmpty()) {
            close();
            return;
        }

        showOverlay(createConfirmation(QStringLiteral("Close tab \u201C%1\u201D?").arg(name), detail, QStringLiteral("Close Tab"), close));
    });
}

void MainWindow::closeTabs(const std::vector<protocol::TabId>& tabs, bool askWhenIdle)
{
    if (tabs.size() <= 1) {
        if (!tabs.empty()) {
            closeTab(tabs.front(), askWhenIdle);
        }

        return;
    }

    // A group among them is never closed without a word.
    askWhenIdle = askWhenIdle || std::ranges::any_of(tabs, [this](protocol::TabId tab) {
        return !subtabsOf(tab).empty();
    });

    // Ask every tab what would die; the last reply puts up one confirmation.
    struct Pending {
        std::size_t waiting = 0;
        std::vector<protocol::TabId> tabs;
        qint64 panes = 0;
        QStringList running;
    };

    auto pending = std::make_shared<Pending>();
    pending->waiting = tabs.size();

    for (const protocol::TabId tab : tabs) {
        const QJsonObject params = tabParams(tab);

        m_daemon->request(method::kTabCloseInfo, params, [this, tab, pending, askWhenIdle](const DaemonClient::Reply& reply) {
            --pending->waiting;

            // Tabs that went away in the meantime are left out.
            if (reply && findTab(tab) != nullptr) {
                const QJsonObject info = reply->toObject();
                pending->tabs.push_back(tab);
                pending->panes += info.value(QLatin1String("panes")).toInteger();
                mergeRunning(pending->running, runningOf(info));
            }

            if (pending->waiting > 0 || pending->tabs.empty()) {
                return;
            }

            const auto count = static_cast<qint64>(pending->tabs.size());
            const QString noun = count == 1 ? QStringLiteral("tab") : QStringLiteral("tabs");
            const QString detail = closeDetail(pending->panes, pending->running);

            const auto close = [this, closing = pending->tabs] {
                for (const protocol::TabId id : closing) {
                    m_daemon->request(method::kTabClose, tabParams(id));
                }
            };

            if (!askWhenIdle && pending->running.isEmpty()) {
                close();
                return;
            }

            const QString title = QStringLiteral("Close %1 %2?").arg(count).arg(noun);
            const QString button = count == 1 ? QStringLiteral("Close Tab") : QStringLiteral("Close %1 Tabs").arg(count);
            showOverlay(createConfirmation(title, detail, button, close));
        });
    }
}

void MainWindow::closePane(protocol::PaneId pane)
{
    const protocol::TabId tab = tabOf(pane);
    const protocol::TabLayout* found = findTab(tab);

    if (found == nullptr) {
        return;
    }

    if (found->root.isLeaf()) {
        closeTab(tab, theme::settings().confirmTabClose);
        return;
    }

    m_daemon->request(method::kPaneInfo, paneParams(pane), [this, pane](const DaemonClient::Reply& reply) {
        if (!reply) {
            return;
        }

        const QJsonObject info = reply->toObject();
        const auto close = [this, pane] {
            m_daemon->request(method::kPaneClose, paneParams(pane));
        };

        // Only the shell at its prompt: nothing to lose.
        if (info.value(QLatin1String("fg_is_shell")).toBool(true)) {
            close();
            return;
        }

        const QString message = QStringLiteral("running: %1").arg(info.value(QLatin1String("fg_comm")).toString());
        showOverlay(createConfirmation(QStringLiteral("Close pane?"), message, QStringLiteral("Close Pane"), close));
    });
}

void MainWindow::splitPane(protocol::PaneId pane, bool right, bool before)
{
    QString direction;

    if (right) {
        direction = before ? QStringLiteral("left") : QStringLiteral("right");
    } else {
        direction = before ? QStringLiteral("up") : QStringLiteral("down");
    }

    if (pane == 0) {
        qCDebug(lcUi) << "split" << direction << "ignored: no focused pane";
        return;
    }

    // Too small to halve: refuse rather than let the panes' minimum sizes
    // squeeze the sidebar (sliding its buttons from under the pointer) or
    // overflow the window. The tab row flashes so the refusal is visible.
    if (!m_area->hasRoomToSplit(pane, right)) {
        qCDebug(lcUi) << "split" << direction << "of pane" << pane << "refused: no room";

        if (const protocol::TabId tab = tabOf(pane)) {
            m_tabs->flashBell(tab);
        }

        return;
    }

    qCDebug(lcUi) << "split" << direction << "of pane" << pane;
    QJsonObject params = paneParams(pane);
    params.insert(QStringLiteral("direction"), direction);

    m_daemon->request(method::kPaneSplit, params, [direction, pane](const DaemonClient::Reply& reply) {
        if (!reply) {
            qCWarning(lcUi) << "split" << direction << "of pane" << pane << "failed:" << reply.error().message;
        }
    });
}

void MainWindow::runAction(Action action)
{
    const protocol::PaneId pane = m_area->focusedPane();

    switch (action) {
    case Action::NewTab:
        m_daemon->request(method::kTabCreate, pane != 0 ? QJsonObject{{QStringLiteral("cwd_from_pane"), static_cast<qint64>(pane)}} : QJsonObject{});
        break;
    case Action::ClosePane:
        closePane(pane);
        break;
    case Action::SplitRight:
    case Action::SplitDown:
        splitPane(pane, action == Action::SplitRight);
        break;
    case Action::PreviousTab:
        cycleTab(-1);
        break;
    case Action::NextTab:
        cycleTab(1);
        break;
    case Action::GoBack:
        goBack();
        break;
    case Action::ToggleSidebar:
        setSidebarVisible(!sidebarVisible());
        break;
    case Action::ToggleFullScreen:
        // Only the fullscreen bit flips, so leaving fullscreen comes back
        // to a maximized window if it was one.
        setWindowState(windowState() ^ Qt::WindowFullScreen);

        break;
    case Action::FocusLeft:
        moveFocus(TerminalArea::Direction::Left);
        break;
    case Action::FocusRight:
        moveFocus(TerminalArea::Direction::Right);
        break;
    case Action::FocusUp:
        moveFocus(TerminalArea::Direction::Up);
        break;
    case Action::FocusDown:
        moveFocus(TerminalArea::Direction::Down);
        break;
    case Action::ResizeLeft:
        m_area->moveDivider(TerminalArea::Direction::Left);
        break;
    case Action::ResizeRight:
        m_area->moveDivider(TerminalArea::Direction::Right);
        break;
    case Action::ResizeUp:
        m_area->moveDivider(TerminalArea::Direction::Up);
        break;
    case Action::ResizeDown:
        m_area->moveDivider(TerminalArea::Direction::Down);
        break;
    case Action::ToggleZoom:
        // A tab with one pane has nothing to zoom: the tab row flashes.
        if (!m_area->toggleZoom() && m_layout.activeTab != 0) {
            m_tabs->flashBell(m_layout.activeTab);
        }

        break;
    case Action::CloseTab:
        if (m_layout.activeTab != 0) {
            closeTab(m_layout.activeTab, theme::settings().confirmTabClose);
        }

        break;
    case Action::RenameTab:
        renameActiveTab();
        break;
    case Action::SplitLeft:
        splitPane(pane, true, true);
        break;
    case Action::SplitUp:
        splitPane(pane, false, true);
        break;
    case Action::MoveTabUp:
        moveActiveTab(-1);
        break;
    case Action::MoveTabDown:
        moveActiveTab(1);
        break;
    case Action::NewSubtab:
        newSubtab(m_layout.activeTab);
        break;
    case Action::PreviousSubtab:
        cycleSubtab(-1);
        break;
    case Action::NextSubtab:
        cycleSubtab(1);
        break;
    case Action::ToggleGroup:
        toggleGroup();
        break;
    case Action::CloseAllSubtabs:
        closeAllSubtabs();
        break;
    case Action::GoToTab1:
    case Action::GoToTab2:
    case Action::GoToTab3:
    case Action::GoToTab4:
    case Action::GoToTab5:
    case Action::GoToTab6:
    case Action::GoToTab7:
    case Action::GoToTab8:
    case Action::GoToLastTab:
        goToTab(tabNumber(action).value_or(0));
        break;
    case Action::FontBigger:
        zoomFont(1);
        break;
    case Action::FontSmaller:
        zoomFont(-1);
        break;
    case Action::FontReset:
        zoomFont(0);
        break;
    case Action::MainMenu:
        openMainMenu();
        break;
    case Action::ColorTheme:
        openColorThemeMenu();
        break;
    case Action::NextBackground:
        nextBackground();
        break;
    case Action::Layouts:
        openLayouts();
        break;
    case Action::Settings:
        openSettings();
        break;
    case Action::Shortcuts:
        showShortcuts();
        break;
    case Action::CommandPalette:
        openCommandPalette();
        break;
    // The find bar belongs to a pane; from anywhere else in the window
    // (the sidebar, the bar's own field) it is the focused pane's.
    case Action::Find:
        if (TerminalView* view = m_area->viewFor(pane); view != nullptr) {
            view->openFind();
        }

        break;
    case Action::Copy:
    case Action::Paste:
    case Action::ScrollPageUp:
    case Action::ScrollPageDown:
    case Action::ScrollToTop:
    case Action::ScrollToBottom:
    case Action::PreviousCommand:
    case Action::NextCommand:
    case Action::CopyCommand:
    case Action::CopyCommandOutput:
        break;
    }
}

void MainWindow::moveFocus(TerminalArea::Direction direction)
{
    // Moving out of a zoomed pane shows the split again first (the other
    // panes need their geometry to be found).
    if (m_area->zoomedPane(m_layout.activeTab) != 0) {
        m_area->toggleZoom();
    }

    if (const auto pane = m_area->neighbor(direction)) {
        m_daemon->request(method::kPaneFocus, paneParams(*pane));
    }
}

void MainWindow::cycleTab(int step)
{
    const auto& tabs = m_layout.tabs;

    if (tabs.size() < 2) {
        return;
    }

    // Walks the list in the step's direction to the nearest other tab the
    // sidebar shows, so a filter narrows cycling to its matches (also when
    // the active tab is not one of them). Nothing with no other tab shown.
    // Without a filter the steps are the sidebar's rows: the subtabs that
    // show are stops like any tab, and a collapsed group is one stop, which
    // opens where it was used last.
    const bool filtered = !m_tabs->filter().isEmpty();

    if (!filtered) {
        if (const protocol::TabId target = m_tabs->rowStepTarget(step); target != 0) {
            activateTab(target);
        }

        return;
    }

    const std::vector<protocol::TabId> shown = m_tabs->visibleTabs();
    const auto current = std::ranges::find(tabs, m_layout.activeTab, &protocol::TabLayout::id);
    const auto count = static_cast<std::ptrdiff_t>(tabs.size());
    const std::ptrdiff_t index = current == tabs.end() ? 0 : std::distance(tabs.begin(), current);

    for (std::ptrdiff_t moved = 1; moved < count; ++moved) {
        const std::ptrdiff_t next = (((index + step * moved) % count) + count) % count;
        const protocol::TabLayout& tab = tabs.at(static_cast<std::size_t>(next));

        if (std::ranges::contains(shown, tab.id)) {
            activateTab(tab.id);
            return;
        }
    }
}

void MainWindow::cycleSubtab(int step)
{
    const protocol::TabLayout* active = findTab(m_layout.activeTab);

    if (active == nullptr) {
        return;
    }

    // The group's tabs the sidebar's filter keeps (all of them without one).
    const std::vector<protocol::TabId> shown = m_tabs->visibleTabs();
    std::vector<protocol::TabId> group;

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (protocol::groupOf(tab) == protocol::groupOf(*active) && (tab.id == active->id || std::ranges::contains(shown, tab.id))) {
            group.push_back(tab.id);
        }
    }

    if (group.size() < 2) {
        return;
    }

    const auto count = static_cast<std::ptrdiff_t>(group.size());
    const std::ptrdiff_t index = std::distance(group.begin(), std::ranges::find(group, active->id));
    activateTab(group.at(static_cast<std::size_t>((((index + step) % count) + count) % count)));
}

void MainWindow::toggleGroup()
{
    const auto active = std::ranges::find(m_layout.tabs, m_layout.activeTab, &protocol::TabLayout::id);

    // With tabs.auto-collapse the active tab decides what is folded.
    if (active == m_layout.tabs.end() || theme::settings().tabAutoCollapse) {
        return;
    }

    const auto head = std::ranges::find(m_layout.tabs, protocol::groupOf(*active), &protocol::TabLayout::id);

    if (head != m_layout.tabs.end()) {
        m_daemon->request(method::kTabSetCollapsed, tabParams(head->id, {{QStringLiteral("collapsed"), !head->collapsed}}));
    }
}

void MainWindow::closeAllSubtabs()
{
    std::vector<protocol::TabId> subtabs;

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (tab.parent != 0) {
            subtabs.push_back(tab.id);
        }
    }

    if (subtabs.empty()) {
        if (m_layout.activeTab != 0) {
            m_tabs->flashBell(m_layout.activeTab);
        }

        return;
    }

    // Always asks, like closing a group: one card for all of them.
    closeTabs(subtabs, true);
}

void MainWindow::newSubtab(protocol::TabId tab)
{
    const protocol::TabLayout* under = findTab(tab);

    if (under == nullptr) {
        return;
    }

    // The directory of the tab it goes under: from another tab's menu that
    // isn't the pane the user is on (the daemon's default).
    const QJsonObject params{
        {QStringLiteral("parent"), static_cast<qint64>(tab)},
        {QStringLiteral("cwd_from_pane"), static_cast<qint64>(under->focusedPane)},
    };

    m_daemon->request(method::kTabCreate, params);
}

void MainWindow::goBack()
{
    if (const protocol::PaneId pane = attentionTarget(); pane != 0) {
        // Once per state: an agent left waiting does not keep Go Back from
        // reaching the others and, after them, the tabs used before.
        m_attentionOffered.insert(pane);

        // A filter hiding the tab would leave the sidebar without its row.
        if (!std::ranges::contains(m_tabs->visibleTabs(), tabOf(pane))) {
            m_sidebar->filterField()->clear();
        }

        m_daemon->request(method::kPaneFocus, paneParams(pane));
        updateGoBackButtons();
        return;
    }

    if (const protocol::TabId target = goBackTarget(); target != 0) {
        activateTab(target);
    }
}

QJsonObject MainWindow::markPaneDrop(protocol::PaneId pane, QPoint globalPosition)
{
    clearPaneDrop();
    const protocol::TabLayout* tab = findTab(tabOf(pane));

    if (tab == nullptr) {
        return {};
    }

    QJsonObject move = paneParams(pane);

    if (const auto zone = m_area->dropZoneAt(pane, m_area->mapFromGlobal(globalPosition)); zone) {
        static constexpr std::array kPlaces = {QLatin1StringView("left"), QLatin1StringView("right"), QLatin1StringView("up"), QLatin1StringView("down"), QLatin1StringView("swap")};
        m_area->showDropZone(zone->area);
        move.insert(QStringLiteral("target"), static_cast<qint64>(zone->target));
        move.insert(QStringLiteral("place"), kPlaces.at(static_cast<std::size_t>(zone->place)));
        return move;
    }

    // The sidebar's list, while it shows.
    const TabList::PaneDrop drop = m_tabs->isVisible() ? m_tabs->paneDropAt(m_tabs->mapFromGlobal(globalPosition)) : TabList::PaneDrop{};

    // Onto its own tab, or out of a tab it is alone in: nothing to do.
    if (drop.kind == TabList::PaneDrop::Kind::Tab && drop.tab != tab->id) {
        move.insert(QStringLiteral("tab"), static_cast<qint64>(drop.tab));
    } else if (drop.kind == TabList::PaneDrop::Kind::NewTab && !tab->root.isLeaf()) {
        move.insert(QStringLiteral("new_tab"), true);
    } else {
        return {};
    }

    m_tabs->setPaneDrop(drop);
    return move;
}

void MainWindow::clearPaneDrop()
{
    m_area->showDropZone({});
    m_tabs->setPaneDrop({});
}

protocol::PaneId MainWindow::attentionTarget() const
{
    const protocol::TabLayout* active = findTab(m_layout.activeTab);
    const protocol::PaneId watched = active == nullptr ? 0 : active->focusedPane;
    const bool filtered = theme::settings().stickyFilter;
    const std::vector<protocol::TabId> shown = filtered ? m_tabs->visibleTabs() : std::vector<protocol::TabId>{};
    protocol::PaneId best = 0;
    bool bestNeedsInput = false;
    std::uint64_t bestSince = 0;

    for (const auto& [pane, since] : m_attentionSince) {
        const auto info = m_panes.find(pane);
        const protocol::TabId tab = tabOf(pane);

        if (info == m_panes.end() || tab == 0 || pane == watched || m_attentionOffered.contains(pane)) {
            continue;
        }

        if (filtered && !std::ranges::contains(shown, tab)) {
            continue;
        }

        // Needing input comes before being done; within a kind, the one
        // that got there first.
        const bool needsInput = info->second.agentState == protocol::AgentState::NeedsInput;
        const bool better = best == 0 || (needsInput && !bestNeedsInput) || (needsInput == bestNeedsInput && since < bestSince);

        if (better) {
            best = pane;
            bestNeedsInput = needsInput;
            bestSince = since;
        }
    }

    return best;
}

void MainWindow::updateGoBackButtons()
{
    const bool attention = attentionTarget() != 0;
    const bool enabled = attention || goBackTarget() != 0;

    for (ActionButtons* actions : {&m_titleBar->actions(), &m_sidebar->actions()}) {
        actions->setGoBackEnabled(enabled);
        actions->setGoBackAttention(attention);
    }
}

protocol::TabId MainWindow::goBackTarget() const
{
    if (m_recentTabs.size() < 2) {
        return 0;
    }

    // Tabs passed through quickly have not moved in the order, so the one
    // after the active tab is always the next step back. A tab the sidebar
    // filter hides is skipped, so going back stays among the tabs shown;
    // with no other tab shown there is nowhere to go.
    const std::vector<protocol::TabId> shown = m_tabs->visibleTabs();
    const auto current = std::ranges::find(m_recentTabs, m_layout.activeTab);
    const std::size_t count = m_recentTabs.size();
    const std::size_t start = current == m_recentTabs.end() ? count - 1 : static_cast<std::size_t>(std::distance(m_recentTabs.begin(), current));

    for (std::size_t step = 1; step <= count; ++step) {
        const protocol::TabId tab = m_recentTabs.at((start + step) % count);

        if (tab != m_layout.activeTab && std::ranges::contains(shown, tab)) {
            return tab;
        }
    }

    return 0;
}

void MainWindow::trackRecentTabs(protocol::TabId previousActive)
{
    std::erase_if(m_recentTabs, [this](protocol::TabId tab) {
        return findTab(tab) == nullptr;
    });

    // The first layout: the active tab is the one being used.
    if (m_recentTabs.empty() && m_layout.activeTab != 0) {
        m_recentTabs.push_back(m_layout.activeTab);
    }

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (!std::ranges::contains(m_recentTabs, tab.id)) {
            m_recentTabs.push_back(tab.id);
        }
    }

    if (m_layout.activeTab != previousActive) {
        m_visitTimer->start();
    }
}

void MainWindow::goToTab(int number)
{
    // The sidebar's numbering: subtabs don't count.
    std::vector<protocol::TabId> tabs;

    for (const protocol::TabLayout& tab : m_layout.tabs) {
        if (tab.parent == 0) {
            tabs.push_back(tab.id);
        }
    }

    if (tabs.empty() || std::cmp_greater(number, tabs.size())) {
        return;
    }

    const protocol::TabId tab = number == 0 ? tabs.back() : tabs.at(static_cast<std::size_t>(number - 1));
    const protocol::TabLayout* active = findTab(m_layout.activeTab);

    // Its own group: the tab itself, as a click on its row there.
    activateTab(active != nullptr && protocol::groupOf(*active) == tab ? tab : m_tabs->groupTarget(tab));
}

void MainWindow::moveActiveTab(int step)
{
    const auto& tabs = m_layout.tabs;
    const auto current = std::ranges::find(tabs, m_layout.activeTab, &protocol::TabLayout::id);

    if (current == tabs.end()) {
        return;
    }

    // Its place among its siblings (tab.move's index), and how many there are.
    std::ptrdiff_t index = step;
    std::ptrdiff_t siblings = 0;

    for (auto tab = tabs.begin(); tab != tabs.end(); ++tab) {
        if (tab->parent != current->parent) {
            continue;
        }

        index += tab < current ? 1 : 0;
        ++siblings;
    }

    if (index < 0 || index >= siblings) {
        return;
    }

    m_daemon->request(method::kTabMove, tabParams(current->id, {{QStringLiteral("index"), static_cast<qint64>(index)}}));
}

void MainWindow::renameActiveTab()
{
    const protocol::TabId tab = m_layout.activeTab;

    if (tab == 0) {
        return;
    }

    if (!m_tabs->filter().isEmpty()) {
        m_sidebar->filterField()->clear();
    }

    if (!sidebarVisible()) {
        m_hideSidebarAfterRename = true;
        setSidebarVisible(true);

        // Lay the sidebar out now, so the editor lands on the tab's row.
        m_sidebar->layout()->activate();
    }

    m_tabs->startRename(tab);
}

void MainWindow::zoomFont(int step)
{
    const int zoom = step == 0 ? 0 : theme::fontZoom() + step;

    // The zoom stops where the size would leave the font size range.
    const double size = theme::settings().fontSize + zoom;

    if (zoom == theme::fontZoom() || size < theme::kMinFontSize || size > theme::kMaxFontSize) {
        return;
    }

    theme::setFontZoom(zoom);
    m_area->applySettings();
}

void MainWindow::openMainMenu(bool animate)
{
    const auto run = [this](Action action) {
        return [this, action] {
            runAction(action);
        };
    };

    const auto item = [&run](const QString& label, Action action) {
        return MenuItem{.label = label, .shortcut = shortcutText(action), .run = run(action)};
    };

    const bool attached = m_preview || m_daemon->state() == DaemonClient::State::Attached;
    const bool hasPane = m_area->focusedPane() != 0;
    MenuItem splitRight = item(QStringLiteral("Split Right"), Action::SplitRight);
    MenuItem splitDown = item(QStringLiteral("Split Down"), Action::SplitDown);
    splitRight.enabled = hasPane;
    splitDown.enabled = hasPane;
    MenuItem newTab = item(QStringLiteral("New Tab"), Action::NewTab);
    newTab.enabled = attached;

    std::vector<MenuItem> items = {
        newTab,
        splitRight,
        splitDown,
        MenuItem::line(),
        item(QStringLiteral("Command Palette…"), Action::CommandPalette),
        MenuItem::line(),
        item(QStringLiteral("Toggle Sidebar"), Action::ToggleSidebar),
        item(isFullScreen() ? QStringLiteral("Exit Fullscreen") : QStringLiteral("Fullscreen"), Action::ToggleFullScreen),
        item(QStringLiteral("Color Theme…"), Action::ColorTheme),
        item(QStringLiteral("Layouts…"), Action::Layouts),
        MenuItem{
            .label = QStringLiteral("Buttons…"),
            .run =
                [this] {
                    openButtons();
                },
        },
        MenuItem{
            .label = QStringLiteral("Key Bindings…"),
            .run =
                [this] {
                    openKeyBindings();
                },
        },
        item(QStringLiteral("Settings…"), Action::Settings),
        MenuItem::line(),
        MenuItem{
            .label = QStringLiteral("Web Access…"),
            .run =
                [this] {
                    showWebAccess();
                },
        },
        MenuItem::line(),
        MenuItem{
            .label = QStringLiteral("About Matute"),
            .run =
                [this] {
                    showAbout();
                },
        },
        MenuItem::line(),
    };

    // A build without matute-web has nothing to turn on.
    if (!kHaveWebClient) {
        std::erase_if(items, [](const MenuItem& entry) {
            return entry.label == QStringLiteral("Web Access…");
        });
    }

    // Minimize, Maximize and Close Window live in the title bar when it is
    // shown; only repeat them in the menu when the title bar is hidden.
    if (!theme::settings().titleBar) {
        items.push_back(MenuItem{
            .label = QStringLiteral("Minimize"),
            .run =
                [this] {
                    showMinimized();
                },
        });

        items.push_back(MenuItem{
            .label = isMaximized() ? QStringLiteral("Restore") : QStringLiteral("Maximize"),
            .run =
                [this] {
                    setWindowState(windowState() ^ Qt::WindowMaximized);
                },
        });

        items.push_back(MenuItem::line());

        items.push_back(MenuItem{
            .label = QStringLiteral("Close Window"),
            .run =
                [this] {
                    close();
                },
        });
    }

    items.push_back(MenuItem{
        .label = QStringLiteral("Quit and Kill All Sessions…"),
        .run =
            [this] {
                confirmQuitAll();
            },
        .enabled = attached,
        .destructive = true,
    });

    m_menu->setItems(std::move(items));

    popupAtMenuButton(animate);
}

void MainWindow::openCommandPalette()
{
    // The key that opens it also closes it.
    if (CommandPalette* open = commandPalette(); open != nullptr) {
        open->dismiss();
        return;
    }

    std::vector<PaletteItem> items;
    const bool attached = m_preview || m_daemon->state() == DaemonClient::State::Attached;

    for (const config::ActionSpec& spec : config::actionSpecs()) {
        const Action action = spec.action;

        // Not itself, and nothing that needs a session while there is none.
        if (action == Action::CommandPalette || (!attached && action != Action::Settings && action != Action::Shortcuts && action != Action::Layouts)) {
            continue;
        }

        items.push_back(PaletteItem{
            .label = QString(spec.label),
            .detail = shortcutText(action),
            .run =
                [this, action] {
                    runActionInFocus(action);
                },
        });
    }

    if (attached) {
        for (const protocol::TabLayout& tab : m_layout.tabs) {
            if (tab.id == m_layout.activeTab) {
                continue;
            }

            items.push_back(PaletteItem{
                .label = QStringLiteral("Go to Tab: %1").arg(tab.name.isEmpty() ? QStringLiteral("Terminal") : tab.name),
                .detail = QStringLiteral("Tab"),
                .run =
                    [this, id = tab.id] {
                        activateTab(id);
                    },
            });
        }

        for (const config::LayoutDefinition& layout : theme::settings().layouts) {
            items.push_back(PaletteItem{
                .label = QStringLiteral("New Tab: %1").arg(layout.id),
                .detail = QStringLiteral("Layout"),
                .run =
                    [this, layout] {
                        newTabWithLayout(layout);
                    },
            });
        }

        items.push_back(PaletteItem{
            .label = QStringLiteral("Save Tab as Layout\u2026"),
            .detail = {},
            .run =
                [this] {
                    saveTabAsLayout();
                },
        });

        // The shell commands and combos of the user's buttons, so they can
        // be run (and repeated) from here too.
        const std::vector<config::ButtonDefinition>& buttons = theme::settings().buttons;

        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const bool combo = buttons.at(i).kind == config::ButtonKind::Combo;

            if ((buttons.at(i).kind != config::ButtonKind::Run && !combo) || m_area->focusedPane() == 0) {
                continue;
            }

            items.push_back(PaletteItem{
                .label = (combo ? QStringLiteral("Combo: %1") : QStringLiteral("Run: %1")).arg(buttonCommandLabel(buttons.at(i).command)),
                .detail = QStringLiteral("Button"),
                .run =
                    [this, index = static_cast<int>(i)] {
                        runCustomButton(index);
                    },
            });
        }

        // And those of the custom shortcuts, with their key (their layouts
        // are already there as New Tab rows).
        const std::vector<config::CustomShortcut>& shortcuts = theme::settings().customShortcuts;

        for (std::size_t i = 0; i < shortcuts.size(); ++i) {
            const config::CustomShortcut& shortcut = shortcuts.at(i);

            // A button that types the same is already a row.
            const bool listed = std::ranges::any_of(buttons, [&shortcut](const config::ButtonDefinition& button) {
                return button.click() == shortcut.command;
            });

            const bool combo = shortcut.command.kind == config::ButtonKind::Combo;

            if ((shortcut.command.kind != config::ButtonKind::Run && !combo) || listed || m_area->focusedPane() == 0) {
                continue;
            }

            items.push_back(PaletteItem{
                .label = (combo ? QStringLiteral("Combo: %1") : QStringLiteral("Run: %1")).arg(buttonCommandLabel(shortcut.command.command)),
                .detail = shortcut.keys.empty() ? QStringLiteral("Shortcut") : config::displayKey(shortcut.keys.front()),
                .run =
                    [this, index = static_cast<int>(i)] {
                        runCustomShortcut(index);
                    },
            });
        }
    }

    items.push_back(PaletteItem{
        .label = QStringLiteral("Buttons\u2026"),
        .detail = {},
        .run =
            [this] {
                openButtons();
            },
    });

    items.push_back(PaletteItem{
        .label = QStringLiteral("Key Bindings\u2026"),
        .detail = {},
        .run =
            [this] {
                openKeyBindings();
            },
    });

    if (kHaveWebClient) {
        items.push_back(PaletteItem{
            .label = QStringLiteral("Web Access"),
            .detail = {},
            .run =
                [this] {
                    showWebAccess();
                },
        });
    }

    items.push_back(PaletteItem{
        .label = QStringLiteral("About Matute"),
        .detail = {},
        .run =
            [this] {
                showAbout();
            },
    });

    // A dialog and the palette would fight over the keyboard.
    for (Overlay* open : findChildren<Overlay*>(QString(), Qt::FindDirectChildrenOnly)) {
        open->dismiss();
    }

    auto* palette = new CommandPalette(this, std::move(items), QSettings().value(kRecentCommandsKey).toStringList());
    connect(palette, &CommandPalette::itemRun, this, &rememberCommand);

    connect(palette, &CommandPalette::finished, this, [this] {
        m_area->focusTerminal();
    });

    palette->open();
    m_frame->raiseGrips();
}

CommandPalette* MainWindow::commandPalette() const
{
    // A dismissed palette is hidden until its deleteLater runs.
    for (CommandPalette* palette : findChildren<CommandPalette*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!palette->isHidden()) {
            return palette;
        }
    }

    return nullptr;
}

void MainWindow::popupAtMenuButton(bool animate)
{
    if (AppHeader* header = menuButton()) {
        const QRect button = header->buttonRect();
        m_menu->setDoubleClickZone(QRect(header->mapToGlobal(button.topLeft()), button.size()));
        header->setMenuOpen(true);
        m_menu->popup(header->mapToGlobal(button.bottomLeft() + QPoint(0, 4)), animate);
    } else {
        m_menu->setDoubleClickZone({});
        m_menu->popup(mapToGlobal(QPoint(8, 8)), animate);
    }
}

void MainWindow::openPaneContextMenu(protocol::PaneId pane, QPoint globalPosition, bool animate)
{
    TerminalView* view = m_area->viewFor(pane);

    if (view == nullptr) {
        return;
    }

    const protocol::TabId tab = tabOf(pane);
    const protocol::TabLayout* found = findTab(tab);
    const bool split = found != nullptr && protocol::panesInOrder(found->root).size() > 1;
    const bool zoomed = tab != 0 && m_area->zoomedPane(tab) != 0;
    const bool hasSelection = view->model().hasSelection();
    const QMimeData* clipboardMime = QGuiApplication::clipboard()->mimeData(QClipboard::Clipboard);
    const bool hasClipboard = clipboardMime != nullptr && clipboardMime->hasText();
    const QPointer<TerminalView> target(view);

    std::vector<MenuItem> items = {
        MenuItem{
            .label = QStringLiteral("Copy"),
            .shortcut = shortcutText(Action::Copy),
            .run =
                [target] {
                    if (!target.isNull()) {
                        target->runAction(Action::Copy);
                    }
                },
            .enabled = hasSelection,
        },
        MenuItem{
            .label = QStringLiteral("Paste"),
            .shortcut = shortcutText(Action::Paste),
            .run =
                [target] {
                    if (!target.isNull()) {
                        target->runAction(Action::Paste);
                    }
                },
            .enabled = hasClipboard,
        },
        MenuItem{
            .label = QStringLiteral("Find"),
            .shortcut = shortcutText(Action::Find),
            .run =
                [target] {
                    if (!target.isNull()) {
                        target->openFind();
                    }
                },
        },
        MenuItem::line(),
        // The last command's, or scrolled back, those of the command at the
        // top of the view; nothing is copied where the shell marks no prompts.
        MenuItem{
            .label = QStringLiteral("Copy Command"),
            .shortcut = shortcutText(Action::CopyCommand),
            .run =
                [target] {
                    if (!target.isNull()) {
                        target->runAction(Action::CopyCommand);
                    }
                },
        },
        MenuItem{
            .label = QStringLiteral("Copy Command Output"),
            .shortcut = shortcutText(Action::CopyCommandOutput),
            .run =
                [target] {
                    if (!target.isNull()) {
                        target->runAction(Action::CopyCommandOutput);
                    }
                },
        },
        MenuItem::line(),
        MenuItem{
            .label = QStringLiteral("Split Right"),
            .shortcut = shortcutText(Action::SplitRight),
            .run =
                [this, pane] {
                    splitPane(pane, true);
                },
        },
        MenuItem{
            .label = QStringLiteral("Split Down"),
            .shortcut = shortcutText(Action::SplitDown),
            .run =
                [this, pane] {
                    splitPane(pane, false);
                },
        },
    };

    if (split) {
        items.push_back(MenuItem{
            .label = zoomed ? QStringLiteral("Unzoom Pane") : QStringLiteral("Zoom Pane"),
            .shortcut = shortcutText(Action::ToggleZoom),
            .run =
                [this] {
                    runAction(Action::ToggleZoom);
                },
        });

        // Out of the split, into a subtab of its own next to this tab.
        items.push_back(MenuItem{
            .label = QStringLiteral("Move to New Subtab"),
            .run =
                [this, pane] {
                    QJsonObject move = paneParams(pane);
                    move.insert(QStringLiteral("new_tab"), true);
                    move.insert(QStringLiteral("subtab"), true);
                    m_daemon->request(method::kPaneMove, move);
                },
        });
    }

    items.push_back(MenuItem::line());

    items.push_back(MenuItem{
        .label = QStringLiteral("Close Pane"),
        .shortcut = shortcutText(Action::ClosePane),
        .run =
            [this, pane] {
                closePane(pane);
            },
        .destructive = true,
    });

    m_paneMenu->setItems(std::move(items));
    m_paneMenu->popup(globalPosition, animate);
}

namespace {

// The split with id `id` in the tree under `node`, or null.
const protocol::LayoutNode* findSplit(const protocol::LayoutNode& node, protocol::NodeId id)
{
    if (node.isLeaf()) {
        return nullptr;
    }

    if (node.id == id) {
        return &node;
    }

    for (const protocol::LayoutNode& child : node.children) {
        if (const protocol::LayoutNode* found = findSplit(child, id)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

void MainWindow::openDividerMenu(protocol::NodeId node, int index, QPoint globalPosition, bool animate)
{
    const protocol::TabLayout* tab = findTab(m_layout.activeTab);
    const protocol::LayoutNode* split = tab == nullptr ? nullptr : findSplit(tab->root, node);

    if (split == nullptr || index < 1 || std::cmp_greater_equal(index, split->children.size())) {
        return;
    }

    const bool sideBySide = split->orientation == protocol::Orientation::Horizontal;

    // Where the divider goes inside the space its two sides hold together:
    // a quarter in from either end, or the middle.
    const auto place = [this, node, index](const QString& label, double first) {
        return MenuItem{
            .label = label,
            .run =
                [this, node, index, first] {
                    m_area->setDividerShare(node, index, first);
                },
        };
    };

    std::vector<MenuItem> items = {
        MenuItem{
            .label = QStringLiteral("Reset"),
            .run =
                [this, node] {
                    m_area->resetSplit(node);
                },
        },
        MenuItem{
            .label = QStringLiteral("Reset All"),
            .run =
                [this] {
                    m_area->resetAllSplits();
                },
        },
        MenuItem::line(),
        place(sideBySide ? QStringLiteral("Left") : QStringLiteral("Top"), 0.25),
        place(QStringLiteral("Half"), 0.5),
        place(sideBySide ? QStringLiteral("Right") : QStringLiteral("Bottom"), 0.75),
    };

    m_paneMenu->setItems(std::move(items));
    m_paneMenu->popup(globalPosition, animate);
}

void MainWindow::openNewTab(bool animate)
{
    const std::vector<config::LayoutDefinition>& layouts = theme::settings().layouts;

    if (layouts.empty()) {
        runAction(Action::NewTab);
        return;
    }

    // Layouts by last use (never used ones after, in file order).
    const QStringList recent = QSettings().value(kRecentLayoutsKey).toStringList();
    std::vector<const config::LayoutDefinition*> ordered;
    ordered.reserve(layouts.size());

    for (const config::LayoutDefinition& layout : layouts) {
        ordered.push_back(&layout);
    }

    std::ranges::stable_sort(ordered, [&recent](const config::LayoutDefinition* a, const config::LayoutDefinition* b) {
        const auto rank = [&recent](const config::LayoutDefinition* layout) {
            const qsizetype index = recent.indexOf(layout->id);
            return index < 0 ? recent.size() : index;
        };

        return rank(a) < rank(b);
    });

    std::vector<MenuItem> items = {
        MenuItem{
            .label = QStringLiteral("Single Pane"),
            .shortcut = shortcutText(Action::NewTab),
            .run =
                [this] {
                    rememberLayoutChoice(kSinglePaneChoice);
                    runAction(Action::NewTab);
                },
        },
        MenuItem::line(),
    };

    int current = 0;

    for (const config::LayoutDefinition* layout : ordered) {
        QString shape = layout->shapeText.simplified();

        if (shape.size() > kPickerShapeLength) {
            shape = shape.first(kPickerShapeLength - 1) + QStringLiteral("…");
        }

        // The last choice is highlighted, so Enter repeats it.
        if (!recent.isEmpty() && recent.front() == layout->id) {
            current = static_cast<int>(items.size());
        }

        items.push_back(MenuItem{
            .label = layout->id,
            .shortcut = shape,
            .run =
                [this, id = layout->id] {
                    // Settings may have changed while the menu was open.
                    if (const config::LayoutDefinition* chosen = ctl::findLayout(theme::settings().layouts, id)) {
                        newTabWithLayout(*chosen);
                    }
                },
        });
    }

    // Last: where the layouts themselves are added, changed and removed.
    items.push_back(MenuItem::line());

    items.push_back(MenuItem{
        .label = QStringLiteral("Edit Layouts…"),
        .shortcut = shortcutText(Action::Layouts),
        .run =
            [this] {
                openLayouts();
            },
    });

    m_menu->setItems(std::move(items));
    m_menu->setDoubleClickZone({});

    if (const QWidget* button = newTabButton()) {
        m_menu->popup(button->mapToGlobal(QPoint(0, button->height() + 4)), animate);
    } else {
        // No title bar and the sidebar hidden: top-left of the terminals.
        m_menu->popup(m_area->mapToGlobal(QPoint(8, 8)), animate);
    }

    m_menu->setCurrentItem(current);
}

void MainWindow::newTabWithLayout(const config::LayoutDefinition& layout)
{
    rememberLayoutChoice(layout.id);
    QJsonObject params = ctl::tabCreateParams(layout, theme::settings().layouts);

    // Like New Tab: the layout's relative directories start from the
    // focused pane's.
    if (const protocol::PaneId pane = m_area->focusedPane(); pane != 0) {
        params.insert(QStringLiteral("cwd_from_pane"), static_cast<qint64>(pane));
    }

    m_daemon->request(method::kTabCreate, params, [id = layout.id](const DaemonClient::Reply& reply) {
        if (!reply) {
            qCWarning(lcUi) << "opening layout" << id << "failed:" << reply.error().message;
        }
    });
}

void MainWindow::showAbout()
{
    const auto show = [this](Overlay* overlay) {
        showOverlay(overlay);
    };

    showOverlay(createAboutDialog(this, show));
}

void MainWindow::showWebAccess(const QString& problem, bool animate)
{
    const config::Settings& settings = m_settings->settings();
    WebAccess access;
    access.enabled = settings.webEnabled;
    access.port = settings.webPort;
    access.readOnly = settings.webReadOnly;
    access.tailscale = !ctl::tailscaleProgram().isEmpty();
    access.problem = problem;
    WebAccessActions actions;

    // Turn On writes the setting (which starts the page through the
    // daemon) and comes back with what there is to show then.
    actions.turnOn = [this] {
        config::Settings changed = m_settings->settings();
        changed.webEnabled = true;

        if (writeSetting(u"web", u"enabled", changed, u"web access")) {
            showWebAccess({}, false);
        }
    };

    actions.turnOff = [this] {
        turnWebAccessOff();
    };

    actions.share = [this] {
        putWebAccessOnTailnet();
    };

    actions.checkAgain = [this] {
        showWebAccess({}, false);
    };

    if (access.enabled) {
        const auto token = ensureWebToken();
        access.token = token.value_or(QString());
        access.tokenError = token ? QString() : token.error();
    }

    // Nothing to ask Tailscale about while there is no page or no token.
    if (!access.enabled || access.token.isEmpty()) {
        showOverlay(createWebAccessDialog(this, access, actions), animate);
        return;
    }

    findTailnetAddress(this, access.port, [this, access, actions, animate](const std::optional<QString>& address) {
        WebAccess found = access;
        found.address = address;
        showOverlay(createWebAccessDialog(this, found, actions), animate);
    });
}

void MainWindow::turnWebAccessOff()
{
    const int port = m_settings->settings().webPort;
    config::Settings changed = m_settings->settings();
    changed.webEnabled = false;

    // The page first: it stops whatever Tailscale then says.
    if (!writeSetting(u"web", u"enabled", changed, u"web access")) {
        showWebAccess(QStringLiteral("The setting could not be saved: the web client is still on."), false);
        return;
    }

    // The card stays up while Tailscale is asked; closed meanwhile, the
    // answer has no card to go to and is only logged.
    const QPointer<Overlay> busy = createWebAccessBusyDialog(this, QStringLiteral("The web client is off. Taking the page off your Tailscale network…"));
    showOverlay(busy, false);

    takeOffTailnet(this, port, [this, busy, port](const std::optional<QString>& failure) {
        if (failure) {
            qCWarning(lcUi).noquote() << "web access: the page could not be taken off the tailnet:" << *failure;
        }

        if (busy.isNull()) {
            return;
        }

        const QString problem = failure
            ? QStringLiteral("Tailscale may still forward to port %1 (`tailscale serve status` shows it):\n\n%2").arg(port).arg(*failure)
            : QString();

        showWebAccess(problem, false);
    });
}

void MainWindow::putWebAccessOnTailnet()
{
    const QPointer<Overlay> busy = createWebAccessBusyDialog(this, QStringLiteral("Asking Tailscale to put the page on your network…"));
    showOverlay(busy, false);

    putOnTailnet(this, m_settings->settings().webPort, [this, busy](const std::expected<QString, QString>& address) {
        if (!address) {
            qCWarning(lcUi).noquote() << "web access: the page could not be put on the tailnet:" << address.error();
        }

        if (!busy.isNull()) {
            showWebAccess(address ? QString() : address.error(), false);
        }
    });
}

void MainWindow::showShortcuts(bool animate)
{
    showOverlay(
        createShortcutsDialog(this, [this] {
            openKeyBindings();
        }),
        animate
    );
}

void MainWindow::confirmQuitAll()
{
    const auto quit = [this] {
        // Close once the daemon has answered (it then hangs up and exits);
        // stop() keeps the client from starting a new daemon meanwhile.
        m_daemon->request(method::kDaemonShutdown, {{QStringLiteral("kill_sessions"), true}}, [this](const DaemonClient::Reply& /*reply*/) {
            m_daemon->stop();
            close();
        });
    };

    // With session.restore the daemon saves the tabs before it kills them.
    const QString restored = theme::settings().restoreSession
        ? QStringLiteral(" The tabs open again the next time Matute starts, with new shells in the same directories.")
        : QString();

    showOverlay(createConfirmation(
        QStringLiteral("Quit and kill all sessions?"),
        QStringLiteral("Every program in every tab is ended (SIGHUP, then SIGKILL after a second), the Matute daemon stops and "
                       "this window closes.%1 To keep the sessions running, use Close Window instead.").arg(restored),
        QStringLiteral("Kill All Sessions"),
        quit
    ));
}

void MainWindow::setSidebarVisible(bool visible)
{
    if (visible == sidebarVisible()) {
        return;
    }

    if (!visible) {
        m_sidebarWidth = m_sidebar->width();
    }

    m_sidebar->setVisible(visible);

    if (visible) {
        m_splitter->setSizes({m_sidebarWidth, std::max(0, m_splitter->width() - m_sidebarWidth)});
    }

    m_area->focusTerminal();
}

bool MainWindow::sidebarVisible() const
{
    return !m_sidebar->isHidden();
}

void MainWindow::restoreSettings()
{
    const QSettings settings;
    const QSize size = settings.value(kSizeKey, kDefaultSize).toSize();
    resize(size.isValid() ? size : kDefaultSize);
    m_sidebarWidth = std::clamp(settings.value(kSidebarWidthKey, theme::kSidebarWidth).toInt(), theme::kSidebarMinWidth, theme::kSidebarMaxWidth);
    m_splitter->setSizes({m_sidebarWidth, std::max(0, width() - m_sidebarWidth)});
    m_sidebar->setVisible(settings.value(kSidebarVisibleKey, true).toBool());

    if (settings.value(kMaximizedKey, false).toBool()) {
        setWindowState(windowState() | Qt::WindowMaximized);
    }
}

void MainWindow::saveSettings() const
{
    QSettings settings;
    settings.setValue(kMaximizedKey, isMaximized());

    // The restored (not maximized) size, so un-maximizing comes back to it.
    settings.setValue(kSizeKey, normalGeometry().size());
    settings.setValue(kSidebarWidthKey, sidebarVisible() ? m_sidebar->width() : m_sidebarWidth);
    settings.setValue(kSidebarVisibleKey, sidebarVisible());
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    saveSettings();
    event->accept();
}

void MainWindow::keyPressEvent(QKeyEvent* event)
{
    // Keys reach the window only when no terminal has focus (empty state,
    // connection screens); app bindings still work there.
    if (const auto action = actionForKey(*event)) {
        runAction(*action);
        return;
    }

    // Once per press, as in TerminalView.
    if (const auto shortcut = customShortcutForKey(*event)) {
        if (!event->isAutoRepeat()) {
            runCustomShortcut(*shortcut);
        }

        return;
    }

    QWidget::keyPressEvent(event);
}

bool MainWindow::event(QEvent* event)
{
    // Double taps are watched on the native window, which exists only once
    // the window is shown and can be recreated.
    if (event->type() == QEvent::Show || event->type() == QEvent::WinIdChange) {
        m_taps->watch(windowHandle());
    }

    // Coming back to the window: what is on screen now has been seen.
    if (event->type() == QEvent::ActivationChange && isActiveWindow()) {
        withdrawSeenNotifications();
        acknowledgeSeenAgent();
    }

    // Bound keys must not be eaten by any Qt shortcut first.
    const auto* key = event->type() == QEvent::ShortcutOverride ? dynamic_cast<QKeyEvent*>(event) : nullptr;

    if (key != nullptr && isBoundKey(*key)) {
        event->accept();
        return true;
    }

    return QWidget::event(event);
}

QString MainWindow::statusText() const
{
    if (m_preview) {
        return {};
    }

    switch (m_daemon->state()) {
    case DaemonClient::State::Attached:
        return {};
    case DaemonClient::State::Connecting:
    case DaemonClient::State::Attaching:
    case DaemonClient::State::StartingDaemon:
        // Reconnecting after a loss keeps the last terminals on screen (a
        // card covers them); only a first connection shows progress text.
        if (!m_layout.tabs.empty()) {
            return {};
        }

        if (m_daemon->state() != DaemonClient::State::StartingDaemon) {
            return QStringLiteral("Connecting…");
        }

        return m_daemon->detail().isEmpty() ? QStringLiteral("Starting the Matute daemon…") : m_daemon->detail();
    case DaemonClient::State::Disconnected:
    case DaemonClient::State::TakenOver:
    case DaemonClient::State::Incompatible:
        // A connection card explains it; the last terminals stay visible
        // (dimmed) behind it, or this text if there never were any.
        return m_layout.tabs.empty() ? QStringLiteral("Matute daemon unavailable") : QString();
    }

    return {};
}

void MainWindow::onStateChanged()
{
    if (m_daemon->state() == DaemonClient::State::Attached) {
        m_wasAttached = true;
    }

    m_area->setStatusText(statusText());
    updateConnectionCard();
    m_area->focusTerminal();
}

Overlay* MainWindow::createConnectionCard(DaemonClient::State state, const QString& detail)
{
    if (state != DaemonClient::State::Disconnected && state != DaemonClient::State::TakenOver && state != DaemonClient::State::Incompatible) {
        return nullptr;
    }

    auto* card = new Overlay(this);

    const auto closeWindow = Overlay::Button{
        .label = QStringLiteral("Close Window"),
        .run =
            [this] {
                close();
            },
    };

    switch (state) {
    case DaemonClient::State::Disconnected:
        card->setTitle(m_wasAttached ? QStringLiteral("Daemon disconnected") : QStringLiteral("Can\u2019t reach the Matute daemon"));

        card->setMessage(
            (m_wasAttached ? QStringLiteral("The connection to the Matute daemon was lost. If it stopped, its sessions are gone; a new daemon "
                                            "starts on reconnect. Retrying every second…")
                           : QStringLiteral("Matute could not connect to or start its daemon. Retrying every second…"))
            + (detail.isEmpty() ? QString() : QStringLiteral("\n\n%1").arg(detail))
        );

        card->setButtons({
            Overlay::Button{
                .label = QStringLiteral("Reconnect"),
                .kind = TextButton::Kind::Primary,
                .run =
                    [this] {
                        m_daemon->reconnect();
                    },
                .accept = true,
            },
        });

        break;
    case DaemonClient::State::TakenOver:
        card->setTitle(QStringLiteral("Open in another window"));
        card->setMessage(QStringLiteral("Another Matute window attached to the sessions, so this one stopped showing them. Nothing was closed."));

        card->setButtons({
            closeWindow,
            Overlay::Button{
                .label = QStringLiteral("Reattach Here"),
                .kind = TextButton::Kind::Primary,
                .run =
                    [this] {
                        m_daemon->reconnect();
                    },
                .accept = true,
            },
        });

        break;
    case DaemonClient::State::Incompatible:
        card->setTitle(QStringLiteral("Incompatible Matute daemon"));

        card->setMessage(
            detail
            + QStringLiteral("\n\nIt is probably left over from before an update. Restart it to use this version (its sessions end), or "
                             "close this window and keep using them with the old version.")
        );

        card->setButtons({
            closeWindow,
            Overlay::Button{
                .label = QStringLiteral("Restart Daemon…"),
                .kind = TextButton::Kind::Destructive,
                .run =
                    [this] {
                        confirmRestartDaemon();
                    },
                .accept = true,
            },
        });

        break;
    default:
        break;
    }

    card->setCardWidth(460);
    return card;
}

void MainWindow::updateConnectionCard()
{
    if (m_preview) {
        return;
    }

    const DaemonClient::State state = m_daemon->state();

    if (state == DaemonClient::State::Attached) {
        if (m_connectionCard != nullptr) {
            m_connectionCard->dismiss();
        }

        return;
    }

    // Retrying passes through Connecting/StartingDaemon/Attaching: the card
    // stays as it is until the outcome is known.
    const bool problem = state == DaemonClient::State::Disconnected || state == DaemonClient::State::TakenOver || state == DaemonClient::State::Incompatible;
    const Overlay* card = m_connectionCard.data();

    if (!problem || (card != nullptr && card->isVisible() && m_connectionCardState == state)) {
        return;
    }

    m_connectionCard = createConnectionCard(state, m_daemon->detail());
    m_connectionCardState = state;
    showOverlay(m_connectionCard);
}

void MainWindow::confirmRestartDaemon()
{
    const pid_t pid = m_daemon->daemonPid();

    const auto restart = [this] {
        if (const auto restarted = m_daemon->restartDaemon(); !restarted) {
            auto* error = new Overlay(this);
            error->setTitle(QStringLiteral("Could not restart the daemon"));
            error->setMessage(restarted.error());
            error->setButtons({Overlay::Button{.label = QStringLiteral("OK"), .cancel = true, .accept = true}});

            connect(error, &Overlay::finished, this, [this] {
                QTimer::singleShot(0, this, &MainWindow::updateConnectionCard);
            });

            showOverlay(error);
        }
    };

    // Cancel brings the incompatible card back.
    const auto cancelled = [this] {
        QTimer::singleShot(0, this, &MainWindow::updateConnectionCard);
    };

    showOverlay(createConfirmation(
        QStringLiteral("Restart the daemon?"),
        QStringLiteral("The old daemon (pid %1) and every session in it end. Then this version\u2019s daemon starts with a fresh session.").arg(pid),
        QStringLiteral("Restart Daemon"),
        restart,
        cancelled
    ));
}

void MainWindow::applyLayout(const protocol::Layout& layout)
{
    const protocol::TabId previousActive = m_layout.activeTab;
    m_layout = layout;
    trackRecentTabs(previousActive);

    // Forget panes that are gone.
    std::erase_if(m_panes, [this](const auto& entry) {
        return tabOf(entry.first) == 0;
    });

    std::erase_if(m_attentionSince, [this](const auto& entry) {
        return !m_panes.contains(entry.first);
    });

    std::erase_if(m_attentionOffered, [this](protocol::PaneId pane) {
        return !m_panes.contains(pane);
    });

    // A pane being dragged may be gone, or what its drop was marked on:
    // the next pointer move marks it again.
    clearPaneDrop();

    // Before the views are (re)built: new ones read their opacity from it.
    const bool backgroundChanged = storeTabBackground();
    m_tabs->setSessionLayout(layout);
    m_area->applyLayout(layout);

    if (m_peek != nullptr) {
        m_peek->layoutChanged();
    }

    if (backgroundChanged) {
        m_area->tabBackgroundChanged();
        m_sidebar->backgroundSwitcher()->refresh();
    }

    paneInfoChanged();
    withdrawSeenNotifications();
    acknowledgeSeenAgent();

    // Follow the daemon's focus, unless the user is typing somewhere else
    // (renaming a tab, a dialog).
    QWidget* focus = QApplication::focusWidget();

    if (focus == nullptr || focus == this || qobject_cast<TerminalView*>(focus) != nullptr) {
        m_area->focusTerminal();
    }

    updateTitle();
}

void MainWindow::updateTitle()
{
    const protocol::PaneId pane = m_area->focusedPane();
    const auto found = m_panes.find(pane);
    const QString title = found == m_panes.end() ? QString() : found->second.title;
    setWindowTitle(title.isEmpty() ? QStringLiteral("Matute") : QStringLiteral("%1 — Matute").arg(title));

    const protocol::TabLayout* tab = findTab(tabOf(pane));

    if (tab == nullptr) {
        m_titleBar->setInfo({});
        return;
    }

    // The pane's position among its tab's panes, in layout order.
    const std::vector<protocol::PaneId> panes = protocol::panesInOrder(tab->root);
    const auto at = std::ranges::find(panes, pane);
    const auto count = static_cast<int>(panes.size());
    const int index = at == panes.end() ? 0 : static_cast<int>(at - panes.begin()) + 1;

    // A new pane has no meta until its shell sets a title or directory (a
    // plain shell never does); its position and zoom still show.
    const PaneInfo none;
    const PaneInfo& meta = found == m_panes.end() ? none : found->second;
    TitleInfo info = makeTitleInfo(meta, index, count);
    info.zoomed = m_area->zoomedPane(m_layout.activeTab) == pane;
    m_titleBar->setInfo(info);
}

void MainWindow::updateTitleBar()
{
    const bool enabled = theme::settings().titleBar;
    m_titleBar->setVisible(enabled);
    m_sidebar->setHeaderVisible(!enabled);
}

QWidget* MainWindow::newTabButton() const
{
    if (!m_titleBar->isHidden()) {
        return m_titleBar->actions().newTabButton();
    }

    if (sidebarVisible() && !m_sidebar->actions().isHidden()) {
        return m_sidebar->actions().newTabButton();
    }

    return nullptr;
}

AppHeader* MainWindow::menuButton() const
{
    if (!m_titleBar->isHidden()) {
        return m_titleBar->menuButton();
    }

    if (sidebarVisible() && !m_sidebar->header()->isHidden()) {
        return m_sidebar->header();
    }

    return nullptr;
}

} // namespace matute::client
