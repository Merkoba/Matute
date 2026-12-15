// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "protocol/layout.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <expected>
#include <vector>

namespace matute::daemon {

class Session;

// One tab as the session file keeps it: what is needed to open it again,
// not its running state.
struct SavedTab {
    // The custom name; empty for a tab with an automatic one.
    QString name;

    // The split tree with its current ratios. Panes carry their directory
    // (absolute) and the focus flag; exec panes also their command and hold.
    protocol::LayoutTemplate layout;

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

    // Opens the file's tabs after the ones the session already has. Only
    // the first call in a daemon's life does anything, and none does once
    // this daemon wrote the file itself: after that the file mirrors the
    // session, and reading it back would duplicate every tab.
    void restoreOnce();

    // The daemon is about to kill its panes: writes the session one last
    // time and stops, so the panes dying doesn't empty the file.
    void finish();

private:
    // Something that is saved may have changed: write soon.
    void scheduleWrite();

    // A pane's process ended by itself: write later than usual (see finish()).
    void onPaneExited();

    void write();

    // Copies an unreadable file next to itself (".bad") before the next
    // write replaces it.
    void keepAside() const;

    Session& m_session;
    QString m_path;
    QTimer m_timer;

    // What the file holds, to skip writes that would change nothing.
    QByteArray m_written;

    bool m_enabled = false;
    bool m_restoreDone = false;
    bool m_finished = false;

    // A pane exited since the last write. When the system goes down, shells
    // may be killed moments before the daemon is: finish() then keeps the
    // file from before, rather than saving a session that is half gone.
    bool m_paneExited = false;
};

} // namespace matute::daemon
