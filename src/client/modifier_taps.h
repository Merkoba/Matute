// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

namespace matute::client {

// Spots a modifier tapped twice ("ctrl ctrl" in [keybindings]) in the key
// events of one window. A tap is the modifier pressed and released quickly
// on its own: any other key, a mouse button or losing focus in between
// cancels it, so chords like Ctrl+C Ctrl+C never count. Only the second tap
// of a run fires; more taps right after it (Sticky Keys' five Shifts) don't.
// Events are only watched, never consumed: the terminal still sees them.
class ModifierTaps : public QObject {
    Q_OBJECT

public:
    explicit ModifierTaps(QObject* parent = nullptr);

    // Watches `target`'s key events (a window's QWindow, so every key passes
    // once whatever widget has focus); stops watching the previous one.
    // Safe to call again with the same target.
    void watch(QObject* target);

Q_SIGNALS:
    // A modifier key (Qt::Key_Control, Key_Shift, Key_Alt, Key_Meta) was
    // tapped twice.
    void doubleTapped(Qt::Key key);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void reset();

    QPointer<QObject> m_target;
    QElapsedTimer m_clock;

    // The modifier held down alone right now, and since when.
    Qt::Key m_down{};
    qint64 m_downAt = 0;

    // The last clean tap and when it was released; taps in the current run.
    Qt::Key m_tapped{};
    qint64 m_tappedAt = 0;
    int m_taps = 0;
};

} // namespace matute::client
