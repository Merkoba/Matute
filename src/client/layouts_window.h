// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#pragma once

#include "config/layout_edit.h"
#include "config/layouts.h"

#include <QRgb>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QStackedWidget;

namespace matute::client {

class CheckBox;
class ColorPicker;
class Overlay;
class PopupMenu;
class SettingsStore;
class TabIconField;
class TextButton;

// A layout's shape drawn as the panes it opens: each pane a box with its
// name, command and options, the selected one outlined. A click selects a
// pane; dragging the gap between two neighbors resizes them, and a
// double-click on it gives the whole group even sizes again. It only reports
// what was asked for: the Layouts window changes the layout and shows it again.
class ShapeDiagram : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ShapeDiagram)

public:
    explicit ShapeDiagram(QWidget* parent = nullptr);
    ~ShapeDiagram() override;

    // Shows a layout's shape, with the pane at selected outlined.
    void showLayout(const config::LayoutDefinition& layout, const config::ShapePath& selected);

    // Where a pane is drawn, and the middle of the gap after a group's
    // member (tests and screenshots). Empty / null for a path that isn't shown.
    [[nodiscard]] QRect paneRect(const config::ShapePath& path) const;
    [[nodiscard]] QPoint dividerCenter(const config::ShapePath& group, int index) const;

    [[nodiscard]] QSize sizeHint() const override;
    [[nodiscard]] QSize minimumSizeHint() const override;

Q_SIGNALS:
    void paneClicked(const matute::config::ShapePath& path);

    // A gap was dragged: the group's members should get these shares (summing to 1).
    void sizesChanged(const matute::config::ShapePath& group, const std::vector<double>& shares);

    // A gap was double-clicked: the group's members should share it evenly.
    void sizesReset(const matute::config::ShapePath& group);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct Box {
        config::ShapePath path;
        QRectF rect;
    };

    // The gap after member `index` of a group.
    struct Divider {
        config::ShapePath group;
        int index = 0;
        QRectF rect;
        bool sideBySide = false;

        // The pixels the group's members share (its length minus the gaps).
        qreal extent = 0;
    };

    struct Drag {
        Divider divider;
        std::vector<double> shares;

        // Pointer position along the group's axis at the press.
        qreal start = 0;
    };

    // Lays the shape out again (m_boxes, m_dividers) for the widget's size.
    void rebuild();
    void place(const config::ShapeNode& node, config::ShapePath& path, const QRectF& area);
    [[nodiscard]] int dividerAt(QPointF position) const;
    void paintPane(QPainter& painter, const Box& box) const;

    config::LayoutDefinition m_layout;
    config::ShapePath m_selected;
    std::vector<Box> m_boxes;
    std::vector<Divider> m_dividers;
    std::optional<Drag> m_drag;
    int m_hovered = -1;
};

// The Layouts window (main menu, Action::Layouts or the New Tab picker's
// "Edit Layouts…"): the tab layouts of config.toml without writing them by
// hand. On the left the layouts (New, Duplicate, Remove, Move Up / Down); on
// the right the selected one: its name, tab name, icon, color, directory and
// subtabs (other layouts opened under its tab: their names, typed or picked
// from Add Subtab; renaming or removing a layout follows through to the
// layouts that name it), its shape as
// a diagram (select a pane, Split Right / Split Down / Remove Pane, drag a
// gap to resize) with the shape text below it, in step both ways, and the
// selected pane's name, command, directory and options.
//
// Nothing is written until Save, which replaces only the layouts in the file
// (config::setLayouts): the other settings, and the text of layouts that
// didn't change, stay as written. A file with errors, or with layouts in a
// form that can't be rewritten, shows why instead of the editor.
class LayoutsWindow : public QWidget {
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(LayoutsWindow)

public:
    explicit LayoutsWindow(SettingsStore& store, QWidget* parent = nullptr);
    ~LayoutsWindow() override;

