// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "daemon/session_store.h"

#include "common/logging.h"
#include "daemon/session.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

#include <utility>

namespace matute::daemon {

namespace {

// How long after a change the file is written; changes in between share
// the write.
constexpr int kWriteDelayMs = 1000;

// The same after a pane's process ended, counted from the last such exit.
// Longer, so that shells dying one after another at system shutdown don't
// get saved as closed tabs before the daemon's own SIGTERM arrives.
constexpr int kExitWriteDelayMs = 3000;

// Far more than the largest session (1024 tabs) serializes to.
constexpr qint64 kMaxSessionFileBytes = qint64{64} * 1024 * 1024;

// Longest tab name kept.
constexpr qsizetype kMaxTabName = 4096;

// How often the history of panes that printed is written again. Terminal
// text changes all the time; this bounds what a crash can lose.
constexpr int kHistoryIntervalMs = 30'000;

// Far more than kSavedHistoryRows rows of text with their colors take.
constexpr qint64 kMaxHistoryFileBytes = qint64{8} * 1024 * 1024;

// Writes a file only its owner can read, replacing it atomically.
bool writePrivateFile(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);

    return file.open(QIODevice::WriteOnly)
        && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(bytes) == bytes.size()
        && file.commit();
}

} // namespace

QString historyFileName(protocol::PaneId pane)
{
    return QStringLiteral("pane-%1.vt").arg(pane);
}

bool isHistoryFileName(const QString& name)
{
    static const QRegularExpression pattern(QStringLiteral("\\Apane-[0-9]{1,20}\\.vt\\z"));
    return pattern.match(name).hasMatch();
}

QByteArray serializeSession(const SavedSession& session)
{
    QJsonArray tabs;

    for (const SavedTab& tab : session.tabs) {
        QJsonObject object{{QStringLiteral("layout"), protocol::toJson(tab.layout)}};

        if (!tab.name.isEmpty()) {
            object.insert(QStringLiteral("name"), tab.name);
        }

        if (!tab.color.isEmpty()) {
            object.insert(QStringLiteral("color"), tab.color);
        }

        if (!tab.icon.isEmpty()) {
            object.insert(QStringLiteral("icon"), tab.icon);
        }

        if (!tab.background.isEmpty()) {
            object.insert(QStringLiteral("background"), tab.background);
        }

        if (!tab.history.isEmpty()) {
            object.insert(QStringLiteral("history"), QJsonArray::fromStringList(tab.history));
        }

        if (tab.subtab) {
            object.insert(QStringLiteral("subtab"), true);
        }

        if (tab.collapsed) {
            object.insert(QStringLiteral("collapsed"), true);
        }

        tabs.append(object);
    }

    const QJsonObject root{
        {QStringLiteral("version"), kSessionFileVersion},
        {QStringLiteral("active_tab"), static_cast<qint64>(session.activeTab)},
        {QStringLiteral("tabs"), tabs},
    };

    // Indented: the file is meant to be readable (and fixable) by hand.
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

std::expected<SavedSession, QString> parseSession(const QByteArray& bytes)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &error);

    if (!document.isObject()) {
        return std::unexpected(error.error != QJsonParseError::NoError ? error.errorString() : QStringLiteral("not a JSON object"));
    }

    const QJsonObject root = document.object();
    const int version = root.value(QLatin1String("version")).toInt(0);

    if (version < 1) {
        return std::unexpected(QStringLiteral("no 'version'"));
    }

    if (version > kSessionFileVersion) {
        return std::unexpected(QStringLiteral("written by a newer Matute (format %1, this one reads %2)").arg(version).arg(kSessionFileVersion));
    }

    const QJsonValue tabsValue = root.value(QLatin1String("tabs"));

    if (!tabsValue.isArray()) {
        return std::unexpected(QStringLiteral("no 'tabs' list"));
    }

    const QJsonArray tabs = tabsValue.toArray();

    if (tabs.size() > protocol::kMaxLayoutTabs) {
        return std::unexpected(QStringLiteral("too many tabs"));
    }

    const qint64 active = root.value(QLatin1String("active_tab")).toInteger(0);
    SavedSession out;

    // The tab the next subtabs belong to was skipped (or the file starts
    // with a subtab): the first of them stands in for it.
    bool headless = true;

    for (qsizetype i = 0; i < tabs.size(); ++i) {
        const QJsonObject object = tabs.at(i).toObject();
        const QJsonValue name = object.value(QLatin1String("name"));
        auto layout = protocol::layoutTemplateFromJson(object.value(QLatin1String("layout")).toObject(), protocol::kSavedTabLimits);
        const bool subtab = object.value(QLatin1String("subtab")).toBool() && !headless;

        if (!layout || !(name.isUndefined() || name.isString()) || name.toString().size() > kMaxTabName) {
            qCWarning(lcDaemon) << "session file: skipping tab" << i << (layout ? QStringLiteral("invalid name") : layout.error());
            out.skippedTabs += 1;
            headless = headless || !subtab;
            continue;
        }

        headless = false;

        // Indexes shift when a tab before the active one was skipped.
        if (i == active) {
            out.activeTab = out.tabs.size();
        }

        // History is a nicety: names that aren't ours are left out, the tab stays.
        QStringList history;
        const QJsonArray names = object.value(QLatin1String("history")).toArray();

        for (qsizetype pane = 0; pane < names.size() && pane < protocol::kSavedTabLimits.panes; ++pane) {
            const QString file = names.at(pane).toString();
            history.append(isHistoryFileName(file) ? file : QString());
        }

        // A color is a nicety too: an unknown one leaves the tab automatic.
        const QString color = object.value(QLatin1String("color")).toString();
        const QString icon = object.value(QLatin1String("icon")).toString();
        const QString background = object.value(QLatin1String("background")).toString();

        out.tabs.push_back(SavedTab{
            .name = name.toString(),
            .color = protocol::isTabColor(color) ? color : QString(),
            .icon = protocol::isTabIcon(icon) ? icon : QString(),
            .background = protocol::isTabBackground(background) ? background : QString(),
            .layout = std::move(*layout),
            .history = history,
            .subtab = subtab,
            .collapsed = !subtab && object.value(QLatin1String("collapsed")).toBool(),
        });
    }

    // A group whose subtabs were all skipped is a tab alone, with nothing to fold.
    for (std::size_t i = 0; i < out.tabs.size(); ++i) {
        const bool grouped = i + 1 < out.tabs.size() && out.tabs[i + 1].subtab;
        out.tabs[i].collapsed = out.tabs[i].collapsed && grouped;
    }

    return out;
}

