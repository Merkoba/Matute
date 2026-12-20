// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/config_file.h"
#include "config/settings.h"

#include <QObject>
#include <QString>

#include <expected>

class QFileSystemWatcher;
class QTimer;

namespace matute::client {

// The user's settings file as the GUI sees it: loads config.toml, keeps the
// last valid settings, and reloads when the file changes on disk (any
// editor). A file with errors is not applied: the previous settings (or the
// defaults at startup) stay, and problems() says why. Warnings (unknown
// keys) don't stop a file from applying; those lines are just ignored.
class SettingsStore : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SettingsStore)

public:
    explicit SettingsStore(QString path, QObject* parent = nullptr);
    ~SettingsStore() override;

    [[nodiscard]] const QString& path() const { return m_path; }

    // The settings in effect.
    [[nodiscard]] const config::Settings& settings() const { return m_settings; }

    // The file's text as last read (empty if there is no file).
    [[nodiscard]] const QString& text() const { return m_text; }

    // Diagnostics of the last read, and whether it was rejected for errors
    // (or couldn't be read at all: readError()).
    [[nodiscard]] const config::ParseResult& lastResult() const { return m_result; }
    [[nodiscard]] bool rejected() const { return m_rejected; }
    [[nodiscard]] const QString& readError() const { return m_readError; }

    // Reads the file and applies it if it has no errors. Starts watching it.
    void load();

    // Writes text (refused if it has errors, or if the file on disk can't be
    // read: it would be replaced unseen) and applies it at once.
    std::expected<void, QString> save(const QString& text);

Q_SIGNALS:
    // New settings took effect.
    void settingsChanged(const matute::config::Settings& settings);

    // The file was read again (by load(), a save or a change on disk); its
    // text, problems or rejection may differ.
    void fileReloaded();

private:
    void apply(const QString& text);

    // Watches the directory (editors replace files) and the file itself.
    void watch();

    QString m_path;
    config::Settings m_settings;
    QString m_text;
    config::ParseResult m_result;
    bool m_rejected = false;
    bool m_loaded = false;
    QString m_readError;
    QFileSystemWatcher* m_watcher;

    // Bursts of change events (write + rename) become one reload.
    QTimer* m_reloadTimer;
};

} // namespace matute::client
