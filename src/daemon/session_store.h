// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstddef>
#include <expected>
#include <functional>
#include <optional>
#include <set>
#include <vector>

namespace matute::daemon {

class Session;

// One tab as the session file keeps it: what is needed to open it again,
// not its running state.
struct SavedTab {
    // The custom name; empty for a tab with an automatic one.
    QString name;

    // One of protocol::kTabColors; empty for an automatic color.
    QString color = {}; // NOLINT(readability-redundant-member-init)

    // One character (protocol::isTabIcon); empty for the automatic icon.
    QString icon = {}; // NOLINT(readability-redundant-member-init)

    // protocol::isTabBackground; empty for the GUI's own background.
    QString background = {}; // NOLINT(readability-redundant-member-init)

    // The split tree with its current ratios. Panes carry their directory
    // (absolute) and the focus flag; exec panes also their command and hold.
    protocol::LayoutTemplate layout;

    // The history file of each pane ("pane-12.vt", in the scrollback
    // directory next to the session file), in the layout's pane order.
    // Empty when terminal text isn't saved (session.restore-scrollback).
    // The explicit default keeps GCC's -Wmissing-field-initializers quiet
    // where designated initializers leave it out.
    QStringList history = {}; // NOLINT(readability-redundant-member-init)

    // A subtab of the nearest tab before it that isn't one.
    bool subtab = false;

    // The group this tab heads is folded in the sidebar (never a subtab's).
    bool collapsed = false;

    friend bool operator==(const SavedTab&, const SavedTab&) = default;
};

struct SavedSession {
    std::vector<SavedTab> tabs;

    // Index into tabs.
    std::size_t activeTab = 0;

    // Set by parseSession(): tabs of the file it could not read and left out.
    std::size_t skippedTabs = 0;

    friend bool operator==(const SavedSession&, const SavedSession&) = default;
};

// The saved text of one pane and the line shown under it once restored.
struct SavedHistory {
    QByteArray text;
    QString note;
};

// Reads a pane's history by its file name (SavedTab::history); nullopt if
// there is none.
using HistoryLoader = std::function<std::optional<SavedHistory>(const QString& name)>;

// The history file of a pane: "pane-<id>.vt".
QString historyFileName(protocol::PaneId pane);

// Whether a name from the session file is one historyFileName() makes
// (never a path: the file is opened inside the scrollback directory).
bool isHistoryFileName(const QString& name);

// Rows of each pane kept in its history file.
inline constexpr std::size_t kSavedHistoryRows = 2000;

// Version of the session file's format. It is independent of the protocol
// version on purpose: the file is what carries the tabs from an old daemon
// to a new, incompatible one.
inline constexpr int kSessionFileVersion = 1;

// The session file's contents (JSON, docs/architecture.md "Session file").
QByteArray serializeSession(const SavedSession& session);

// Never trusts the file: bounds as for layouts, and a tab that doesn't
// parse is skipped (skippedTabs) instead of failing the rest. An error
// means nothing in the file is usable.
std::expected<SavedSession, QString> parseSession(const QByteArray& bytes);

// Keeps the session file up to date with the Session's tabs (names, splits,
// ratios, directories) and rebuilds them in a new daemon. Off until a GUI
// asks for it (session.attach / session.configure "restore_session"); while
// off, the file is neither read nor written.
class SessionStore : public QObject {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(SessionStore)

public:
    SessionStore(Session& session, QString path, QObject* parent = nullptr);
    ~SessionStore() override;

    void setEnabled(bool enabled);
    [[nodiscard]] bool enabled() const { return m_enabled; }

    // Also keep each pane's last rows of text (session.restore-scrollback):
    // written to the scrollback directory next to the session file every
    // kHistoryIntervalMs for panes that printed since, when a pane's
    // process ends, and at shutdown. A pane's file goes with the session
    // write that no longer lists the pane. false removes the files.
    void setHistoryEnabled(bool enabled);
    [[nodiscard]] bool historyEnabled() const { return m_history; }

    // The directory of the history files.
    [[nodiscard]] QString historyDirectory() const;

    // Opens the file's tabs after the ones the session already has. Only
    // the first call in a daemon's life does anything, and none does once
    // this daemon wrote the file itself: after that the file mirrors the
    // session, and reading it back would duplicate every tab.
    void restoreOnce();

    // The daemon is about to kill its panes: writes the session one last
    // time and stops, so the panes dying doesn't empty the file.
    void finish();

    // Stops without writing anything: the files belong to another daemon
    // now (one that took this one's place).
    void abandon();

private:
    // Something that is saved may have changed: write soon.
    void scheduleWrite();

    // A pane's process ended by itself: write later than usual (see finish()).
    void onPaneExited(protocol::PaneId pane);

    void write();

    // Which panes writeHistory() writes.
    enum class HistoryScope {
        // Every pane that printed since its file was written.
        Unsaved,

        // Of those, only the panes that have no file yet.
        New,
    };

    void writeHistory(HistoryScope scope = HistoryScope::Unsaved);

    // Writes one pane's history file now (false if it has nothing to save,
    // or the write failed).
    bool writePaneHistory(protocol::PaneId pane);

    // Deletes the history files that belong to no pane of this daemon:
    // panes that are gone, and leftovers of an earlier daemon.
    void pruneHistory();

    // Deletes every history file.
    void removeHistory();

    // The loader Session::restore() reads the saved files with.
    [[nodiscard]] std::optional<SavedHistory> loadHistory(const QString& name) const;

    // Copies an unusable file next to itself (".bad") before the next write
    // replaces it, or moves it there if it can't be read. When neither
    // works, abandons the file: it is never written in this daemon's life.
    void keepAside();

    Session& m_session;
    QString m_path;
    QTimer m_timer;

    // What the file holds, to skip writes that would change nothing.
    QByteArray m_written;

    // Panes with output since their history file was written, and the
    // panes this daemon has written a file for.
    std::set<protocol::PaneId> m_unsaved;
    std::set<protocol::PaneId> m_onDisk;
    QTimer m_historyTimer;
    bool m_history = false;

    bool m_enabled = false;
    bool m_restoreDone = false;
    bool m_finished = false;

    // A pane exited since the last write. When the system goes down, shells
    // may be killed moments before the daemon is: finish() then keeps the
    // file from before, rather than saving a session that is half gone.
    bool m_paneExited = false;
};

} // namespace matute::daemon