SessionStore::SessionStore(Session& session, QString path, QObject* parent)
    : QObject(parent)
    , m_session(session)
    , m_path(std::move(path))
{
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &SessionStore::write);

    // Names, splits, ratios, focus and tab order all arrive as layout
    // changes; a pane's directory as a meta change.
    connect(&m_session, &Session::layoutChanged, this, &SessionStore::scheduleWrite);
    connect(&m_session, &Session::paneMetaChanged, this, &SessionStore::scheduleWrite);
    connect(&m_session, &Session::paneExited, this, &SessionStore::onPaneExited);

    m_historyTimer.setInterval(kHistoryIntervalMs);

    connect(&m_historyTimer, &QTimer::timeout, this, [this] {
        writeHistory();
    });

    connect(&m_session, &Session::paneOutput, this, [this](protocol::PaneId pane) {
        if (m_history) {
            m_unsaved.insert(pane);
        }
    });

    // Its file stays until the session file stops listing the pane (see
    // pruneHistory()): when the system goes down, shells die moments before
    // the daemon does, and those are the panes a restore brings back.
    connect(&m_session, &Session::paneRemoved, this, [this](protocol::PaneId pane) {
        m_unsaved.erase(pane);
    });
}

SessionStore::~SessionStore() = default;

void SessionStore::setEnabled(bool enabled)
{
    if (m_enabled == enabled || m_finished) {
        return;
    }

    m_enabled = enabled;
    qCInfo(lcDaemon) << "session file" << m_path << (enabled ? "on" : "off");

    if (enabled) {
        scheduleWrite();
    } else {
        m_timer.stop();
        m_paneExited = false;
    }
}

