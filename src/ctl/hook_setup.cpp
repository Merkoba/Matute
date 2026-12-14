// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "ctl/hook_setup.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>

namespace matute::ctl {

namespace {

// Settings files are small; anything bigger is not one.
constexpr qint64 kMaxSettingsSize = qint64{16} * 1024 * 1024;

std::expected<QByteArray, QString> readFile(const QString& path)
{
    QFile file(path);

    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(QStringLiteral("cannot read %1: %2").arg(path, file.errorString()));
    }

    if (file.size() > kMaxSettingsSize) {
        return std::unexpected(QStringLiteral("%1 is too large for a settings file").arg(path));
    }

    return file.readAll();
}

QString joinEvents(const std::vector<HookChange>& changes, HookChange::Kind kind)
{
    QStringList events;

    for (const HookChange& change : changes) {
        if (change.kind == kind) {
            events.append(change.event);
        }
    }

    return events.join(QStringLiteral(", "));
}

} // namespace

QString defaultClaudeSettingsPath()
{
    const QString configDir = qEnvironmentVariable("CLAUDE_CONFIG_DIR");
    const QString base = configDir.isEmpty() ? QDir::home().filePath(QStringLiteral(".claude")) : configDir;
    return QDir(base).filePath(QStringLiteral("settings.json"));
}

QString invokedExecutablePath(const QString& argv0, const QString& fallback)
{
    QString candidate;

    if (argv0.contains(QLatin1Char('/'))) {
        candidate = QDir::cleanPath(QFileInfo(argv0).absoluteFilePath());
    } else if (!argv0.isEmpty()) {
        candidate = QStandardPaths::findExecutable(argv0);
    }

    const QFileInfo info(candidate);
    return !candidate.isEmpty() && info.isFile() && info.isExecutable() ? candidate : fallback;
}

std::expected<HookPlan, QString> planClaudeHooks(HookAction action, const QString& settingsPath, const QString& matutectlPath)
{
    HookPlan plan;
    plan.action = action;
    plan.settingsPath = settingsPath;
    plan.command = action == HookAction::Install ? claudeHookCommand(matutectlPath) : QString();

    // Write through symlinks (dotfile managers link settings.json elsewhere).
    const QFileInfo info(settingsPath);
    plan.fileExists = info.exists();
    plan.writePath = plan.fileExists ? info.canonicalFilePath() : QFileInfo(settingsPath).absoluteFilePath();

    if (info.isSymLink() && !plan.fileExists) {
        return std::unexpected(QStringLiteral("%1 is a broken symbolic link").arg(settingsPath));
    }

    if (plan.fileExists) {
        auto contents = readFile(plan.writePath);

        if (!contents) {
            return std::unexpected(contents.error());
        }

        plan.original = std::move(*contents);
    }

    // A missing or blank file is an empty settings object.
    json::Value settings{json::Object{}};

    if (!plan.original.trimmed().isEmpty()) {
        auto parsed = json::parse(plan.original);

        if (!parsed) {
            return std::unexpected(QStringLiteral("%1 is not valid JSON (line %2: %3); nothing was changed")
                                       .arg(settingsPath)
                                       .arg(parsed.error().line)
                                       .arg(parsed.error().message));
        }

        settings = std::move(*parsed);
    }

    auto edit = action == HookAction::Install ? installClaudeHooks(std::move(settings), plan.command)
                                              : uninstallClaudeHooks(std::move(settings));

    if (!edit) {
        return std::unexpected(edit.error() + QStringLiteral("; nothing was changed"));
    }

    plan.changes = std::move(edit->changes);
    plan.updated = json::serialize(edit->settings);
    return plan;
}

std::expected<HookResult, QString> applyClaudeHooks(const HookPlan& plan, const QDateTime& now)
{
    HookResult result;

    if (!plan.hasChanges()) {
        return result;
    }

    // Someone (usually Claude Code itself) wrote the file in the meantime:
    // writing our version would undo that.
    const bool existsNow = QFileInfo::exists(plan.writePath);

    if (existsNow != plan.fileExists) {
        return std::unexpected(QStringLiteral("%1 changed while waiting; nothing was changed, try again").arg(plan.settingsPath));
    }

    QFile::Permissions permissions = QFile::ReadOwner | QFile::WriteOwner;

    if (plan.fileExists) {
        auto current = readFile(plan.writePath);

        if (!current) {
            return std::unexpected(current.error());
        }

        if (*current != plan.original) {
            return std::unexpected(QStringLiteral("%1 changed while waiting; nothing was changed, try again").arg(plan.settingsPath));
        }

        permissions = QFile::permissions(plan.writePath);

        // Backup: never overwrite an earlier one.
        const QString stem = plan.writePath + QStringLiteral(".matute-backup-") + now.toString(QStringLiteral("yyyyMMdd-HHmmss"));
        QString backup = stem;

        for (int n = 2; QFileInfo::exists(backup) || QFileInfo(backup).isSymLink(); ++n) {
            backup = stem + QLatin1Char('-') + QString::number(n);
        }

        QFile file(backup);

        // Created with the original's mode: settings can hold secrets (env),
        // so the copy must never be readable by others, not even briefly.
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly, permissions) || file.write(plan.original) != plan.original.size()
            || !file.flush()) {
            return std::unexpected(QStringLiteral("cannot write the backup %1: %2; nothing was changed").arg(backup, file.errorString()));
        }

        file.close();
        result.backupPath = backup;
    } else if (!QDir().mkpath(QFileInfo(plan.writePath).absolutePath())) {
        return std::unexpected(QStringLiteral("cannot create the directory of %1").arg(plan.writePath));
    }

    QSaveFile file(plan.writePath);

    // QSaveFile writes a temporary file in the same directory and renames it
    // over the target on commit(); a read-only target fails here or there.
    if (!file.open(QIODevice::WriteOnly)) {
        return std::unexpected(QStringLiteral("cannot write %1: %2").arg(plan.writePath, file.errorString()));
    }

    file.setPermissions(permissions);
    file.write(plan.updated);

    if (!file.commit()) {
        return std::unexpected(QStringLiteral("cannot write %1: %2").arg(plan.writePath, file.errorString()));
    }

    return result;
}

QStringList describeHookChanges(const HookPlan& plan)
{
    QStringList lines;
    const QString added = joinEvents(plan.changes, HookChange::Kind::Added);
    const QString updated = joinEvents(plan.changes, HookChange::Kind::Updated);
    const QString removed = joinEvents(plan.changes, HookChange::Kind::Removed);

    if (!added.isEmpty()) {
        lines.append(QStringLiteral("Add Matute's hook to: ") + added);
    }

    if (!updated.isEmpty()) {
        lines.append(QStringLiteral("Update Matute's hook (new matutectl path) in: ") + updated);
    }

    if (!removed.isEmpty()) {
        lines.append(QStringLiteral("Remove Matute's hook from: ") + removed);
    }

    return lines;
}

bool claudeHooksInstalled(const QString& settingsPath)
{
    if (!QFileInfo::exists(settingsPath)) {
        return false;
    }

    const auto plan = planClaudeHooks(HookAction::Uninstall, settingsPath, QString());
    return plan.has_value() && plan->hasChanges();
}

} // namespace matute::ctl
