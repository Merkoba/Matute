// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/modifier_taps.h"

#include <QKeyEvent>

namespace matute::client {

namespace {

// A tap is a press shorter than this; holding a modifier to use it in a
// chord or to Ctrl+click a link takes longer.
constexpr qint64 kMaxHoldMs = 250;

// The second tap must start this soon after the first one ends.
constexpr qint64 kMaxGapMs = 350;

// The modifier flag a tappable modifier key sets, or none.
Qt::KeyboardModifier flagFor(int key)
{
    switch (key) {
    case Qt::Key_Control:
        return Qt::ControlModifier;
    case Qt::Key_Shift:
        return Qt::ShiftModifier;
    case Qt::Key_Alt:
        return Qt::AltModifier;
    case Qt::Key_Meta:
        return Qt::MetaModifier;
    default:
        return Qt::NoModifier;
    }
}

} // namespace

ModifierTaps::ModifierTaps(QObject* parent)
    : QObject(parent)
{
    m_clock.start();
}

void ModifierTaps::watch(QObject* target)
{
    if (target == m_target) {
        return;
    }

    if (m_target != nullptr) {
        m_target->removeEventFilter(this);
    }

    m_target = target;
    reset();

    if (target != nullptr) {
        target->installEventFilter(this);
    }
}

bool ModifierTaps::eventFilter(QObject* watched, QEvent* event)
{
    switch (event->type()) {
    case QEvent::KeyPress: {
        const auto* key = dynamic_cast<QKeyEvent*>(event);

        // A held modifier repeats on some setups; the hold limit covers it.
        if (key == nullptr || key->isAutoRepeat()) {
            break;
        }

        const Qt::KeyboardModifier flag = flagFor(key->key());
        const Qt::KeyboardModifiers relevant = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;

        // Whether the pressed key's own flag is in modifiers() differs
        // between platforms, so only the other modifiers must be up.
        const bool alone = flag != Qt::NoModifier && (key->modifiers() & relevant & ~flag) == Qt::NoModifier;

        if (!alone) {
            reset();
            break;
        }

        const qint64 now = m_clock.elapsed();

        // A different modifier, or too long after the last tap, starts over.
        if (m_tapped != key->key() || now - m_tappedAt > kMaxGapMs) {
            m_tapped = {};
            m_taps = 0;
        }

        m_down = static_cast<Qt::Key>(key->key());
        m_downAt = now;
        break;
    }
    case QEvent::KeyRelease: {
        const auto* key = dynamic_cast<QKeyEvent*>(event);

        if (key == nullptr || key->isAutoRepeat() || m_down == Qt::Key{} || key->key() != m_down) {
            break;
        }

        const qint64 now = m_clock.elapsed();
        const Qt::Key released = m_down;
        m_down = {};

        if (now - m_downAt > kMaxHoldMs) {
            reset();
            break;
        }

        m_tapped = released;
        m_tappedAt = now;
        ++m_taps;

        if (m_taps == 2) {
            Q_EMIT doubleTapped(released);
        }

        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
    case QEvent::FocusOut:
        reset();
        break;
    default:
        break;
    }

    return QObject::eventFilter(watched, event);
}

void ModifierTaps::reset()
{
    m_down = {};
    m_tapped = {};
    m_taps = 0;
}

} // namespace matute::client