void SessionStore::setHistoryEnabled(bool enabled)
{
    if (m_finished) {
        return;
    }

    // Also when it was off already: files of an earlier run must go.
    if (!enabled) {
        m_history = false;
        m_historyTimer.stop();
        m_unsaved.clear();
        removeHistory();
        scheduleWrite();
        return;
    }

    if (m_history) {
        return;
    }

    m_history = true;
    m_historyTimer.start();

    // Every pane is new to the disk.
    for (const Pane* pane : m_session.panes()) {
        m_unsaved.insert(pane->id());
    }

    scheduleWrite();
}

QString SessionStore::historyDirectory() const
{
    return QFileInfo(m_path).absolutePath() + QStringLiteral("/scrollback");
}

std::optional<SavedHistory> SessionStore::loadHistory(const QString& name) const
{
    if (!isHistoryFileName(name)) {
        return std::nullopt;
    }

    QFile file(historyDirectory() + QLatin1Char('/') + name);

    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxHistoryFileBytes) {
        return std::nullopt;
    }

    const QString saved = QFileInfo(file).lastModified().toString(QStringLiteral("MMM d, HH:mm"));

    return SavedHistory{
        .text = file.readAll(),
        .note = QStringLiteral("Restored history, saved %1. Nothing above this line is running.").arg(saved),
    };
}

void SessionStore::writeHistory(HistoryScope scope)
{
    if (!m_enabled || !m_history || m_finished || m_unsaved.empty()) {
        return;
    }

    for (const protocol::PaneId id : std::set(m_unsaved)) {
        if (scope == HistoryScope::New && m_onDisk.contains(id)) {
            continue;
        }

        m_unsaved.erase(id);
        writePaneHistory(id);
    }
}

bool SessionStore::writePaneHistory(protocol::PaneId id)
{
    Pane* pane = m_session.pane(id);

    if (pane == nullptr) {
        return false;
    }

    const QByteArray text = pane->terminal().historyText(kSavedHistoryRows);

    // Empty: a full-screen program is up. The file from before it started
    // is the history to keep.
    if (text.isEmpty()) {
        return false;
    }

    // Terminal text can hold anything typed or printed: the user's eyes only.
    // Made with its mode rather than chmod-ed after, and chmod-ed still for
    // a directory an earlier version made.
    const QString directory = historyDirectory();
    constexpr auto kOwnerOnly = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QDir().mkdir(directory, kOwnerOnly);
    QFile::setPermissions(directory, kOwnerOnly);

    if (!writePrivateFile(directory + QLatin1Char('/') + historyFileName(id), text)) {
        qCWarning(lcDaemon) << "cannot write the history of pane" << id << "in" << directory;
        return false;
    }

    m_onDisk.insert(id);
    return true;
}

void SessionStore::pruneHistory()
{
    QDir directory(historyDirectory());

    for (const QString& name : directory.entryList(QDir::Files)) {
        if (!isHistoryFileName(name)) {
            continue;
        }

        // "pane-<id>.vt"
        const protocol::PaneId id = name.sliced(5, name.size() - 8).toULongLong();

        // Also a file this daemon didn't write for a pane it has: a leftover
        // of an earlier daemon's pane with the same id, never this pane's text.
        if (m_session.pane(id) == nullptr || !m_onDisk.contains(id)) {
            directory.remove(name);
            m_onDisk.erase(id);
        }
    }
}

void SessionStore::removeHistory()
{
    QDir directory(historyDirectory());

    for (const QString& name : directory.entryList(QDir::Files)) {
        if (isHistoryFileName(name)) {
            directory.remove(name);
        }
    }

    // Only if nothing else is in it.
    directory.rmdir(directory.absolutePath());

    m_onDisk.clear();
}