    // The layouts as edited, and the one shown (-1: none).
    [[nodiscard]] const std::vector<config::LayoutDefinition>& layouts() const { return m_layouts; }
    [[nodiscard]] int currentLayout() const { return m_current; }
    void selectLayout(int index);

    // The selected pane of the shown layout.
    [[nodiscard]] const config::ShapePath& currentPane() const { return m_pane; }
    void selectPane(const config::ShapePath& path);

    // The list's buttons. A new layout is a single unnamed pane.
    void addLayout();

    // Adds a layout made elsewhere (a tab saved as a layout) and shows it,
    // unsaved; its id (or "tab" without one) gets a number when taken.
    // False, with nothing added, while the file's layouts can't be edited.
    bool addDraftLayout(config::LayoutDefinition layout);
    void duplicateLayout();
    void removeLayout();
    void moveLayout(int delta);

    // The diagram's buttons, on the selected pane. A split that would pass
    // the limits (panes, nesting) is refused with a message under the shape.
    bool splitPane(config::ShapeNode::Kind kind);
    bool removePane();

    // Save (Ctrl+S); true if the file was written.
    bool save();

    // Back to the layouts of the file.
    void revert();

    [[nodiscard]] bool hasUnsavedChanges() const;

    // False while the file's layouts can't be edited here (blockedReason says why).
    [[nodiscard]] bool isEditable() const { return m_blocked.isEmpty(); }
    [[nodiscard]] const QString& blockedReason() const { return m_blocked; }

    [[nodiscard]] QString statusText() const;
    [[nodiscard]] QString shapeMessage() const;
    [[nodiscard]] ShapeDiagram& diagram() const { return *m_diagram; }
    [[nodiscard]] QListWidget& layoutList() const { return *m_list; }
    [[nodiscard]] QLineEdit& idField() const { return *m_id; }
    [[nodiscard]] QLineEdit& tabNameField() const { return *m_tabName; }
    [[nodiscard]] QLineEdit& directoryField() const { return *m_cwd; }
    [[nodiscard]] QLineEdit& subtabsField() const { return *m_subtabs; }
    [[nodiscard]] TextButton& addSubtabButton() const { return *m_addSubtab; }

    // Add Subtab's choices: the other layouts, by name (those already
    // listed too: a layout can open twice).
    [[nodiscard]] QStringList subtabChoices() const;

    // Adds a layout (by name) to the shown layout's subtabs.
    void addSubtab(const QString& id);
    [[nodiscard]] ColorPicker& colorPicker() const { return *m_color; }
    [[nodiscard]] TabIconField& iconField() const { return *m_icon; }
    [[nodiscard]] TextButton& backgroundButton() const { return *m_background; }

    // Sets the shown layout's tab background (one of
    // config::kBackgroundAnimations; empty: none of its own), as the
    // background button's menu does.
    void setLayoutBackground(const QString& background);

    // The icon field's picker (over this window); its choice becomes the
    // layout's icon. Returns the dialog, already open (null without a
    // layout shown; tests, screenshots).
    Overlay* openIconPicker(bool animate = true);
    [[nodiscard]] QLineEdit& shapeField() const { return *m_shape; }
    [[nodiscard]] QLineEdit& paneNameField() const { return *m_paneName; }
    [[nodiscard]] QPlainTextEdit& commandEdit() const { return *m_command; }
    [[nodiscard]] QLineEdit& paneDirectoryField() const { return *m_paneCwd; }
    [[nodiscard]] CheckBox& execBox() const { return *m_exec; }
    [[nodiscard]] CheckBox& holdBox() const { return *m_hold; }
    [[nodiscard]] CheckBox& focusBox() const { return *m_focus; }
    [[nodiscard]] TextButton& saveButton() const { return *m_save; }

Q_SIGNALS:
    // "Open Settings": the layouts as text.
    void settingsRequested();

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    [[nodiscard]] QWidget* buildSidePanel();
    [[nodiscard]] QWidget* buildEditor();
    [[nodiscard]] QWidget* buildNotice();
    [[nodiscard]] QWidget* buildBar();

