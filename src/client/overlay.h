// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/controls.h"

#include <QWidget>

#include <functional>
#include <vector>

class QLabel;
class QVBoxLayout;
class QHBoxLayout;
class QVariantAnimation;

namespace matute::client {

class OverlayCard;

// An in-app modal dialog (never a native QMessageBox): dims the whole
// window (bg.overlay, fading in) and shows a centered card with an optional
// app icon, a title, a message, optional extra content and a row of
// buttons. Keyboard focus stays inside: Tab cycles the buttons, Escape
// cancels, Enter presses the focused button (the accept button has focus
// first, so Enter alone confirms; Ctrl+Enter presses it wherever the focus
// is). Clicking the dimmed area cancels.
// Deletes itself when closed.
class Overlay : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(Overlay)

public:
    struct Button {
        QString label;
        TextButton::Kind kind = TextButton::Kind::Normal;
        // Not redundant for GCC (-Wmissing-field-initializers with designated initializers).
        std::function<void()> run = {}; // NOLINT(readability-redundant-member-init)

        // Escape and outside clicks press it.
        bool cancel = false;

        // The main action: it has the initial focus (so Enter presses it),
        // and Ctrl+Enter presses it from anywhere.
        bool accept = false;
    };

    // Covers window (and follows its size).
    explicit Overlay(QWidget* window);
    ~Overlay() override;

    void setTitle(const QString& title);
    [[nodiscard]] QString title() const;
    void setMessage(const QString& message);
    void setShowMark(bool show);

    // Extra widgets under the message (About's license list).
    void addContent(QWidget* content);

    void setButtons(std::vector<Button> buttons);

    // Card width in logical pixels (default 420).
    void setCardWidth(int width);

    // Shows it over the window. animate = false skips the fade (screenshots).
    void open(bool animate = true);

    // Closes it without pressing anything (e.g. the connection went away).
    void dismiss();

    [[nodiscard]] TextButton* button(const QString& label) const;

Q_SIGNALS:
    // Closed, by a button or dismiss().
    void finished();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void press(std::size_t index);

    // Presses the cancel button; false if there is none.
    bool pressCancel();
    void layoutCard();

    QWidget* m_window;
    OverlayCard* m_card;
    QVBoxLayout* m_content;
    QHBoxLayout* m_buttonRow;
    QLabel* m_title;
    QLabel* m_message;
    std::vector<Button> m_buttons;
    std::vector<TextButton*> m_buttonWidgets;
    QVariantAnimation* m_fade;
    qreal m_opacity = 1;
    int m_cardWidth = 420;
    bool m_closing = false;
};

// Asks whether to drop a window's unsaved edits as it closes: "Keep Editing",
// or "Discard", which runs `discard` (it puts the saved state back, so that
// the next close goes through) and closes the window. `message` says what
// wasn't saved.
void confirmDiscard(QWidget* window, const QString& message, std::function<void()> discard);

} // namespace matute::client