void SessionStore::restoreOnce()
{
    if (!m_enabled || m_restoreDone || m_finished) {
        return;
    }

    m_restoreDone = true;
    QFile file(m_path);

    if (!file.exists()) {
        return;
    }

    // Unreadable (permissions, a directory in its place): the next write
    // would replace it unseen, so it is set aside like a broken one.
    if (!file.open(QIODevice::ReadOnly)) {
        qCWarning(lcDaemon) << "cannot read the session file" << m_path << file.errorString();
        keepAside();
        return;
    }

    const QByteArray bytes = file.read(kMaxSessionFileBytes + 1);
    file.close();
    std::expected<SavedSession, QString> saved = std::unexpected(QStringLiteral("too large"));

    if (bytes.size() <= kMaxSessionFileBytes) {
        saved = parseSession(bytes);
    }

    if (!saved) {
        qCWarning(lcDaemon) << "the session file" << m_path << "is unusable:" << saved.error();
        keepAside();
        return;
    }

    HistoryLoader history;

    if (m_history) {
        history = [this](const QString& name) {
            return loadHistory(name);
        };
    }

    const std::size_t restored = m_session.restore(*saved, history);

    // The files are named after the old daemon's panes; the new panes have
    // other ids and get their own files at the next write.
    removeHistory();

    for (const Pane* pane : m_session.panes()) {
        m_unsaved.insert(pane->id());
    }

    qCInfo(lcDaemon) << "restored" << restored << "of" << saved->tabs.size() + saved->skippedTabs << "saved tabs from" << m_path;

    // Something was lost on the way: the next write drops it from the file.
    if (saved->skippedTabs > 0 || restored < saved->tabs.size()) {
        keepAside();
    }
}

void SessionStore::finish()
{
    if (m_finished) {
        return;
    }

    if (m_enabled && m_paneExited) {
        qCInfo(lcDaemon) << "panes exited just before the shutdown: keeping the session file as it was";
    } else if (m_enabled) {
        // Also without a pending change: a directory can change unannounced
        // (no OSC 7, no new title).
        write();
    }

    // The panes still here get their last text saved either way; the ones
    // that just exited had theirs written as they went (onPaneExited()).
    writeHistory();

    m_finished = true;
    m_timer.stop();
}

void SessionStore::abandon()
{
    m_finished = true;
    m_timer.stop();
    m_historyTimer.stop();
}

void SessionStore::scheduleWrite()
{
    if (!m_enabled || m_finished || m_timer.isActive()) {
        return;
    }

    m_timer.start(kWriteDelayMs);
}

void SessionStore::onPaneExited(protocol::PaneId pane)
{
    if (!m_enabled || m_finished) {
        return;
    }

    // Its last words, while the pane still exists: if this exit is the
    // system going down, the file is what the restored tab shows.
    if (m_history) {
        m_unsaved.erase(pane);
        writePaneHistory(pane);
    }

    m_paneExited = true;
    m_timer.start(kExitWriteDelayMs);
}

void SessionStore::write()
{
    m_timer.stop();
    m_paneExited = false;

    // From here on the file is this daemon's session (see restoreOnce()).
    m_restoreDone = true;

    SavedSession snapshot = m_session.snapshot();

    if (!m_history) {
        for (SavedTab& tab : snapshot.tabs) {
            tab.history.clear();
        }
    }

    const QByteArray bytes = serializeSession(snapshot);

    // A pane that isn't on disk yet (new, or the first write after a
    // restore) gets its file with the session that names it. The others
    // wait for the history timer: this runs as often as titles change.
    writeHistory(HistoryScope::New);

    if (bytes == m_written) {
        return;
    }

    // The file names directories and tabs: readable by the user only.
    // QSaveFile replaces it atomically, so a crash mid-write leaves the
    // previous one.
    QDir().mkpath(QFileInfo(m_path).absolutePath());

    if (!writePrivateFile(m_path, bytes)) {
        qCWarning(lcDaemon) << "cannot write the session file" << m_path;
        return;
    }

    m_written = bytes;

    // Files of panes the session file no longer lists (closed, or exited
    // long enough ago to be saved as gone).
    if (m_history) {
        pruneHistory();
    }
}

void SessionStore::keepAside()
{
    const QString aside = m_path + QStringLiteral(".bad");
    QFile::remove(aside);

    if (QFile::copy(m_path, aside)) {
        qCWarning(lcDaemon) << "kept a copy of the session file as" << aside;
        return;
    }

    // A file that can't be read can't be copied, but it can be moved.
    if (QFile::rename(m_path, aside)) {
        qCWarning(lcDaemon) << "moved the session file to" << aside;
        return;
    }

    // No copy, so the file must outlive this daemon as it is: never written.
    qCCritical(lcDaemon) << "cannot set the session file" << m_path << "aside: not saving the session until the daemon restarts";
    abandon();
}

} // namespace matute::daemon
