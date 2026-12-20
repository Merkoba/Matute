// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/settings_store.h"

#include "common/logging.h"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTimer>

namespace matute::client {

namespace {

// Editors save in several steps (write, rename, chmod); wait for the last.
constexpr int kReloadDelayMs = 150;

} // namespace

SettingsStore::SettingsStore(QString path, QObject* parent)
    : QObject(parent)
    , m_path(std::move(path))
    , m_watcher(new QFileSystemWatcher(this))
    , m_reloadTimer(new QTimer(this))
{
    m_reloadTimer->setSingleShot(true);
    m_reloadTimer->setInterval(kReloadDelayMs);
    connect(m_reloadTimer, &QTimer::timeout, this, &SettingsStore::load);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, m_reloadTimer, qOverload<>(&QTimer::start));
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, m_reloadTimer, qOverload<>(&QTimer::start));
}

SettingsStore::~SettingsStore() = default;

void SettingsStore::load()
{
    watch();
    const auto text = config::readConfigText(m_path);

    if (!text) {
        qCWarning(lcUi) << "settings:" << text.error();
        m_readError = text.error();
        m_rejected = true;
        Q_EMIT fileReloaded();
        return;
    }

    // Directory events for other files, or an editor's swap file, change nothing.
    if (m_loaded && m_readError.isEmpty() && *text == m_text) {
        return;
    }

    m_loaded = true;
    m_readError.clear();
    apply(*text);
}

std::expected<void, QString> SettingsStore::save(const QString& text)
{
    if (config::parseSettings(text).hasErrors()) {
        return std::unexpected(QStringLiteral("the settings have errors"));
    }

    // A file that can't be read (over the size limit, no permission) was
    // never seen: every edit is made to m_text, which isn't what it holds
    // (empty at startup), and writing would replace the user's settings
    // with that. Read now, not only at the last load: it may have become
    // unreadable since.
    if (const auto current = config::readConfigText(m_path); !current) {
        m_readError = current.error();
        return std::unexpected(QStringLiteral("%1; fix that first, the file is left as it is").arg(current.error()));
    }

    auto written = config::writeConfigText(m_path, text);

    if (!written) {
        return written;
    }

    // Applied now; the watcher's reload then finds the same text.
    m_readError.clear();
    m_loaded = true;
    apply(text);
    watch();
    return {};
}

void SettingsStore::apply(const QString& text)
{
    m_text = text;
    m_result = config::parseSettings(text);
    m_rejected = m_result.hasErrors();

    if (m_rejected) {
        qCWarning(lcUi) << "settings:" << m_path << "has errors; keeping the previous settings";
    } else if (m_result.settings != m_settings) {
        m_settings = m_result.settings;
        Q_EMIT settingsChanged(m_settings);
    }

    Q_EMIT fileReloaded();
}

void SettingsStore::watch()
{
    const QString directory = QFileInfo(m_path).absolutePath();

    // Created (empty) so it can be watched for a config.toml appearing.
    QDir().mkpath(directory);

    if (!m_watcher->directories().contains(directory)) {
        m_watcher->addPath(directory);
    }

    if (QFileInfo::exists(m_path) && !m_watcher->files().contains(m_path)) {
        m_watcher->addPath(m_path);
    }
}

} // namespace matute::client
