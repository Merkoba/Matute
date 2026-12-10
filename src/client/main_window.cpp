// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/main_window.h"

#include "client/sidebar.h"
#include "client/splitter.h"
#include "client/terminal_area.h"
#include "client/theme.h"
#include "client/window_frame.h"
#include "common/logging.h"

#include <QClipboard>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QSettings>

#include <algorithm>

namespace matute::client {

namespace method = protocol::method;

namespace {

constexpr QSize kDefaultSize(1100, 700);

const QString kSizeKey = QStringLiteral("window/size");
const QString kMaximizedKey = QStringLiteral("window/maximized");
const QString kSidebarWidthKey = QStringLiteral("sidebar/width");
const QString kSidebarVisibleKey = QStringLiteral("sidebar/visible");

protocol::PaneId paneOf(const QJsonObject& meta)
{
    return static_cast<protocol::PaneId>(meta.value(QLatin1String("pane")).toInteger());
}

QJsonObject paneParams(protocol::PaneId pane)
{
    return {{QStringLiteral("pane"), static_cast<qint64>(pane)}};
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QWidget(parent)
    , m_daemon(new DaemonClient(this))
    , m_splitter(new Splitter(Qt::Horizontal, Splitter::LinePlacement::Start, this))
    , m_sidebar(new Sidebar(m_splitter))
    , m_area(new TerminalArea(*m_daemon, m_splitter))
    , m_frame(new WindowFrame(this))
{
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowTitle(QStringLiteral("Matute"));
    setFocusPolicy(Qt::StrongFocus);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_splitter);
    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(m_area);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);

    // The grips go over everything else.
    m_frame->raiseGrips();
    restoreSettings();
    m_area->setStatusText(statusText());

    connect(m_splitter, &Splitter::dragFinished, this, [this] {
        m_sidebarWidth = m_sidebar->width();
    });

    connect(m_sidebar, &Sidebar::newTabClicked, this, [this] {
        runAction(Action::NewTab);
    });

    connect(m_sidebar, &Sidebar::splitRightClicked, this, [this] {
        runAction(Action::SplitRight);
    });

    connect(m_sidebar, &Sidebar::splitDownClicked, this, [this] {
        runAction(Action::SplitDown);
    });

    connect(m_area, &TerminalArea::actionRequested, this, &MainWindow::runAction);
    connect(m_daemon, &DaemonClient::stateChanged, this, &MainWindow::onStateChanged);

    connect(m_daemon, &DaemonClient::attached, this, [this](const protocol::Layout& attachedLayout, const QList<QJsonObject>& panes) {
        m_titles.clear();

        for (const QJsonObject& meta : panes) {
            m_titles[paneOf(meta)] = meta.value(QLatin1String("title")).toString();
        }

        applyLayout(attachedLayout);

        // The daemon may have kept other sizes while we were away.
        m_area->resendSizes();
    });

    connect(m_daemon, &DaemonClient::layoutChanged, this, &MainWindow::applyLayout);
    connect(m_daemon, &DaemonClient::screenUpdate, m_area, &TerminalArea::applyUpdate);

    connect(m_daemon, &DaemonClient::paneMeta, this, [this](const QJsonObject& meta) {
        m_titles[paneOf(meta)] = meta.value(QLatin1String("title")).toString();
        updateTitle();
    });

