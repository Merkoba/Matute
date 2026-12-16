// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include <QWidget>

class QAbstractButton;

namespace matute::client {

class IconButton;

// The window's action buttons: New Tab, Go Back, Split Down and Split Right.
// They sit in the title bar next to the main menu button (compact: four icon
// buttons, Go Back first) or, with interface.titlebar off, in a row at the top of the
// sidebar (New Tab with its label, filling the width). MainWindow connects
// both and keeps them in the same state; only one of the two shows.
class ActionButtons : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ActionButtons)

public:
    // compact: the title bar's icon-only buttons, as wide as their content.
    explicit ActionButtons(bool compact, QWidget* parent = nullptr);
    ~ActionButtons() override;

    // Tooltips again with the current keys (after keybindings change).
    void refreshShortcuts();

    // Dims the Go Back button while there is no tab to go back to (a single
    // tab, or a filter showing no other one).
    void setGoBackEnabled(bool enabled);
    [[nodiscard]] bool goBackEnabled() const;

    // The New Tab button (the layout picker opens below it).
    [[nodiscard]] QAbstractButton* newTabButton() const { return m_newTab; }

Q_SIGNALS:
    void newTabClicked();
    void goBackClicked();
    void splitRightClicked();
    void splitDownClicked();

    // Middle clicks on the split buttons: the new pane goes left / above.
    void splitLeftClicked();
    void splitUpClicked();

private:
    QAbstractButton* m_newTab = nullptr;
    IconButton* m_goBack;
    IconButton* m_splitRight;
    IconButton* m_splitDown;
};

} // namespace matute::client
