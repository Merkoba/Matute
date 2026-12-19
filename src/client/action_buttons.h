// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/buttons.h"

#include <QString>
#include <QWidget>

#include <vector>

class QAbstractButton;

namespace matute::client {

class IconButton;

// A button's shell command as one line of a tooltip or a palette row (cut
// short when long).
QString buttonCommandLabel(const QString& command);

// The window's buttons, as icon buttons: the settings' interface.buttons,
// which by default are Go Back, New Tab, Command Palette, Split Down and
// Split Right. None is built in: a settings file that lists buttons shows
// those and no others. They sit right of the main menu button: in the title
// bar, or with interface.titlebar off at the top of the sidebar. MainWindow
// connects both sets and keeps them in the same state; only one of the two
// shows.
//
// A button's tooltip says what a click runs (with an action's shortcut) and
// what a middle click does, if it has one. Some actions' buttons do a little
// more: Go Back dims and takes the attention color with the window's state,
// and the New Tab button is where the layout picker opens.
class ActionButtons : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ActionButtons)

public:
    // Starts with the buttons of the settings in effect (theme::settings()).
    explicit ActionButtons(QWidget* parent = nullptr);
    ~ActionButtons() override;

    // Shows these buttons (replacing the previous ones). A click emits
    // clicked with the button's index here.
    void setButtons(const std::vector<config::ButtonDefinition>& buttons);
    [[nodiscard]] const std::vector<config::ButtonDefinition>& definitions() const { return m_definitions; }
    [[nodiscard]] const std::vector<IconButton*>& buttons() const { return m_buttons; }

    // Tooltips again with the current keys (after keybindings change).
    void refreshShortcuts();

    // Dims the Go Back buttons while there is no tab to go back to (a single
    // tab, or a filter showing no other one).
    void setGoBackEnabled(bool enabled);
    [[nodiscard]] bool goBackEnabled() const { return m_goBackEnabled; }

    // Go Back leads to a pane asking for attention next: its buttons take
    // the attention color and their tooltip says so.
    void setGoBackAttention(bool attention);
    [[nodiscard]] bool goBackAttention() const { return m_goBackAttention; }

    // The first New Tab button (the layout picker opens below it), or null
    // when the settings have none.
    [[nodiscard]] QAbstractButton* newTabButton() const;

Q_SIGNALS:
    // A click, or a middle click, on the button at this index.
    void clicked(int index);
    void middleClicked(int index);

private:
    // Tooltip, tint and enabled state of every button, from its definition
    // and the Go Back state.
    void refreshButtons();

    std::vector<config::ButtonDefinition> m_definitions;
    std::vector<IconButton*> m_buttons;
    bool m_goBackEnabled = false;
    bool m_goBackAttention = false;
};

} // namespace matute::client
