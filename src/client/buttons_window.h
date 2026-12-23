// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/combo_field.h"
#include "config/buttons.h"

#include <QWidget>

#include <optional>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;

namespace matute::client {

class CheckBox;
class Overlay;
class SettingsStore;
class TabIconField;
class TextButton;

// The Buttons window (main menu, command palette): the title bar's buttons
// (interface.buttons, the default ones included) without writing them by hand. A list of the
// buttons on the left (New, Move Up / Down, Remove); on the right the
// selected one's icon (a click opens the icon picker) and what it does:
// a Matute command picked from a searchable list (every action, and New Tab
// with each layout), or a shell command typed into the focused pane, with
// or without Enter after it. "Click" / "Middle click" choose which of the
// button's two commands those controls edit; the middle click may run nothing.
// Nothing is written until Save (Ctrl+S), which sets interface.buttons in
// the settings file (config::setSetting) and applies it; the default buttons
// are saved by taking the setting out of the file (config::unsetSetting), so
// they follow the defaults of later versions. Revert goes back to the file's
// buttons, Restore Defaults to the ones Matute starts with.
class ButtonsWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ButtonsWindow)

public:
    explicit ButtonsWindow(SettingsStore& store, QWidget* parent = nullptr);
    ~ButtonsWindow() override;

    // The buttons as edited, and the selected one's row (-1: none).
    [[nodiscard]] const std::vector<config::ButtonDefinition>& buttons() const { return m_buttons; }
    [[nodiscard]] int currentRow() const { return m_current; }
    void setCurrentRow(int row);

    [[nodiscard]] bool hasUnsavedChanges() const { return m_buttons != m_saved; }

    // What the buttons do (tests): add, remove, move the selected one,
    // give it an icon or a command, save.
    void addButton();
    void removeButton();
    void moveButton(int delta);
    void setIcon(const QString& value);
    void setCommand(config::ButtonDefinition::Kind kind, const QString& command);
    void setPressEnter(bool enter);

    // Which of the selected button's two commands the editor shows and
    // setCommand / setPressEnter change: the click's, or the middle click's.
    void setEditingMiddle(bool middle);

    // The selected button's middle click runs nothing.
    void clearMiddle();
    bool save();
    void revert();

    // The buttons Matute starts with (Go Back, New Tab, Command Palette and
    // the two splits) in place of
    // the edited ones; like any edit, written by Save.
    void restoreDefaults();

    // The icon picker over the window, for the selected button.
    Overlay* openIconPicker(bool animate = true);

    [[nodiscard]] QListWidget& list() const { return *m_list; }
    [[nodiscard]] QListWidget& commandList() const { return *m_commands; }
    [[nodiscard]] QLineEdit& commandFilter() const { return *m_filter; }
    [[nodiscard]] QLineEdit& shellField() const { return *m_shell; }
    [[nodiscard]] CheckBox& enterBox() const { return *m_enter; }
    [[nodiscard]] ComboField& comboField() const { return *m_comboField; }
    [[nodiscard]] QString status() const;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* buildSidePanel();
    QWidget* buildEditor();
    QWidget* buildBar();

    [[nodiscard]] config::ButtonDefinition* current();

    // The command being edited: the selected button's click, or its middle
    // click (nullopt while that runs nothing, or with no button selected).
    [[nodiscard]] std::optional<config::ButtonCommand> edited();

    // The file's buttons again (dropping any edits).
    void loadFromStore();
    void onFileReloaded();

    // Shows the model: the list, the selected button's fields, the status.
    void refresh();

    // The Matute commands matching the filter field, the button's own selected.
    void fillCommands();

    // Why the buttons can't be saved as they are, or empty.
    [[nodiscard]] QString problem() const;

    // The ids of the layouts there are (what a combo's "layout" step may name).
    [[nodiscard]] QStringList layoutIds() const;

    SettingsStore& m_store;
    std::vector<config::ButtonDefinition> m_buttons;

    // The buttons of the file as last loaded or saved.
    std::vector<config::ButtonDefinition> m_saved;

    int m_current = -1;
    bool m_editMiddle = false;

    // What the last save or load had to say (an error); shown in the bar.
    QString m_message;

    // Set while refresh() writes the widgets, so their signals don't edit.
    bool m_syncing = false;

    QListWidget* m_list;
    TextButton* m_new;
    TextButton* m_remove;
    TextButton* m_moveUp;
    TextButton* m_moveDown;
    QStackedWidget* m_pages;
    TabIconField* m_icon;
    QLabel* m_iconName;
    CheckBox* m_onClick;
    CheckBox* m_onMiddle;
    CheckBox* m_none;
    CheckBox* m_matute;
    CheckBox* m_run;
    CheckBox* m_combo;
    QStackedWidget* m_kindPages;
    QLineEdit* m_filter;
    QListWidget* m_commands;
    QLineEdit* m_shell;
    CheckBox* m_enter;
    ComboField* m_comboField;
    QLabel* m_status;
    TextButton* m_defaults;
    TextButton* m_revert;
    TextButton* m_save;
};

} // namespace matute::client
