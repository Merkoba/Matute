// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "client/combo_field.h"
#include "client/mouse_gestures.h"
#include "config/custom_shortcuts.h"
#include "config/keybindings.h"

#include <QKeyCombination>
#include <QWidget>

#include <optional>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QStackedWidget;
class QHBoxLayout;

namespace matute::client {

class CheckBox;
class KeyCapture;
class SettingsStore;
class TextButton;

// The Key Bindings window (main menu, command palette, the Keyboard
// Shortcuts card): [keybindings] without writing it by hand. Its Shortcuts
// button shows the Keyboard Shortcuts card over it. On the left,
// every action by section and then the user's own shortcuts, each with its
// keys, and a search field; on the right the selected one's keys (a click on
// one removes it, Add Key records the next key pressed, a modifier tapped
// twice or a middle-button gesture included) and, for a custom shortcut, what it runs: a shell command
// typed into the focused pane or a new tab with one of the layouts.
//
// A key runs one thing only, so a key taken from another action or
// shortcut moves here (the status says from where); keys the terminal needs
// are refused. Nothing is written until Save (Ctrl+S), which rewrites the
// [keybindings] section (config::setKeyBindings) and applies it. Revert goes
// back to the file's bindings, Restore Defaults puts every action's default
// keys back (the custom shortcuts stay).
class KeyBindingsWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(KeyBindingsWindow)

public:
    explicit KeyBindingsWindow(SettingsStore& store, QWidget* parent = nullptr);
    ~KeyBindingsWindow() override;

    // The bindings as edited: an action's keys, and the custom shortcuts.
    [[nodiscard]] const std::vector<QKeyCombination>& keysOf(config::Action action) const;
    [[nodiscard]] const std::vector<config::CustomShortcut>& shortcuts() const { return m_shortcuts; }

    [[nodiscard]] bool hasUnsavedChanges() const;

    // The Keyboard Shortcuts card over this window (its Shortcuts button).
    void showShortcuts(bool animate = true);

    // What is selected: an action, or a custom shortcut's index.
    void selectAction(config::Action action);
    void selectShortcut(int index);
    [[nodiscard]] std::optional<config::Action> selectedAction() const;
    [[nodiscard]] std::optional<int> selectedShortcut() const;

    // Gives the selection a key, taking it from whatever had it. False (with
    // the reason in the status) for a key the terminal needs, or when the
    // selection has all the keys it can.
    bool addKey(QKeyCombination key);

    // Takes the selection's key at `index` off.
    void removeKey(int index);

    // The selected action's default keys back (taken from wherever they went).
    void resetKeys();

    // A new custom shortcut (a shell command, no keys yet), selected; and
    // the selected one removed.
    void addShortcut();
    void removeShortcut();

    // What the selected custom shortcut runs: ButtonKind::Run with the
    // command line, ButtonKind::Layout with a layout's id, or
    // ButtonKind::Combo with its steps.
    void setShortcutCommand(config::ButtonKind kind, const QString& command);
    void setShortcutEnter(bool enter);

    // Starts recording the next key pressed for the selection (Add Key).
    void startCapture();

    bool save();
    void revert();
    void restoreDefaults();

    [[nodiscard]] QString status() const;
    [[nodiscard]] QListWidget& list() const { return *m_list; }
    [[nodiscard]] QLineEdit& filterField() const { return *m_filter; }
    [[nodiscard]] KeyCapture& capture() const { return *m_capture; }
    [[nodiscard]] QLineEdit& shellField() const { return *m_shell; }
    [[nodiscard]] ComboField& comboField() const { return *m_comboField; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* buildSidePanel();
    QWidget* buildEditor();
    QWidget* buildBar();

    // The keys of the selection (null: nothing selected).
    [[nodiscard]] std::vector<QKeyCombination>* selectedKeys();
    [[nodiscard]] config::CustomShortcut* currentShortcut();

    // Takes key off every action and shortcut but the selection; the name of
    // the one that had it ("New Tab", "the shortcut “git status”"), or empty.
    QString takeKey(QKeyCombination key);

    void loadFromStore();
    void onFileReloaded();
    void finishCapture();

    // Shows the model: the list's rows, the editor, the status.
    void refresh();

    // The list's rows anew (when the shortcuts were added or removed), and
    // which rows the search field leaves shown.
    void rebuildList();
    void applyFilter();
    void fillLayouts();

    // Why the bindings can't be saved as they are, or empty.
    [[nodiscard]] QString problem() const;

    // The ids of the layouts there are (what a combo's "layout" step may name).
    [[nodiscard]] QStringList layoutIds() const;

    SettingsStore& m_store;

    // Every action's keys (by Action), and the custom shortcuts; and the
    // same as last loaded or saved.
    std::vector<std::vector<QKeyCombination>> m_keys;
    std::vector<config::CustomShortcut> m_shortcuts;
    std::vector<std::vector<QKeyCombination>> m_savedKeys;
    std::vector<config::CustomShortcut> m_savedShortcuts;

    // The selection: an action, or a shortcut's index (both -1: none).
    int m_action = -1;
    int m_shortcut = -1;

    // What the last edit or save had to say, and whether it is a problem.
    QString m_message;
    bool m_messageIsError = false;

    // Set while refresh() writes the widgets, so their signals don't edit.
    bool m_syncing = false;

    QLineEdit* m_filter;
    QListWidget* m_list;
    TextButton* m_newShortcut;
    TextButton* m_removeShortcut;
    QStackedWidget* m_pages;
    QLabel* m_title;
    QLabel* m_doc;
    QWidget* m_chips;
    QHBoxLayout* m_chipRow;
    TextButton* m_addKey;
    TextButton* m_reset;
    KeyCapture* m_capture;
    QWidget* m_commandPanel;
    CheckBox* m_run;
    CheckBox* m_layout;
    CheckBox* m_combo;
    QStackedWidget* m_kindPages;
    QLineEdit* m_shell;
    CheckBox* m_enter;
    QListWidget* m_layouts;
    ComboField* m_comboField;
    QLabel* m_status;
    TextButton* m_shortcutsCard;
    TextButton* m_defaults;
    TextButton* m_revert;
    TextButton* m_save;
};

// The field Add Key shows: records the next key pressed (Escape cancels),
// a modifier tapped twice or a middle-button gesture started on it, and
// grabs every key while it has focus.
class KeyCapture : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(KeyCapture)

public:
    explicit KeyCapture(QWidget* parent = nullptr);
    ~KeyCapture() override;

    [[nodiscard]] QSize sizeHint() const override;

Q_SIGNALS:
    void captured(QKeyCombination key);
    void cancelled();

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    // A middle press on the field and its path, for recording a gesture.
    bool m_gesturing = false;
    GestureTracker m_gesture;
};

} // namespace matute::client
