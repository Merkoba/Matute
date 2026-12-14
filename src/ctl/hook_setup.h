// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "ctl/hooks.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <expected>
#include <vector>

namespace matute::ctl {

// Installing or removing Claude Code hooks in a settings file: the file side
// of hooks.h, shared by `matutectl install-hooks` and the GUI menu. A plan is
// computed first (nothing written), shown to the user, then applied.

enum class HookAction {
    Install,
    Uninstall,
};

struct HookPlan {
    HookAction action = HookAction::Install;

    // The path as given, and the file actually written (symlinks followed).
    QString settingsPath;
    QString writePath;

    // The handler command (install only).
    QString command;

    bool fileExists = false;
    QByteArray original;
    QByteArray updated;
    std::vector<HookChange> changes;

    [[nodiscard]] bool hasChanges() const { return !changes.empty(); }
};

struct HookResult {
    // The backup of the previous file, empty if there was no file.
    QString backupPath;
};

// $CLAUDE_CONFIG_DIR/settings.json, else ~/.claude/settings.json (the same
// rule Claude Code uses for the user settings file).
QString defaultClaudeSettingsPath();

// The absolute path matutectl was started as, symlinks not resolved, so the
// hook survives package upgrades (e.g. /etc/profiles/per-user/me/bin/matutectl
// rather than a /nix/store path): argv0 made absolute if it contains a slash,
// else looked up in $PATH; fallback is the resolved executable path.
QString invokedExecutablePath(const QString& argv0, const QString& fallback);

// Reads and parses the settings file (a missing or empty file counts as {})
// and computes the edit. Fails on unreadable files and invalid JSON or an
// unexpected structure, which are never overwritten.
std::expected<HookPlan, QString> planClaudeHooks(HookAction action, const QString& settingsPath, const QString& matutectlPath);

// Writes a plan: refuses if the file changed since it was read (Claude Code
// writes this file too), backs up the original next to it as
// settings.json.matute-backup-<yyyyMMdd-HHmmss>, then replaces it atomically
// (temp file + rename) keeping its permissions. A plan without changes
// writes nothing.
std::expected<HookResult, QString> applyClaudeHooks(const HookPlan& plan, const QDateTime& now = QDateTime::currentDateTime());

// Human-readable summary of a plan's changes, one line per event group, e.g.
// "Add Matute's hook to: SessionStart, Stop, …".
QStringList describeHookChanges(const HookPlan& plan);

// True if settingsPath currently contains any Matute Claude Code hook.
bool claudeHooksInstalled(const QString& settingsPath = defaultClaudeSettingsPath());

} // namespace matute::ctl