    // OSC 52: a program in a pane set the clipboard (reads are always denied).
    connect(m_daemon, &DaemonClient::paneClipboard, this, [](protocol::PaneId /*pane*/, bool primary, const QString& text) {
        QClipboard* clipboard = QGuiApplication::clipboard();

        if (!primary || clipboard->supportsSelection()) {
            clipboard->setText(text, primary ? QClipboard::Selection : QClipboard::Clipboard);
        }
    });
}

MainWindow::~MainWindow() = default;

void MainWindow::start()
{
    m_daemon->start();
}

void MainWindow::preview(const protocol::Layout& layout, const QList<QJsonObject>& panes)
{
    m_preview = true;
    m_area->setStatusText({});

    for (const QJsonObject& meta : panes) {
        m_titles[paneOf(meta)] = meta.value(QLatin1String("title")).toString();
    }

    applyLayout(layout);
}

void MainWindow::runAction(Action action)
{
    const protocol::PaneId pane = m_area->focusedPane();

    switch (action) {
    case Action::NewTab:
        m_daemon->request(method::kTabCreate, pane != 0 ? QJsonObject{{QStringLiteral("cwd_from_pane"), static_cast<qint64>(pane)}} : QJsonObject{});
        break;
    case Action::ClosePane:
        if (pane != 0) {
            m_daemon->request(method::kPaneClose, paneParams(pane));
        }

        break;
    case Action::SplitRight:
    case Action::SplitDown:
        if (pane != 0) {
            QJsonObject params = paneParams(pane);
            params.insert(QStringLiteral("direction"), action == Action::SplitRight ? QStringLiteral("right") : QStringLiteral("down"));
            m_daemon->request(method::kPaneSplit, params);
        }

        break;
    case Action::PreviousTab:
        cycleTab(-1);
        break;
    case Action::NextTab:
        cycleTab(1);
        break;
    case Action::ToggleSidebar:
        setSidebarVisible(!sidebarVisible());
        break;
    case Action::FocusLeft:
    case Action::FocusRight:
    case Action::FocusUp:
    case Action::FocusDown:
    case Action::MainMenu:
    case Action::Copy:
    case Action::Paste:
        break;
    }
}

void MainWindow::cycleTab(int step)
{
    const auto& tabs = m_layout.tabs;

    if (tabs.size() < 2) {
        return;
    }

    const auto current = std::ranges::find(tabs, m_layout.activeTab, &protocol::TabLayout::id);
    const auto count = static_cast<std::ptrdiff_t>(tabs.size());
    const std::ptrdiff_t index = current == tabs.end() ? 0 : std::distance(tabs.begin(), current);
    const std::ptrdiff_t next = (((index + step) % count) + count) % count;
    m_daemon->request(method::kTabActivate, {{QStringLiteral("tab"), static_cast<qint64>(tabs.at(static_cast<std::size_t>(next)).id)}});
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

    QWidget::keyPressEvent(event);
}

bool MainWindow::event(QEvent* event)
{
    // Bound keys must not be eaten by any Qt shortcut first.
    const auto* key = event->type() == QEvent::ShortcutOverride ? dynamic_cast<QKeyEvent*>(event) : nullptr;

    if (key != nullptr && actionForKey(*key)) {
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
        return QStringLiteral("Connecting…");
    case DaemonClient::State::StartingDaemon:
        return m_daemon->detail().isEmpty() ? QStringLiteral("Starting the Matute daemon…") : m_daemon->detail();
    case DaemonClient::State::Disconnected:
        return QStringLiteral("Disconnected from the Matute daemon — reconnecting…");
    case DaemonClient::State::TakenOver:
        return QStringLiteral("Another Matute window took over this session.");
    case DaemonClient::State::Incompatible:
        return m_daemon->detail();
    }

    return {};
}

void MainWindow::onStateChanged()
{
    m_area->setStatusText(statusText());
    m_area->focusTerminal();
}

void MainWindow::applyLayout(const protocol::Layout& layout)
{
    m_layout = layout;
    m_area->applyLayout(layout);
    m_area->focusTerminal();
    updateTitle();
}

void MainWindow::updateTitle()
{
    const auto found = m_titles.find(m_area->focusedPane());
    const QString title = found == m_titles.end() ? QString() : found->second;
    setWindowTitle(title.isEmpty() ? QStringLiteral("Matute") : QStringLiteral("%1 — Matute").arg(title));
}

} // namespace matute::client