    [[nodiscard]] config::LayoutDefinition* current();
    [[nodiscard]] const config::LayoutDefinition* current() const;

    // Takes the file's layouts (or the reason they can't be edited).
    void loadFromStore();

    // The file was read again: taken when nothing here is unsaved.
    void onFileReloaded();

    // Shows the model: list, fields, diagram, pane, status. Fields are only
    // written when they differ from it, so it is safe after every edit.
    void refresh();
    void refreshPane(const config::LayoutDefinition& layout);
    void refreshStatus();

    // Runs a change on a copy of the shown shape and keeps it if the result
    // is a valid shape (else the reason shows under the shape). edit returns
    // the pane to select.
    bool editShape(const std::function<config::ShapePath(config::ShapeNode&)>& edit);

    // The selected pane's details; setting any names an unnamed pane first
    // (details belong to a name).
    [[nodiscard]] config::LayoutPane paneDetails() const;
    void setPaneDetails(const config::LayoutPane& details);
    QString nameSelectedPane();

    void renamePane(const QString& text);
    void setFocusPane(bool focus);

    // What stops a Save (empty: nothing), and the layout it is about.
    [[nodiscard]] QString problem(int* index = nullptr) const;

    [[nodiscard]] QString uniqueId(const QString& base) const;
    void setMessage(const QString& text, QRgb color);

    SettingsStore& m_store;
    QListWidget* m_list;
    TextButton* m_new;
    TextButton* m_duplicate;
    TextButton* m_remove;
    TextButton* m_moveUp;
    TextButton* m_moveDown;
    QStackedWidget* m_pages;
    QLabel* m_noticeText;
    TextButton* m_noticeButton;
    QLineEdit* m_id;
    QLineEdit* m_tabName;
    ColorPicker* m_color;
    TabIconField* m_icon;
    TextButton* m_background;
    PopupMenu* m_backgroundMenu;
    QLineEdit* m_cwd;
    QLineEdit* m_subtabs;
    TextButton* m_addSubtab;
    PopupMenu* m_subtabMenu;
    ShapeDiagram* m_diagram;
    TextButton* m_splitRight;
    TextButton* m_splitDown;
    TextButton* m_removePane;
    QLineEdit* m_shape;
    QLabel* m_shapeMessage;
    QLineEdit* m_paneName;
    QPlainTextEdit* m_command;
    QLineEdit* m_paneCwd;
    CheckBox* m_exec;
    CheckBox* m_hold;
    CheckBox* m_focus;
    QLabel* m_status;
    TextButton* m_revert;
    TextButton* m_save;

    // The file's layouts as last read (normalized), and the edited ones.
    std::vector<config::LayoutDefinition> m_baseline;
    std::vector<config::LayoutDefinition> m_layouts;
    int m_current = -1;
    config::ShapePath m_pane;

    // Why the file's layouts can't be edited here (empty: they can).
    QString m_blocked;

    // A refused diagram or pane-name edit, shown under the shape until the
    // next change.
    QString m_shapeNotice;

    // The pane name being typed isn't usable (yet): the field keeps it
    // instead of following the model.
    bool m_paneNameDraft = false;

    // A transient status message (after Save or Revert), until the next edit.
    QString m_message;
    QRgb m_messageColor = 0;

    // While a layout's name is being typed: the layout (its index) and the
    // name the other layouts still open it by as a subtab. They differ from
    // the name in the field while that one is empty or another layout's
    // (index -1: no such edit going on).
    int m_renamedLayout = -1;
    QString m_renamedFrom;

    // refresh() is writing the command editor (its textChanged isn't an edit).
    bool m_syncing = false;

    // save() is writing the file (its reload isn't an outside change).
    bool m_saving = false;
};

} // namespace matute::client
