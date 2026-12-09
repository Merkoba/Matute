// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/main_window.h"

#include "client/theme.h"
#include "common/logging.h"

#include <QCloseEvent>
#include <QPainter>
#include <QSettings>

namespace matute::client {

namespace {

constexpr QSize kDefaultSize(1100, 700);

const QString kSizeKey = QStringLiteral("window/size");
const QString kMaximizedKey = QStringLiteral("window/maximized");

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QWidget(parent)
    , m_daemon(new DaemonClient(this))
{
    setWindowTitle(QStringLiteral("Matute"));
    setAutoFillBackground(false);
    restoreSettings();

    connect(m_daemon, &DaemonClient::stateChanged, this, [this] {
        update();
    });

    connect(m_daemon, &DaemonClient::attached, this, [this](const protocol::Layout& layout) {
        applyLayout(layout);
    });

    connect(m_daemon, &DaemonClient::layoutChanged, this, &MainWindow::applyLayout);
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
