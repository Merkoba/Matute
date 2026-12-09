// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/main_window.h"

#include "client/terminal_view.h"
#include "client/theme.h"
#include "common/logging.h"

#include <QCloseEvent>
#include <QPainter>
#include <QSettings>
#include <QVBoxLayout>

#include <algorithm>

namespace matute::client {

namespace {

constexpr QSize kDefaultSize(1100, 700);

const QString kSizeKey = QStringLiteral("window/size");
const QString kMaximizedKey = QStringLiteral("window/maximized");

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QWidget(parent)
    , m_daemon(new DaemonClient(this))
    , m_view(new TerminalView(*m_daemon, this))
{
    setWindowTitle(QStringLiteral("Matute"));
    setAutoFillBackground(false);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view);
    m_view->hide();
    restoreSettings();

    connect(m_daemon, &DaemonClient::stateChanged, this, &MainWindow::updateVisibility);

    connect(m_daemon, &DaemonClient::attached, this, [this](const protocol::Layout& attachedLayout) {
        applyLayout(attachedLayout);

        // The daemon may have kept another size while we were away.
        m_view->resendSize();
    });

    connect(m_daemon, &DaemonClient::layoutChanged, this, &MainWindow::applyLayout);
    connect(m_daemon, &DaemonClient::screenUpdate, m_view, &TerminalView::applyUpdate);
}

MainWindow::~MainWindow() = default;

void MainWindow::start()
{
    m_daemon->start();
}

void MainWindow::restoreSettings()
{
    const QSettings settings;
    const QSize size = settings.value(kSizeKey, kDefaultSize).toSize();
    resize(size.isValid() ? size : kDefaultSize);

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
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    saveSettings();
    event->accept();
}

QString MainWindow::statusText() const
{
    switch (m_daemon->state()) {
    case DaemonClient::State::Attached:
        return {};
    case DaemonClient::State::Connecting:
    case DaemonClient::State::Attaching:
        return QStringLiteral("Connecting…");
    case DaemonClient::State::StartingDaemon:
        return QStringLiteral("Starting the Matute daemon…");
    case DaemonClient::State::Disconnected:
        return QStringLiteral("Disconnected from the Matute daemon — reconnecting…");
    case DaemonClient::State::TakenOver:
        return QStringLiteral("Another Matute window took over this session.");
    case DaemonClient::State::Incompatible:
        return m_daemon->detail();
    }

    return {};
}

void MainWindow::applyLayout(const protocol::Layout& layout)
{
    m_layout = layout;

    const auto active = std::ranges::find_if(layout.tabs, [&layout](const protocol::TabLayout& tab) {
        return tab.id == layout.activeTab;
    });

    m_view->setPane(active == layout.tabs.end() ? 0 : active->focusedPane);
    updateVisibility();
}

void MainWindow::updateVisibility()
{
    const bool showTerminal = m_daemon->state() == DaemonClient::State::Attached && m_view->pane() != 0;
    m_view->setVisible(showTerminal);

    if (showTerminal) {
        m_view->setFocus();
    }

    update();
}

void MainWindow::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.fillRect(rect(), theme::color(theme::kBgTerminal));
    const QString text = statusText();

    if (!text.isEmpty()) {
        painter.setPen(theme::color(theme::kTextMuted));
        painter.drawText(rect().adjusted(32, 32, -32, -32), Qt::AlignCenter | Qt::TextWordWrap, text);
    }
}

} // namespace matute::client
