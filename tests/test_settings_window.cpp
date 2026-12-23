// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/action_buttons.h"
#include "client/background_switcher.h"
#include "client/buttons_window.h"
#include "client/code_editor.h"
#include "client/controls.h"
#include "client/icon_picker.h"
#include "client/key_bindings_window.h"
#include "client/layouts_window.h"
#include "client/main_window.h"
#include "client/overlay.h"
#include "client/settings_store.h"
#include "client/settings_window.h"
#include "client/sidebar.h"
#include "client/tab_list.h"
#include "client/theme.h"
#include "client/title_bar.h"
#include "config/config_file.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>

using namespace matute;
using namespace matute::client;

// The settings store (load, reject, reload from disk) and the settings
// window (check on save, warnings, fixes, copying from the reference),
// against files in a temporary directory.
class TestSettingsWindow : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void init();
    void cleanup();

    void storeAppliesAndKeepsPrevious();
    void storeSeesOutsideChanges();
    void storeKeepsUnreadableFile();
    void saveRefusesErrors();
    void saveConfirmsWarnings();
    void fixReplacesTypo();
    void copyFromReference();
    void dragSelectionIgnoresMadeUpMoves();
    void ctrlSlashTogglesComments();
    void lineCommands();
    void tabSymbolNamesComplete();
    void buttonsWindowEdits();
    void buttonsWindowCombo();
    void keyBindingsWindowEdits();
    void searchFollowsTheShownTab();
    void missingFileStartsFromTemplate();
    void restartSettingsAreNamedOnSave();
    void outsideChangeReloadsOrAsks();
    void mainWindowAppliesAndShowsBanner();
    void backgroundSwitcherWritesTheFile();
    void switcherTooltipsGoAbove();
    void titleBarFollowsTheSetting();
    void titleInfoSkipsRepeatedDirectory();

    // The Layouts window.
    void layoutsWindowEditsAndSaves();
    void layoutsWindowDiagram();
    void layoutsWindowIcon();
    void layoutsWindowBackground();
    void layoutsWindowPaneDetails();
    void layoutsWindowListAndProblems();
    void layoutsWindowSubtabs();
    void layoutsWindowBlockedAndOutsideChanges();
    void layoutsWindowFromTheMainWindow();

private:
    void write(const QString& text) const;
    [[nodiscard]] QString read() const;

    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_path;
};

void TestSettingsWindow::init()
{
    m_dir = std::make_unique<QTemporaryDir>();
    m_path = m_dir->filePath(QStringLiteral("matute/config.toml"));
}

void TestSettingsWindow::cleanup()
{
    theme::setSettings(config::Settings{});
    m_dir.reset();
}

void TestSettingsWindow::write(const QString& text) const
{
    QVERIFY(config::writeConfigText(m_path, text));
}

QString TestSettingsWindow::read() const
{
    return config::readConfigText(m_path).value_or(QString());
}

void TestSettingsWindow::storeAppliesAndKeepsPrevious()
{
    write(QStringLiteral("[font]\nsize = 14\n"));
    SettingsStore store(m_path);
    QSignalSpy changed(&store, &SettingsStore::settingsChanged);
    store.load();
    QCOMPARE(changed.count(), 1);
    QCOMPARE(store.settings().fontSize, 14.0);
    QVERIFY(!store.rejected());

    // Errors: rejected, the previous settings stay.
    write(QStringLiteral("[font]\nsize = 15\n[terminal]\npadding = -3\n"));
    store.load();
    QVERIFY(store.rejected());
    QCOMPARE(store.settings().fontSize, 14.0);
    QCOMPARE(changed.count(), 1);

    // Warnings only: applied, the unknown line ignored.
    write(QStringLiteral("[font]\nsize = 16\nszie = 3\n"));
    store.load();
    QVERIFY(!store.rejected());
    QCOMPARE(store.settings().fontSize, 16.0);
    QCOMPARE(store.lastResult().count(config::Severity::Warning), 1);

    // save() refuses errors and leaves the file alone.
    QVERIFY(!store.save(QStringLiteral("[font\n")));
    QCOMPARE(read(), QStringLiteral("[font]\nsize = 16\nszie = 3\n"));
    QVERIFY(store.save(QStringLiteral("[font]\nsize = 12\n")));
    QCOMPARE(store.settings().fontSize, 12.0);
    QCOMPARE(read(), QStringLiteral("[font]\nsize = 12\n"));
}

void TestSettingsWindow::storeSeesOutsideChanges()
{
    SettingsStore store(m_path);
    store.load();
    QCOMPARE(store.settings().fontSize, config::Settings{}.fontSize);

    // Created, then replaced (as editors do), while watched.
    write(QStringLiteral("[font]\nsize = 18\n"));
    QTRY_COMPARE(store.settings().fontSize, 18.0);
    write(QStringLiteral("[font]\nsize = 19\n"));
    QTRY_COMPARE(store.settings().fontSize, 19.0);
}

// A file the store can't read is never written over: every edit is made to
// the text it last read (none at startup), which isn't what the file holds.
void TestSettingsWindow::storeKeepsUnreadableFile()
{
    // Over the 1 MiB limit: a valid file padded with a long comment.
    const QString big = QStringLiteral("font.size = 14\n# ") + QString(qsizetype{1100} * 1024, QLatin1Char('x')) + QLatin1Char('\n');
    write(big);
    SettingsStore store(m_path);
    store.load();
    QVERIFY(store.rejected());
    QVERIFY(!store.readError().isEmpty());
    QCOMPARE(store.text(), QString());

    // What MainWindow::writeSetting does for a quick change (the background
    // switcher, the color theme menu, Web Access).
    QVERIFY(!store.save(config::newFileTemplate() + QStringLiteral("font.size = 12\n")));
    QCOMPARE(QFileInfo(m_path).size(), big.toUtf8().size());

    // Not UTF-8 (a Latin-1 "é"): unreadable too, rather than read with
    // U+FFFD in its place and written back that way.
    QFile latin1(m_path);
    QVERIFY(latin1.open(QIODevice::WriteOnly));
    latin1.write("font.family = \"Caf\xe9\"\n");
    latin1.close();
    store.load();
    QVERIFY(!store.readError().isEmpty());
    QVERIFY(!store.save(QStringLiteral("font.size = 12\n")));
    QVERIFY(latin1.open(QIODevice::ReadOnly));
    QCOMPARE(latin1.readAll(), QByteArray("font.family = \"Caf\xe9\"\n"));
    latin1.close();

    // Readable again: saving works.
    write(QStringLiteral("font.size = 14\n"));
    store.load();
    QVERIFY(store.readError().isEmpty());
    QVERIFY(store.save(QStringLiteral("font.size = 12\n")));
    QCOMPARE(read(), QStringLiteral("font.size = 12\n"));
}

void TestSettingsWindow::saveRefusesErrors()
{
    write(QStringLiteral("[font]\nsize = 14\n"));
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.fileEditor().setPlainText(QStringLiteral("[font]\nsize = 14\n[colors]\ncursor = \"blue\"\n"));
    QVERIFY(window.hasUnsavedChanges());

    // The problem list stays closed until asked for (or a refused Save).
    window.revalidate();
    QVERIFY(!window.problemList().isVisibleTo(&window));

    QVERIFY(!window.save());
    QVERIFY(window.statusText().contains(QStringLiteral("fix the 1 error")));
    QCOMPARE(read(), QStringLiteral("[font]\nsize = 14\n"));

    // The cursor went to the error.
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 3);
    QVERIFY(window.problemList().isVisibleTo(&window));
    QCOMPARE(window.problemList().count(), 1);
}

void TestSettingsWindow::saveConfirmsWarnings()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    const QString text = QStringLiteral("[font]\nsize = 13\nfamliy = \"Iosevka\"\n");
    window.fileEditor().setPlainText(text);

    // First Save explains, the second saves.
    QVERIFY(!window.save());
    QVERIFY(window.statusText().contains(QStringLiteral("Save again")));
    QVERIFY(!QFileInfo::exists(m_path));
    QVERIFY(window.save());
    QCOMPARE(read(), text);
    QCOMPARE(store.settings().fontSize, 13.0);
    QVERIFY(!window.hasUnsavedChanges());

    // An edit in between asks again.
    window.fileEditor().setPlainText(text + QStringLiteral("x = 1\n"));
    QVERIFY(!window.save());
    window.fileEditor().setPlainText(text + QStringLiteral("y = 1\n"));
    QVERIFY(!window.save());
    QVERIFY(window.save());
}

void TestSettingsWindow::fixReplacesTypo()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.fileEditor().setPlainText(QStringLiteral("[fnot]\nszie = 13\n"));
    window.revalidate();

    // One fix per press: the table first, then the key inside it.
    QVERIFY(window.applyFix());
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("[font]\nszie = 13\n"));
    QVERIFY(window.applyFix());
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("[font]\nsize = 13\n"));
    QVERIFY(!window.applyFix());
    QVERIFY(window.save());

    // Undo brings the typo back (the fix is an ordinary edit).
    window.fileEditor().undo();
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("[font]\nszie = 13\n"));
}

void TestSettingsWindow::copyFromReference()
{
    write(QStringLiteral("[colors]\ncursor = \"#ffffff\"\n"));
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.showReference();
    QVERIFY(window.isReferenceShown());

    // Put the cursor on "font.size = 11.0" in the reference.
    const QTextCursor found = window.referenceView().document()->find(QStringLiteral("font.size = "));
    QVERIFY(!found.isNull());
    window.referenceView().setTextCursor(found);
    QVERIFY(window.copyCurrentSetting());
    QVERIFY(!window.isReferenceShown());
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("font.size = 11.0\n\n[colors]\ncursor = \"#ffffff\"\n"));

    // The value is selected, so typing replaces it.
    QCOMPARE(window.fileEditor().textCursor().selectedText(), QStringLiteral("11.0"));
    QTest::keyClicks(&window.fileEditor(), QStringLiteral("15"));
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("font.size = 15\n\n[colors]\ncursor = \"#ffffff\"\n"));

    // Copying it again finds the existing line instead of adding one.
    window.showReference();
    window.referenceView().setTextCursor(found);
    QVERIFY(window.copyCurrentSetting());
    QCOMPARE(window.fileEditor().toPlainText().count(QStringLiteral("size =")), 1);
    QVERIFY(window.save());
    QCOMPARE(store.settings().fontSize, 15.0);

    // The reference now shows the user's value.
    window.showReference();
    QVERIFY(window.referenceView().toPlainText().contains(QStringLiteral("# Yours: 15.0")));
}

void TestSettingsWindow::dragSelectionIgnoresMadeUpMoves()
{
    write(QStringLiteral("font.size = 13\nfont.family = \"Mono\"\ncursor.blink = false\ntabs.bell = \"off\"\n"));
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.resize(800, 500);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    CodeEditor& editor = window.fileEditor();
    QWidget* viewport = editor.viewport();
    const int lineHeight = editor.fontMetrics().lineSpacing();

    // Drag from the first line down to the third and on, out to the left of
    // the text.
    QTest::mousePress(viewport, Qt::LeftButton, {}, QPoint(60, lineHeight / 2));
    QTest::mouseMove(viewport, QPoint(40, (lineHeight * 5) / 2));
    QTest::mouseMove(viewport, QPoint(-30, (lineHeight * 5) / 2));
    const QString selected = editor.textCursor().selectedText();
    QVERIFY(selected.contains(QStringLiteral("font.family")));

    // Qt's auto-scroll tick makes up a move at QCursor::pos(), which on
    // Wayland can be another window's coordinates (here: back on the first
    // line). It must not move the selection.
    const QPointF elsewhere(62, lineHeight / 2.0);
    QMouseEvent tick(QEvent::MouseMove, elsewhere, viewport->mapTo(&window, elsewhere), viewport->mapToGlobal(elsewhere), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(viewport, &tick);
    QCOMPARE(editor.textCursor().selectedText(), selected);

    QTest::mouseRelease(viewport, Qt::LeftButton, {}, QPoint(-30, (lineHeight * 5) / 2));
    QCOMPARE(editor.textCursor().selectedText(), selected);
}

void TestSettingsWindow::tabSymbolNamesComplete()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.show();
    CodeEditor& editor = window.fileEditor();
    editor.setPlainText(QStringLiteral("font.size = 13\n\n[tabs.symbols]\n"));
    editor.moveCursor(QTextCursor::End);

    // Typing a value opens the list; more letters narrow it.
    QTest::keyClicks(&editor, QStringLiteral("jabo = \"md-rock"));
    QVERIFY(!editor.completionItems().empty());
    QTest::keyClick(&editor, Qt::Key_E);
    std::vector<CompletionItem> items = editor.completionItems();
    QCOMPARE(items.front().insert, QStringLiteral("md-rocket"));
    QVERIFY(items.front().label.endsWith(QStringLiteral("md-rocket")));

    QVERIFY(std::ranges::all_of(items, [](const CompletionItem& item) {
        return item.insert.startsWith(QStringLiteral("md-rocke"));
    }));

    // Down, then Enter: that name replaces what was typed and the string closes.
    QTest::keyClick(&editor, Qt::Key_Down);
    QCOMPARE(editor.completionIndex(), 1);
    const QString chosen = items.at(1).insert;
    QTest::keyClick(&editor, Qt::Key_Return);
    QVERIFY(editor.completionItems().empty());
    QCOMPARE(editor.toPlainText(), QStringLiteral("font.size = 13\n\n[tabs.symbols]\njabo = \"%1\"").arg(chosen));

    // Escape closes it; Ctrl+Space opens it with nothing typed, and a
    // closing quote already there is kept (Tab accepts too).
    // keyClicks can't type "\n" (QTest has no key for it), so Return goes alone.
    QTest::keyClick(&editor, Qt::Key_Return);
    QTest::keyClicks(&editor, QStringLiteral("hoff = \"\""));
    QTest::keyClick(&editor, Qt::Key_Left);
    QVERIFY(editor.completionItems().empty());
    QTest::keyClick(&editor, Qt::Key_Space, Qt::ControlModifier);
    QVERIFY(!editor.completionItems().empty());
    QTest::keyClick(&editor, Qt::Key_Escape);
    QVERIFY(editor.completionItems().empty());
    QTest::keyClicks(&editor, QStringLiteral("fa-rock"));
    QTest::keyClick(&editor, Qt::Key_Tab);
    QVERIFY(editor.toPlainText().endsWith(QStringLiteral("hoff = \"fa-rocket\"")));

    // Anywhere else (another table, a key, a closed string): nothing.
    editor.setPlainText(QStringLiteral("[font]\n"));
    editor.moveCursor(QTextCursor::End);
    QTest::keyClicks(&editor, QStringLiteral("family = \"md-rock"));
    QVERIFY(editor.completionItems().empty());

    // The dotted form before any header completes too.
    editor.setPlainText(QString());
    QTest::keyClicks(&editor, QStringLiteral("tabs.symbols.jabo = \"rocke"));
    QVERIFY(!editor.completionItems().empty());
}

void TestSettingsWindow::buttonsWindowCombo()
{
    using Kind = config::ButtonDefinition::Kind;
    write(QStringLiteral("[layouts.dev]\nshape = \"a | b\"\n"));
    SettingsStore store(m_path);
    store.load();
    ButtonsWindow window(store);
    window.show();

    // A combo is typed as one line of steps; one that can't run isn't saved.
    window.addButton();
    window.setCommand(Kind::Combo, QString());
    QVERIFY(!window.save());
    QVERIFY(window.status().contains(QStringLiteral("needs its steps")));
    QTest::keyClicks(&window.comboField(), QStringLiteral("new-subtab => run"));
    QCOMPARE(window.buttons().back().kind, Kind::Combo);
    QVERIFY(!window.save());
    QVERIFY(window.status().contains(QStringLiteral("step 2")));
    QTest::keyClicks(&window.comboField(), QStringLiteral(" claude => layout nope"));
    QVERIFY(window.status().contains(QStringLiteral("no layout “nope”")));

    for (int i = 0; i < 4; ++i) {
        QTest::keyClick(&window.comboField(), Qt::Key_Backspace);
    }

    QTest::keyClicks(&window.comboField(), QStringLiteral("dev"));
    QVERIFY(window.save());
    QCOMPARE(store.settings().buttons.back().click(), (config::ButtonCommand{.kind = Kind::Combo, .command = QStringLiteral("new-subtab => run claude => layout dev"), .enter = true}));
    QVERIFY(read().contains(QStringLiteral("combo = \"new-subtab => run claude => layout dev\" },")));

    // The field completes a step being typed: action names and keywords,
    // then the layouts after "layout ". A choice is taken like typed text.
    ComboField& field = window.comboField();
    QTest::keyClicks(&field, QStringLiteral(" => split-r"));
    QVERIFY(!field.completionItems().empty());
    QCOMPARE(field.completionItems().front().insert, QStringLiteral("split-right"));
    QTest::keyClick(&field, Qt::Key_Return);
    QVERIFY(field.completionItems().empty());
    QCOMPARE(window.buttons().back().command, QStringLiteral("new-subtab => run claude => layout dev => split-right"));
    QTest::keyClicks(&field, QStringLiteral(" => l"));
    QCOMPARE(field.completionItems().front().insert, QStringLiteral("layout "));
    QTest::keyClick(&field, Qt::Key_Tab);
    QCOMPARE(field.completionItems().front().insert, QStringLiteral("dev"));
    QTest::keyClick(&field, Qt::Key_Escape);
    QVERIFY(field.completionItems().empty());
    QTest::keyClicks(&field, QStringLiteral("dev => run l"));
    QVERIFY(field.completionItems().empty());

    for (int i = 0; i < 38; ++i) {
        QTest::keyClick(&field, Qt::Key_Backspace);
    }

    QCOMPARE(window.buttons().back().command, QStringLiteral("new-subtab => run claude => layout dev"));

    // A middle click can be one too.
    window.setEditingMiddle(true);
    window.setCommand(Kind::Combo, QStringLiteral("split-right => run htop"));
    QCOMPARE(window.comboField().text(), QStringLiteral("split-right => run htop"));
    QVERIFY(window.save());
    QCOMPARE(store.settings().buttons.back().middle, (config::ButtonCommand{.kind = Kind::Combo, .command = QStringLiteral("split-right => run htop"), .enter = true}));
}

void TestSettingsWindow::buttonsWindowEdits()
{
    using Kind = config::ButtonDefinition::Kind;
    write(QStringLiteral("# mine\nfont.size = 13\n\n[layouts.dev]\nshape = \"a | b\"\n"));
    SettingsStore store(m_path);
    store.load();
    ButtonsWindow window(store);
    window.show();

    // The default buttons to start with, like any others.
    QCOMPARE(window.buttons().size(), std::size_t{5});
    QCOMPARE(window.list().item(0)->text().section(QStringLiteral("   "), 1), QStringLiteral("Go Back"));
    QCOMPARE(window.list().item(4)->text().section(QStringLiteral("   "), 1), QStringLiteral("Split Right"));
    QVERIFY(!window.hasUnsavedChanges());

    // A new button is a shell command waiting for its text: not saved as is.
    window.addButton();
    QCOMPARE(window.currentRow(), 5);
    QVERIFY(window.hasUnsavedChanges());
    QVERIFY(!window.save());
    QVERIFY(window.status().contains(QStringLiteral("Button 6")));
    QTest::keyClicks(&window.shellField(), QStringLiteral("make test"));
    QCOMPARE(window.buttons().back().command, QStringLiteral("make test"));
    QCOMPARE(window.list().item(5)->text().section(QStringLiteral("   "), 1), QStringLiteral("make test"));

    // Enter after it unless the box is cleared.
    QVERIFY(window.enterBox().isChecked() && window.buttons().back().enter);
    window.enterBox().click();
    QVERIFY(!window.buttons().back().enter);

    // Its middle click runs nothing until it is given a command of its own;
    // the click's command stays as it is.
    window.setEditingMiddle(true);
    QVERIFY(!window.buttons().back().middle.has_value());
    window.setCommand(Kind::Action, QStringLiteral("split-left"));
    QCOMPARE(window.buttons().back().middle, (config::ButtonCommand{.kind = Kind::Action, .command = QStringLiteral("split-left"), .enter = true}));
    QCOMPARE(window.buttons().back().command, QStringLiteral("make test"));
    window.clearMiddle();
    QVERIFY(!window.buttons().back().middle.has_value());
    window.setCommand(Kind::Action, QStringLiteral("split-left"));
    window.setEditingMiddle(false);

    // Another one runs a Matute command picked from the list: the actions
    // and New Tab with each layout, narrowed by the search field.
    window.addButton();
    window.setCommand(Kind::Action, QString());
    QVERIFY(window.commandList().count() > 10);
    QTest::keyClicks(&window.commandFilter(), QStringLiteral("new tab: d"));
    QCOMPARE(window.commandList().count(), 1);
    window.commandList().setCurrentRow(0);
    QCOMPARE(window.buttons().back().kind, Kind::Layout);
    QCOMPARE(window.buttons().back().command, QStringLiteral("dev"));
    window.setIcon(QStringLiteral("md-rocket"));

    // Moved first, the default ones removed, then saved: the file gets the
    // list, the rest stays.
    for (int i = 0; i < 6; ++i) {
        window.moveButton(-1);
    }

    QCOMPARE(window.currentRow(), 0);
    window.setCurrentRow(1);

    for (int i = 0; i < 5; ++i) {
        window.removeButton();
    }

    QVERIFY(window.save());
    QVERIFY(!window.hasUnsavedChanges());
    QCOMPARE(store.settings().buttons.size(), std::size_t{2});
    QCOMPARE(store.settings().buttons.front().icon, QStringLiteral("md-rocket"));
    QCOMPARE(store.settings().buttons.back().kind, Kind::Run);
    QVERIFY(!store.settings().buttons.back().enter);
    QVERIFY(read().startsWith(QStringLiteral("# mine\nfont.size = 13\ninterface.buttons = [\n")));
    QVERIFY(read().contains(QStringLiteral("run = \"make test\", enter = false, middle = { action = \"split-left\" } }")));
    QVERIFY(read().contains(QStringLiteral("[layouts.dev]\nshape = \"a | b\"")));

    // Removing and reverting; a change of the file shows when nothing is unsaved.
    window.removeButton();
    QCOMPARE(window.buttons().size(), std::size_t{1});
    window.revert();
    QCOMPARE(window.buttons().size(), std::size_t{2});
    QVERIFY(store.save(QStringLiteral("font.size = 13\ninterface.buttons = []\n")));
    QVERIFY(window.buttons().empty());

    // Restore Defaults brings the default buttons back. Saved, they aren't
    // written down: the setting leaves the file, so the row follows the
    // defaults of later versions.
    window.restoreDefaults();
    QCOMPARE(window.buttons(), config::Settings().buttons);
    QVERIFY(window.hasUnsavedChanges());
    QVERIFY(window.save());
    QVERIFY(!window.hasUnsavedChanges());
    QCOMPARE(store.settings().buttons, config::Settings().buttons);
    QCOMPARE(read(), QStringLiteral("font.size = 13\n"));

    // The settings editor completes a button's icon and action.
    SettingsWindow settings(store);
    settings.show();
    CodeEditor& editor = settings.fileEditor();
    editor.setPlainText(QStringLiteral("interface.buttons = [\n"));
    editor.moveCursor(QTextCursor::End);
    QTest::keyClicks(&editor, QStringLiteral("{ icon = \"md-rocke"));
    QVERIFY(!editor.completionItems().empty());
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("md-rocket"));
    QTest::keyClick(&editor, Qt::Key_Return);
    QTest::keyClicks(&editor, QStringLiteral(", action = \"split-r"));
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("split-right"));
}

void TestSettingsWindow::keyBindingsWindowEdits()
{
    using config::Action;
    using Kind = config::ButtonKind;
    const QKeyCombination f2(Qt::NoModifier, Qt::Key_F2);
    const QKeyCombination newTabKey(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_T);
    write(QStringLiteral("# mine\nfont.size = 13\n\n[layouts.dev]\nshape = \"a | b\"\n"));
    SettingsStore store(m_path);
    store.load();
    KeyBindingsWindow window(store);
    window.show();
    QVERIFY(!window.hasUnsavedChanges());
    QCOMPARE(window.keysOf(Action::NewTab), config::defaultKeys(Action::NewTab));

    // Its Shortcuts button shows the Keyboard Shortcuts card over it, without
    // the card's Edit Key Bindings button (this is the editor already).
    window.showShortcuts(false);
    auto* card = window.findChild<Overlay*>();
    QVERIFY(card != nullptr);
    QCOMPARE(card->title(), QStringLiteral("Keyboard Shortcuts"));
    QVERIFY(card->button(QStringLiteral("Edit Key Bindings…")) == nullptr);
    QVERIFY(card->button(QStringLiteral("Close")) != nullptr);
    card->dismiss();

    // The search narrows the rows to the matching actions (by name or key).
    QTest::keyClicks(&window.filterField(), QStringLiteral("split right"));
    int shown = 0;

    for (int row = 0; row < window.list().count(); ++row) {
        shown += !window.list().item(row)->isHidden() && (window.list().item(row)->flags() & Qt::ItemIsSelectable) ? 1 : 0;
    }

    QCOMPARE(shown, 1);

    // Keys match as shown or as the file writes them.
    const auto shownRows = [&window] {
        QStringList labels;

        for (int row = 0; row < window.list().count(); ++row) {
            const QListWidgetItem* item = window.list().item(row);

            if (!item->isHidden() && (item->flags() & Qt::ItemIsSelectable)) {
                labels.append(item->text());
            }
        }

        return labels;
    };

    window.filterField().setText(QStringLiteral("shift+pagedown"));
    QCOMPARE(shownRows(), QStringList{QStringLiteral("Scroll Page Down")});
    window.filterField().setText(QStringLiteral("PgDn"));
    QCOMPARE(shownRows(), QStringList{QStringLiteral("Scroll Page Down")});
    window.filterField().clear();

    // A key the terminal needs is refused; a free one is added.
    window.selectAction(Action::SplitUp);
    QVERIFY(!window.addKey(QKeyCombination(Qt::NoModifier, Qt::Key_A)));
    QVERIFY(window.keysOf(Action::SplitUp).empty());
    QVERIFY(window.addKey(f2));
    QCOMPARE(window.keysOf(Action::SplitUp), std::vector{f2});

    // A key another action has moves here, and the status says from where.
    QVERIFY(window.addKey(newTabKey));
    QVERIFY(window.keysOf(Action::NewTab).empty());
    QVERIFY(window.status().contains(QStringLiteral("New Tab")));

    // Reset to Default takes the default key back.
    window.selectAction(Action::NewTab);
    window.resetKeys();
    QCOMPARE(window.keysOf(Action::NewTab), config::defaultKeys(Action::NewTab));
    QCOMPARE(window.keysOf(Action::SplitUp), std::vector{f2});

    // A shortcut of one's own: not saved without a key and a command.
    window.addShortcut();
    QCOMPARE(window.selectedShortcut(), std::optional(0));
    QVERIFY(!window.save());
    QVERIFY(window.status().contains(QStringLiteral("Shortcut 1")));
    QTest::keyClicks(&window.shellField(), QStringLiteral("git status"));
    QCOMPARE(window.shortcuts().front().command.command, QStringLiteral("git status"));

    // Keys are recorded from the capture field: Ctrl+Alt+G.
    window.startCapture();
    QVERIFY(window.capture().isVisible());
    QTest::keyClick(&window.capture(), Qt::Key_G, Qt::ControlModifier | Qt::AltModifier);
    QVERIFY(!window.capture().isVisible());
    QCOMPARE(window.shortcuts().front().keys, std::vector{QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_G)});

    // Escape cancels a recording.
    window.startCapture();
    QTest::keyClick(&window.capture(), Qt::Key_Escape);
    QVERIFY(!window.capture().isVisible());
    QCOMPARE(window.shortcuts().front().keys.size(), std::size_t{1});

    // Another opens a layout.
    window.addShortcut();
    window.setShortcutCommand(Kind::Layout, QStringLiteral("dev"));
    QVERIFY(window.addKey(QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_D)));

    // Saved: only what differs from the defaults is written, under [keybindings].
    QVERIFY(window.save());
    QVERIFY(!window.hasUnsavedChanges());
    QCOMPARE(store.settings().keysFor(Action::SplitUp), std::vector{f2});
    QCOMPARE(store.settings().customShortcuts.size(), std::size_t{2});
    QCOMPARE(store.settings().customShortcuts.back().command.kind, Kind::Layout);
    QVERIFY(read().startsWith(QStringLiteral("# mine\nfont.size = 13\n")));
    QVERIFY(read().contains(QStringLiteral("[keybindings]\nsplit-up = \"f2\"\ncustom = [\n")));
    QVERIFY(!read().contains(QStringLiteral("new-tab")));

    // Removing and reverting.
    window.selectShortcut(0);
    window.removeShortcut();
    QCOMPARE(window.shortcuts().size(), std::size_t{1});
    window.revert();
    QCOMPARE(window.shortcuts().size(), std::size_t{2});

    // Restore Defaults: the actions' keys only; the shortcuts stay.
    window.restoreDefaults();
    QVERIFY(window.keysOf(Action::SplitUp).empty());
    QCOMPARE(window.shortcuts().size(), std::size_t{2});
    QVERIFY(window.save());
    QVERIFY(!read().contains(QStringLiteral("split-up")));
    QCOMPARE(store.settings().customShortcuts.size(), std::size_t{2});

    // A third runs a combo: its steps typed as one line, checked before saving.
    window.addShortcut();
    QVERIFY(window.addKey(QKeyCombination(Qt::ControlModifier | Qt::AltModifier, Qt::Key_C)));
    window.setShortcutCommand(Kind::Combo, QStringLiteral("new-subtab => run"));
    QCOMPARE(window.comboField().text(), QStringLiteral("new-subtab => run"));
    QVERIFY(!window.save());
    QVERIFY(window.status().contains(QStringLiteral("step 2")));
    QTest::keyClicks(&window.comboField(), QStringLiteral(" claude"));
    QVERIFY(window.save());
    QCOMPARE(store.settings().customShortcuts.size(), std::size_t{3});
    QCOMPARE(store.settings().customShortcuts.back().command, (config::ButtonCommand{.kind = Kind::Combo, .command = QStringLiteral("new-subtab => run claude"), .enter = true}));
    QVERIFY(read().contains(QStringLiteral("combo = \"new-subtab => run claude\" },")));

    // The settings editor completes a shortcut's layout from the file's layouts.
    SettingsWindow settings(store);
    settings.show();
    CodeEditor& editor = settings.fileEditor();
    editor.setPlainText(QStringLiteral("[layouts.dev]\nshape = \"a | b\"\n\n[keybindings]\ncustom = [\n"));
    editor.moveCursor(QTextCursor::End);
    QTest::keyClicks(&editor, QStringLiteral("{ keys = \"f8\", layout = \"d"));
    QVERIFY(!editor.completionItems().empty());
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("dev"));

    // And a combo's steps: a keyword (with its space) before the actions,
    // an action's name, then the layout after "layout ".
    editor.setPlainText(QStringLiteral("[layouts.dev]\nshape = \"a | b\"\n\n[keybindings]\ncustom = [\n"));
    editor.moveCursor(QTextCursor::End);
    QTest::keyClicks(&editor, QStringLiteral("{ keys = \"f8\", combo = \"r"));
    QVERIFY(!editor.completionItems().empty());
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("run "));
    QTest::keyClicks(&editor, QStringLiteral("un ls"));
    QVERIFY(editor.completionItems().empty());
    QTest::keyClicks(&editor, QStringLiteral(" => new-su"));
    QVERIFY(!editor.completionItems().empty());
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("new-subtab"));
    QTest::keyClicks(&editor, QStringLiteral("btab => layout d"));
    QVERIFY(!editor.completionItems().empty());
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("dev"));

    // A step taken leaves the string open for the next one, which is
    // offered right after "=>".
    editor.acceptCompletion(0);
    QVERIFY(editor.toPlainText().endsWith(QStringLiteral("combo = \"run ls => new-subtab => layout dev")));
    QTest::keyClicks(&editor, QStringLiteral(" => "));
    QVERIFY(editor.completionItems().size() > 10);
    QCOMPARE(editor.completionItems().front().insert, QStringLiteral("run "));
}

void TestSettingsWindow::ctrlSlashTogglesComments()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    CodeEditor& editor = window.fileEditor();
    editor.setPlainText(QStringLiteral("[font]\n  size = 13\n\n  family = \"Mono\"\nend = 1\n"));

    // Lines 2-4 selected down to the start of line 5, which isn't taken.
    // Comments go at the smallest indentation; the blank line stays blank.
    QTextCursor cursor(editor.document()->findBlockByNumber(1));
    cursor.setPosition(editor.document()->findBlockByNumber(4).position(), QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
    QTest::keyClick(&editor, Qt::Key_Slash, Qt::ControlModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("[font]\n  # size = 13\n\n  # family = \"Mono\"\nend = 1\n"));

    // Whole lines stay selected, "# " included.
    QCOMPARE(editor.textCursor().selectionStart(), editor.document()->findBlockByNumber(1).position());

    // Again: every line is a comment, so they're uncommented.
    QTest::keyClick(&editor, Qt::Key_Slash, Qt::ControlModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("[font]\n  size = 13\n\n  family = \"Mono\"\nend = 1\n"));

    // Mixed lines get commented; Shift is allowed (layouts with a shifted '/').
    editor.setPlainText(QStringLiteral("# a = 1\nb = 2\n"));
    editor.selectAll();
    QTest::keyClick(&editor, Qt::Key_Slash, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("# # a = 1\n# b = 2\n"));

    // No selection: just the cursor's line, and a '#' without a space too.
    editor.setPlainText(QStringLiteral("a = 1\n#b = 2\n"));
    editor.goTo(2, 3);
    QTest::keyClick(&editor, Qt::Key_Slash, Qt::ControlModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nb = 2\n"));

    // One undo step brings it all back.
    editor.undo();
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\n#b = 2\n"));

    // The read-only reference is left alone.
    window.showReference();
    const QString reference = window.referenceView().toPlainText();
    QTest::keyClick(&window.referenceView(), Qt::Key_Slash, Qt::ControlModifier);
    QCOMPARE(window.referenceView().toPlainText(), reference);
}

void TestSettingsWindow::lineCommands()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    CodeEditor& editor = window.fileEditor();
    const QString text = QStringLiteral("a = 1\nbb = 2\nccc = 3\nd = 4");
    const auto line = [&editor](int number) {
        return editor.document()->findBlockByNumber(number).position();
    };

    // Ctrl+Shift+K: the cursor's line goes, the cursor keeps its column on the
    // line that takes its place; one undo step brings it back.
    editor.setPlainText(text);
    editor.goTo(2, 4);
    QTest::keyClick(&editor, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nccc = 3\nd = 4"));
    QCOMPARE(editor.textCursor().position(), line(1) + 3);
    editor.undo();
    QCOMPARE(editor.toPlainText(), text);

    // The last line takes the line break before it.
    editor.goTo(4, 1);
    QTest::keyClick(&editor, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nbb = 2\nccc = 3"));
    QCOMPARE(editor.textCursor().blockNumber(), 2);

    // Lines 2-3 selected down to the start of line 4, which isn't taken.
    editor.setPlainText(text);
    QTextCursor cursor(editor.document());
    cursor.setPosition(line(1) + 1);
    cursor.setPosition(line(3), QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
    QTest::keyClick(&editor, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nd = 4"));

    // Alt+Up/Down move the selected lines and keep them selected.
    editor.setPlainText(text);
    cursor = QTextCursor(editor.document());
    cursor.setPosition(line(1) + 1);
    cursor.setPosition(line(2) + 2, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
    QTest::keyClick(&editor, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nd = 4\nbb = 2\nccc = 3"));
    QCOMPARE(editor.textCursor().selectedText(), QStringLiteral("b = 2 cc"));

    // Nothing below the last line: no change.
    QTest::keyClick(&editor, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nd = 4\nbb = 2\nccc = 3"));
    QTest::keyClick(&editor, Qt::Key_Up, Qt::AltModifier);
    QTest::keyClick(&editor, Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("bb = 2\nccc = 3\na = 1\nd = 4"));
    QCOMPARE(editor.textCursor().selectedText(), QStringLiteral("b = 2 cc"));

    // Just the cursor: up then down brings the line and the cursor back.
    editor.setPlainText(text);
    editor.goTo(3, 2);
    QTest::keyClick(&editor, Qt::Key_Up, Qt::AltModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\nccc = 3\nbb = 2\nd = 4"));
    QCOMPARE(editor.textCursor().position(), line(1) + 1);
    QTest::keyClick(&editor, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(editor.toPlainText(), text);
    QCOMPARE(editor.textCursor().position(), line(2) + 1);

    // Alt+Shift+Down copies below and selects the copy; Alt+Shift+Up copies
    // and keeps the selection on the upper one.
    editor.setPlainText(text);
    editor.goTo(1, 3);
    QTest::keyClick(&editor, Qt::Key_Down, Qt::AltModifier | Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\na = 1\nbb = 2\nccc = 3\nd = 4"));
    QCOMPARE(editor.textCursor().position(), line(1) + 2);
    editor.goTo(5, 2);
    QTest::keyClick(&editor, Qt::Key_Up, Qt::AltModifier | Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("a = 1\na = 1\nbb = 2\nccc = 3\nd = 4\nd = 4"));
    QCOMPARE(editor.textCursor().position(), line(4) + 1);

    // Ctrl+X with nothing selected cuts the whole line; pasting it with
    // nothing selected puts it above the cursor's line.
    editor.setPlainText(text);
    editor.goTo(1, 2);
    QTest::keyClick(&editor, Qt::Key_X, Qt::ControlModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("bb = 2\nccc = 3\nd = 4"));
    editor.goTo(3, 3);
    editor.paste();
    QCOMPARE(editor.toPlainText(), QStringLiteral("bb = 2\nccc = 3\na = 1\nd = 4"));
    QCOMPARE(editor.textCursor().position(), line(3) + 2);

    // Shift+Delete cuts too; with a selection it's the usual cut.
    editor.goTo(2, 1);
    QTest::keyClick(&editor, Qt::Key_Delete, Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral("bb = 2\na = 1\nd = 4"));
    cursor = QTextCursor(editor.document());
    cursor.setPosition(0);
    cursor.setPosition(2, QTextCursor::KeepAnchor);
    editor.setTextCursor(cursor);
    QTest::keyClick(&editor, Qt::Key_Delete, Qt::ShiftModifier);
    QCOMPARE(editor.toPlainText(), QStringLiteral(" = 2\na = 1\nd = 4"));

    // A plain paste of that goes inside the line.
    editor.goTo(2, 2);
    editor.paste();
    QCOMPARE(editor.toPlainText(), QStringLiteral(" = 2\nabb = 1\nd = 4"));

    // Ctrl+C copies the line in the read-only reference, which doesn't change.
    window.showReference();
    CodeEditor& reference = window.referenceView();
    const QString before = reference.toPlainText();
    reference.goTo(1, 1);
    QTest::keyClick(&reference, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QGuiApplication::clipboard()->text(), reference.document()->firstBlock().text() + QLatin1Char('\n'));
    QTest::keyClick(&reference, Qt::Key_X, Qt::ControlModifier);
    QTest::keyClick(&reference, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    QTest::keyClick(&reference, Qt::Key_Down, Qt::AltModifier);
    QCOMPARE(reference.toPlainText(), before);
}

void TestSettingsWindow::searchFollowsTheShownTab()
{
    write(QStringLiteral("[font]\nsize = 13\n\n[colors]\ncursor = \"#ffffff\"\n"));
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // My Settings: Ctrl+F goes to its own field and searches the file.
    QTest::keyClick(&window.fileEditor(), Qt::Key_F, Qt::ControlModifier);
    QVERIFY(window.fileSearch().hasFocus());
    QTest::keyClicks(&window.fileSearch(), QStringLiteral("CURSOR"));
    QCOMPARE(window.fileEditor().textCursor().selectedText(), QStringLiteral("cursor"));
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 4);

    // Nothing found: the cursor stays and the status says so.
    QTest::keyClicks(&window.fileSearch(), QStringLiteral("zzz"));
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 4);
    QVERIFY(window.statusText().startsWith(QStringLiteral("No match")));

    // Enter wraps around to the first match.
    window.fileSearch().setText(QStringLiteral("s"));
    QTest::keyClick(&window.fileSearch(), Qt::Key_Return);
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 1);

    // F3 goes forward ("[colors]"), Shift+F3 back, and again wraps to the
    // last match ("cursor"); Shift+Enter is back too.
    QTest::keyClick(&window.fileSearch(), Qt::Key_F3);
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 3);
    QTest::keyClick(&window.fileSearch(), Qt::Key_F3, Qt::ShiftModifier);
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 1);
    QTest::keyClick(&window.fileSearch(), Qt::Key_F3, Qt::ShiftModifier);
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 4);
    QTest::keyClick(&window.fileSearch(), Qt::Key_Return, Qt::ShiftModifier);
    QCOMPARE(window.fileEditor().textCursor().blockNumber(), 3);

    // Escape goes back to the editor, the caret at the match's end and
    // nothing left selected.
    const int matchEnd = window.fileEditor().textCursor().selectionEnd();
    QTest::keyClick(&window.fileSearch(), Qt::Key_Escape);
    QVERIFY(window.fileEditor().hasFocus());
    QVERIFY(!window.fileEditor().textCursor().hasSelection());
    QCOMPARE(window.fileEditor().textCursor().position(), matchEnd);

    // Reference: Ctrl+F goes to the reference's field, taking the selection.
    window.showReference();
    const QTextCursor found = window.referenceView().document()->find(QStringLiteral("scrollback-lines"));
    QVERIFY(!found.isNull());
    window.referenceView().setTextCursor(found);
    QTest::keyClick(&window.referenceView(), Qt::Key_F, Qt::ControlModifier);
    QVERIFY(window.referenceSearch().hasFocus());
    QCOMPARE(window.referenceSearch().text(), QStringLiteral("scrollback-lines"));
    QVERIFY(window.isReferenceShown());
    QCOMPARE(window.fileSearch().text(), QStringLiteral("s"));
}

void TestSettingsWindow::missingFileStartsFromTemplate()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    QCOMPARE(window.fileEditor().toPlainText(), config::newFileTemplate());
    QVERIFY(!window.hasUnsavedChanges());
    QVERIFY(window.statusText().contains(QStringLiteral("No settings file yet")));
    QVERIFY(window.save());
    QCOMPARE(read(), config::newFileTemplate());
}

void TestSettingsWindow::restartSettingsAreNamedOnSave()
{
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);
    window.fileEditor().setPlainText(QStringLiteral("[interface]\nscale = 1.5\n"));
    QVERIFY(window.save());
    QVERIFY(window.statusText().contains(QStringLiteral("interface.scale takes effect when you reopen the window")));

    // Saving again without changing it doesn't repeat that.
    window.fileEditor().setPlainText(QStringLiteral("[interface]\nscale = 1.5\n[font]\nsize = 12\n"));
    QVERIFY(window.save());
    QVERIFY(!window.statusText().contains(QStringLiteral("interface.scale")));
}

void TestSettingsWindow::outsideChangeReloadsOrAsks()
{
    write(QStringLiteral("[font]\nsize = 14\n"));
    SettingsStore store(m_path);
    store.load();
    SettingsWindow window(store);

    // Nothing unsaved: the new text is taken.
    write(QStringLiteral("[font]\nsize = 15\n"));
    QTRY_COMPARE(window.fileEditor().toPlainText(), QStringLiteral("[font]\nsize = 15\n"));
    QVERIFY(!window.hasUnsavedChanges());

    // Unsaved edits are kept, and the status says the file changed.
    window.fileEditor().setPlainText(QStringLiteral("[font]\nsize = 20\n"));
    write(QStringLiteral("[font]\nsize = 16\n"));
    QTRY_VERIFY(window.statusText().contains(QStringLiteral("changed on disk")));
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("[font]\nsize = 20\n"));
    QCOMPARE(store.settings().fontSize, 16.0);
}

void TestSettingsWindow::mainWindowAppliesAndShowsBanner()
{
    const QByteArray saved = qgetenv("MATUTE_CONFIG_DIR");
    qputenv("MATUTE_CONFIG_DIR", m_dir->path().toLocal8Bit());
    write(QStringLiteral("[font]\nsize = 17\n[notifications]\ndesktop = false\n"));

    {
        MainWindow window;
        QCOMPARE(window.settingsStore().path(), m_path);
        window.settingsStore().load();
        QCOMPARE(theme::settings().fontSize, 17.0);
        QVERIFY(!theme::settings().desktopNotifications);
        QCOMPARE(theme::terminalFont().pointSizeF(), 17.0);

        // Under a zoom, the terminal font shrinks back to its on-screen size.
        theme::setInterfaceScale(2.0);
        QCOMPARE(theme::terminalFont().pointSizeF(), 8.5);
        theme::setInterfaceScale(1.0);
        QVERIFY(!window.settingsBanner().isVisibleTo(&window));

        // A broken file: the banner, and the settings stay.
        write(QStringLiteral("[font]\nsize = \"huge\"\n"));
        QTRY_VERIFY(window.settingsBanner().isVisibleTo(&window));
        QVERIFY(window.settingsBanner().message().contains(QStringLiteral("previous settings")));
        QCOMPARE(theme::settings().fontSize, 17.0);

        // Opening the settings window hides it and shows the problem.
        window.openSettings(2);
        QVERIFY(window.settingsWindow() != nullptr);
        QVERIFY(!window.settingsBanner().isVisibleTo(&window));
        QCOMPARE(window.settingsWindow()->fileEditor().textCursor().blockNumber(), 1);
        window.settingsWindow()->close();
    }

    qputenv("MATUTE_CONFIG_DIR", saved);
}

void TestSettingsWindow::backgroundSwitcherWritesTheFile()
{
    const QByteArray saved = qgetenv("MATUTE_CONFIG_DIR");
    qputenv("MATUTE_CONFIG_DIR", m_dir->path().toLocal8Bit());
    write(QStringLiteral("[font]\nsize = 17  # big\n"));

    {
        MainWindow window;
        window.settingsStore().load();
        BackgroundSwitcher& switcher = *window.sidebar().backgroundSwitcher();
        const QList<IconButton*> arrows = switcher.findChildren<IconButton*>();
        QCOMPARE(arrows.size(), 2);

        // From "off", next starts at the first preset; the setting is added
        // to the file, the rest of it kept.
        QTest::mouseClick(arrows.at(1), Qt::LeftButton);
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("plasma"));
        QCOMPARE(read(), QStringLiteral("background.animation = \"plasma\"\n\n[font]\nsize = 17  # big\n"));

        // Then it's replaced in place.
        QTest::mouseClick(arrows.at(1), Qt::LeftButton);
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("drift"));
        QCOMPARE(read(), QStringLiteral("background.animation = \"drift\"\n\n[font]\nsize = 17  # big\n"));

        // Previous wraps around past the first preset to the last.
        QTest::mouseClick(arrows.at(0), Qt::LeftButton);
        QTest::mouseClick(arrows.at(0), Qt::LeftButton);
        QCOMPARE(theme::settings().backgroundAnimation, QString(config::kBackgroundAnimations.back()));

        // "Random" names the preset it is showing, and the arrows step
        // from that one to a fixed preset.
        window.setBackgroundAnimation(QStringLiteral("random"));
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("random"));
        QVERIFY(read().contains(QStringLiteral("animation = \"random\"")));
        switcher.setShownPreset(QStringLiteral("drift"));
        QCOMPARE(switcher.label(), QStringLiteral("Random · Drift"));
        QTest::mouseClick(arrows.at(1), Qt::LeftButton);
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("ink"));
        QCOMPARE(switcher.label(), QStringLiteral("Ink"));

        // The Next Background action steps like the right arrow.
        window.runAction(Action::NextBackground);
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("stars"));
        QVERIFY(read().contains(QStringLiteral("animation = \"stars\"")));

        // With "random" it only picks again: the file keeps saying random.
        // One preset to pick from leaves no doubt which.
        write(QStringLiteral("background.animation = \"random\"\nbackground.rotate-set = [\"mist\"]\n"));
        window.settingsStore().load();
        QCOMPARE(switcher.label(), QStringLiteral("Random · Mist"));
        window.runAction(Action::NextBackground);
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("random"));
        QCOMPARE(switcher.label(), QStringLiteral("Random · Mist"));
        QVERIFY(read().contains(QStringLiteral("animation = \"random\"")));

        // The menu's Off turns it off.
        window.setBackgroundAnimation(QStringLiteral("off"));
        QVERIFY(!theme::backgroundAnimated());
        QVERIFY(read().contains(QStringLiteral("animation = \"off\"")));
    }

    theme::setSettings(config::Settings{});
    qputenv("MATUTE_CONFIG_DIR", saved);
}

void TestSettingsWindow::switcherTooltipsGoAbove()
{
    const QByteArray saved = qgetenv("MATUTE_CONFIG_DIR");
    qputenv("MATUTE_CONFIG_DIR", m_dir->path().toLocal8Bit());

    {
        MainWindow window;
        window.resize(900, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        BackgroundSwitcher& switcher = *window.sidebar().backgroundSwitcher();
        QWidget* previous = switcher.previousButton();

        // A tooltip event shows ours (not QToolTip's) above the button,
        // inside the window horizontally.
        QHelpEvent help(QEvent::ToolTip, QPoint(4, 4), previous->mapToGlobal(QPoint(4, 4)));
        QCoreApplication::sendEvent(previous, &help);
        const QLabel& tip = switcher.tips().label();
        QVERIFY(tip.isVisible());
        QCOMPARE(tip.text(), QStringLiteral("Previous Background"));
        QVERIFY(tip.geometry().bottom() < previous->mapToGlobal(QPoint(0, 0)).y());
        QVERIFY(tip.geometry().left() >= window.mapToGlobal(QPoint(0, 0)).x());

        // Leaving the button hides it.
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(previous, &leave);
        QVERIFY(!tip.isVisible());
    }

    qputenv("MATUTE_CONFIG_DIR", saved);
}

void TestSettingsWindow::titleBarFollowsTheSetting()
{
    const QByteArray saved = qgetenv("MATUTE_CONFIG_DIR");
    qputenv("MATUTE_CONFIG_DIR", m_dir->path().toLocal8Bit());
    write(QStringLiteral("[font]\nsize = 12\n"));

    {
        MainWindow window;
        window.settingsStore().load();

        // On by default: the title bar has the menu and the action buttons,
        // the sidebar's header and action row are gone.
        QVERIFY(window.titleBar().isVisibleTo(&window));
        QVERIFY(window.titleBar().actions().isVisibleTo(&window));
        QVERIFY(!window.sidebar().header()->isVisibleTo(&window));
        QVERIFY(!window.sidebar().actions().isVisibleTo(&window));

        // Off: both go back to the top of the sidebar.
        write(QStringLiteral("[interface]\ntitlebar = false\n"));
        QTRY_VERIFY(!theme::settings().titleBar);
        QVERIFY(!window.titleBar().isVisibleTo(&window));
        QVERIFY(window.sidebar().header()->isVisibleTo(&window));
        QVERIFY(window.sidebar().actions().isVisibleTo(&window));

        // Fullscreen keeps the title bar.
        write(QStringLiteral("[interface]\ntitlebar = true\n"));
        QTRY_VERIFY(theme::settings().titleBar);
        QVERIFY(window.titleBar().isVisibleTo(&window));
        window.setWindowState(Qt::WindowFullScreen);
        QVERIFY(window.titleBar().isVisibleTo(&window));
        window.setWindowState(Qt::WindowNoState);
        QVERIFY(window.titleBar().isVisibleTo(&window));
    }

    // The sidebar's header row: the action buttons sit right of the menu
    // button, which shows its wordmark only when the whole row fits, and the
    // sidebar never gets narrower than the row's icons.
    {
        Sidebar sidebar;

        // The default buttons, whatever settings the tests before left.
        sidebar.actions().setButtons(config::Settings().buttons);
        sidebar.setHeaderVisible(true);
        sidebar.resize(theme::kSidebarWidth, 600);
        sidebar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sidebar));
        QTRY_VERIFY(!sidebar.header()->wordmarkVisible());
        QVERIFY(sidebar.actions().x() > sidebar.header()->geometry().right());
        QVERIFY(sidebar.actions().x() - sidebar.header()->geometry().right() < 10);
        QVERIFY(sidebar.minimumWidth() >= sidebar.header()->minimumSizeHint().width() + sidebar.actions().sizeHint().width());
        sidebar.resize(400, 600);
        QTRY_VERIFY(sidebar.header()->wordmarkVisible());
        QTRY_COMPARE(sidebar.header()->width(), sidebar.header()->fullWidth());
        sidebar.setHeaderVisible(false);
        QCOMPARE(sidebar.minimumWidth(), theme::kSidebarMinWidth);
    }

    theme::setSettings(config::Settings{});
    qputenv("MATUTE_CONFIG_DIR", saved);
}

void TestSettingsWindow::titleInfoSkipsRepeatedDirectory()
{
    const QString home = QDir::homePath();
    PaneInfo pane;
    pane.title = QStringLiteral("vim main.cpp");
    pane.cwd = home + QStringLiteral("/code/matute");

    // A title without the directory gets it shortened; split position passes through.
    TitleInfo info = makeTitleInfo(pane, 2, 3);
    QCOMPARE(info.location, QStringLiteral("~/code/matute"));
    QCOMPARE(info.paneIndex, 2);
    QCOMPARE(info.paneCount, 3);
    QVERIFY(info.agentSummary.isEmpty());

    // A shell title that already shows the directory (short or full) doesn't repeat it.
    pane.title = QStringLiteral("dev@box: ~/code/matute");
    QVERIFY(makeTitleInfo(pane, 1, 1).location.isEmpty());
    pane.title = QStringLiteral("dev@box: ") + pane.cwd;
    QVERIFY(makeTitleInfo(pane, 1, 1).location.isEmpty());

    // Only a whole path counts: a deeper or longer path in the title doesn't hide it.
    pane.title = QStringLiteral("dev@box: ~/code/matute/src");
    QCOMPARE(makeTitleInfo(pane, 1, 1).location, QStringLiteral("~/code/matute"));
    pane.title = QStringLiteral("dev@box: ~/code/matute-old");
    QCOMPARE(makeTitleInfo(pane, 1, 1).location, QStringLiteral("~/code/matute"));

    // The home directory itself shows in full, unless the title already shows it as "~".
    pane.cwd = home;
    pane.title = QStringLiteral("htop");
    QCOMPARE(makeTitleInfo(pane, 1, 1).location, home);
    pane.title = QStringLiteral("dev@box: ~");
    QVERIFY(makeTitleInfo(pane, 1, 1).location.isEmpty());
    QCOMPARE(displayDirectory(home + QStringLiteral("/code")), QStringLiteral("~/code"));
    QCOMPARE(displayDirectory(QStringLiteral("/srv/builds")), QStringLiteral("/srv/builds"));

    // With interface.shorten-home off every directory shows in full; a
    // title with either form still hides it.
    config::Settings full;
    full.shortenHome = false;
    theme::setSettings(full);
    pane.cwd = home + QStringLiteral("/code/matute");
    pane.title = QStringLiteral("htop");
    QCOMPARE(makeTitleInfo(pane, 1, 1).location, pane.cwd);
    pane.title = QStringLiteral("dev@box: ~/code/matute");
    QVERIFY(makeTitleInfo(pane, 1, 1).location.isEmpty());
    theme::setSettings(config::Settings{});

    // Inside ssh the remote host and directory replace the local one.
    pane.title = QStringLiteral("htop");
    pane.remoteHost = QStringLiteral("buildbox");
    pane.remoteCwd = QStringLiteral("/srv/builds");
    QCOMPARE(makeTitleInfo(pane, 1, 1).location, QStringLiteral("buildbox:/srv/builds"));

    // Agent status shows only when there is one; idle shows nothing.
    pane.agentName = QStringLiteral("claude");
    pane.agentState = protocol::AgentState::NeedsInput;
    pane.agentMessage = QStringLiteral("Permission: Bash");
    info = makeTitleInfo(pane, 1, 1);
    QCOMPARE(info.agentState, protocol::AgentState::NeedsInput);
    QCOMPARE(info.agentSummary, QStringLiteral("Claude needs your input \u00B7 Permission: Bash"));
    pane.agentState = protocol::AgentState::Idle;
    info = makeTitleInfo(pane, 1, 1);
    QCOMPARE(info.agentState, protocol::AgentState::None);
    QVERIFY(info.agentSummary.isEmpty());
}

namespace {

// Types into a field as the user would (replacing what it holds).
void typeInto(QLineEdit& field, const QString& text)
{
    field.selectAll();

    if (text.isEmpty()) {
        QTest::keyClick(&field, Qt::Key_Backspace);
    } else {
        QTest::keyClicks(&field, text);
    }
}

const QString kLayoutsFile = QStringLiteral(
    "[font]\n"
    "size = 14\n"
    "\n"
    "# the one I use\n"
    "[layouts.dev]\n"
    "shape = \"editor:60 | (shell / logs)\"  # wide editor\n"
    "focus = \"shell\"\n"
    "\n"
    "[layouts.dev.panes]\n"
    "editor = { command = \"nvim .\" }\n"
    "\n"
    "[layouts.pair]\n"
    "shape = \"_ | _\"\n"
);

} // namespace

void TestSettingsWindow::layoutsWindowEditsAndSaves()
{
    write(kLayoutsFile);
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.isEditable());
    QCOMPARE(window.layouts().size(), std::size_t{2});
    QCOMPARE(window.layoutList().count(), 2);
    QCOMPARE(window.currentLayout(), 0);
    QCOMPARE(window.idField().text(), QStringLiteral("dev"));
    QCOMPARE(window.shapeField().text(), QStringLiteral("editor:60 | (shell / logs)"));
    QCOMPARE(window.paneNameField().text(), QStringLiteral("editor"));
    QCOMPARE(window.commandEdit().toPlainText(), QStringLiteral("nvim ."));
    QVERIFY(!window.hasUnsavedChanges());
    QVERIFY(!window.saveButton().isEnabled());

    // Nothing to save: the file isn't touched.
    QVERIFY(!window.save());
    QCOMPARE(read(), kLayoutsFile);

    // The second layout gets a tab name and a directory; the first is left alone.
    window.selectLayout(1);
    QCOMPARE(window.idField().text(), QStringLiteral("pair"));
    typeInto(window.tabNameField(), QStringLiteral("Pair"));
    typeInto(window.directoryField(), QStringLiteral("~/code"));
    QVERIFY(window.hasUnsavedChanges());
    QVERIFY(window.saveButton().isEnabled());
    QVERIFY(window.save());
    QVERIFY(!window.hasUnsavedChanges());
    QVERIFY(window.statusText().startsWith(QStringLiteral("Saved")));

    // Only that layout was rewritten: the other keeps its comments, the
    // settings around them stay, and the new layouts are in effect.
    QCOMPARE(
        read(),
        QStringLiteral(
            "[font]\n"
            "size = 14\n"
            "\n"
            "# the one I use\n"
            "[layouts.dev]\n"
            "shape = \"editor:60 | (shell / logs)\"  # wide editor\n"
            "focus = \"shell\"\n"
            "\n"
            "[layouts.dev.panes]\n"
            "editor = { command = \"nvim .\" }\n"
            "\n"
            "[layouts.pair]\n"
            "shape = \"_ | _\"\n"
            "name = \"Pair\"\n"
            "cwd = \"~/code\"\n"
        )
    );

    QCOMPARE(store.settings().layouts.size(), std::size_t{2});
    QCOMPARE(store.settings().layouts.at(1).name, QStringLiteral("Pair"));
    QCOMPARE(store.settings().fontSize, 14.0);

    // Revert drops unsaved edits.
    typeInto(window.tabNameField(), QStringLiteral("Other"));
    QVERIFY(window.hasUnsavedChanges());
    window.revert();
    QVERIFY(!window.hasUnsavedChanges());
    QCOMPARE(window.currentLayout(), 1);
    QCOMPARE(window.tabNameField().text(), QStringLiteral("Pair"));

    // Removing every layout takes them out of the file.
    window.removeLayout();
    window.removeLayout();
    QCOMPARE(window.currentLayout(), -1);
    QVERIFY(window.save());
    QCOMPARE(read(), QStringLiteral("[font]\nsize = 14\n"));
    QVERIFY(store.settings().layouts.empty());
}

void TestSettingsWindow::layoutsWindowIcon()
{
    write(kLayoutsFile);
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.selectLayout(1);
    QVERIFY(window.iconField().value().isEmpty());

    // The picker starts empty: the built-in symbols, nothing highlighted, so
    // Choose is off.
    Overlay* dialog = window.openIconPicker(false);
    QVERIFY(dialog != nullptr);
    auto* picker = dialog->findChild<IconPicker*>();
    QVERIFY(picker != nullptr);
    QVERIFY(!picker->items().empty());
    QCOMPARE(picker->currentIndex(), -1);
    QVERIFY(!dialog->button(QStringLiteral("Choose"))->isEnabled());

    // Typing narrows it, the exact name first; Down moves a row; Enter chooses.
    QTest::keyClicks(&picker->field(), QStringLiteral("rocket"));
    QCOMPARE(picker->currentIndex(), 0);
    QCOMPARE(picker->value(), QStringLiteral("rocket"));
    QVERIFY(dialog->button(QStringLiteral("Choose"))->isEnabled());

    if (picker->items().size() > 10) {
        QTest::keyClick(&picker->field(), Qt::Key_Down);
        QCOMPARE(picker->currentIndex(), 10);
        QTest::keyClick(&picker->field(), Qt::Key_Up);
    }

    QTest::keyClick(&picker->field(), Qt::Key_Return);
    QCOMPARE(window.layouts().at(1).icon, QStringLiteral("rocket"));
    QCOMPARE(window.iconField().value(), QStringLiteral("rocket"));
    QVERIFY(window.hasUnsavedChanges());
    QVERIFY(window.save());
    QVERIFY(read().contains(QStringLiteral("[layouts.pair]\nshape = \"_ | _\"\nicon = \"rocket\"\n")));
    QCOMPARE(store.settings().layouts.at(1).icon, QStringLiteral("rocket"));

    // Nothing matches: nothing to choose, and Enter does nothing.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    dialog = window.openIconPicker(false);
    picker = dialog->findChild<IconPicker*>();
    QCOMPARE(picker->field().text(), QStringLiteral("rocket"));
    picker->field().setText(QStringLiteral("zzzzqqqq"));
    QCOMPARE(picker->currentIndex(), -1);
    QTest::keyClick(&picker->field(), Qt::Key_Return);
    QVERIFY(dialog->isVisible());

    // A letter is a value too; Automatic clears it.
    picker->field().setText(QStringLiteral("j"));
    QCOMPARE(picker->items().front().text, QStringLiteral("J"));
    QVERIFY(!picker->items().front().symbol);
    dialog->button(QStringLiteral("Automatic"))->click();
    QVERIFY(window.layouts().at(1).icon.isEmpty());

    // A tab's icon (the glyph itself) shows by its name.
    IconPicker standalone;
    standalone.setValue(QStringLiteral("\U000F0463"));
    QCOMPARE(standalone.field().text(), QStringLiteral("md-rocket"));
    QCOMPARE(standalone.value(), QStringLiteral("md-rocket"));
}

void TestSettingsWindow::layoutsWindowBackground()
{
    write(kLayoutsFile);
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.selectLayout(1);
    QCOMPARE(window.backgroundButton().text(), QStringLiteral("Default"));

    // A background shows by its title and is saved by its name; a name this
    // version doesn't have is none.
    window.setLayoutBackground(QStringLiteral("kaleido"));
    QCOMPARE(window.backgroundButton().text(), QStringLiteral("Kaleido"));
    QVERIFY(window.hasUnsavedChanges());
    QVERIFY(window.save());
    QVERIFY(read().contains(QStringLiteral("[layouts.pair]\nshape = \"_ | _\"\nbackground = \"kaleido\"\n")));
    QCOMPARE(store.settings().layouts.at(1).background, QStringLiteral("kaleido"));
    window.setLayoutBackground(QStringLiteral("nope"));
    QVERIFY(window.layouts().at(1).background.isEmpty());
    QCOMPARE(window.backgroundButton().text(), QStringLiteral("Default"));
}

void TestSettingsWindow::layoutsWindowDiagram()
{
    // No file yet: the first layout starts from the template.
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(window.layouts().empty());
    window.addLayout();
    QCOMPARE(window.idField().text(), QStringLiteral("layout"));
    QCOMPARE(window.shapeField().text(), QStringLiteral("_"));
    typeInto(window.idField(), QStringLiteral("work"));
    QCOMPARE(window.layoutList().item(0)->text(), QStringLiteral("work"));

    // Splits select the new pane; the shape text follows.
    QVERIFY(window.splitPane(config::ShapeNode::Kind::SideBySide));
    QCOMPARE(window.shapeField().text(), QStringLiteral("_ | _"));
    QCOMPARE(window.currentPane(), (config::ShapePath{1}));
    QVERIFY(window.splitPane(config::ShapeNode::Kind::Stacked));
    QCOMPARE(window.shapeField().text(), QStringLiteral("_ | (_ / _)"));
    QCOMPARE(window.currentPane(), (config::ShapePath{1, 1}));

    // A click on a pane selects it.
    ShapeDiagram& diagram = window.diagram();
    QTest::mouseClick(&diagram, Qt::LeftButton, {}, diagram.paneRect({0}).center());
    QCOMPARE(window.currentPane(), (config::ShapePath{0}));

    // Dragging the gap between the two columns to the left gives sizes.
    const QPoint gap = diagram.dividerCenter({}, 0);
    QVERIFY(!gap.isNull());
    QTest::mousePress(&diagram, Qt::LeftButton, {}, gap);
    QTest::mouseMove(&diagram, gap - QPoint(diagram.width() / 5, 0));
    QTest::mouseRelease(&diagram, Qt::LeftButton, {}, gap - QPoint(diagram.width() / 5, 0));
    const config::ShapeNode& shape = window.layouts().front().shape;
    QVERIFY(shape.children.at(0).size.has_value());
    QVERIFY(*shape.children.at(0).size < 45);
    QCOMPARE(*shape.children.at(0).size + *shape.children.at(1).size, 100.0);
    QVERIFY(window.shapeField().text().contains(QLatin1Char(':')));

    // A double-click on it evens the group out again.
    QTest::mouseDClick(&diagram, Qt::LeftButton, {}, diagram.dividerCenter({}, 0));
    QCOMPARE(window.shapeField().text(), QStringLiteral("_ | (_ / _)"));

    // The shape as text draws the same diagram; a broken one is explained
    // and can't be saved, and the last good shape stays shown.
    typeInto(window.shapeField(), QStringLiteral("main:70 / (a | b"));
    QVERIFY(window.shapeMessage().contains(QStringLiteral("never closed")));
    QVERIFY(!window.saveButton().isEnabled());
    QVERIFY(!window.save());
    typeInto(window.shapeField(), QStringLiteral("main:70 / (a | b)"));
    QVERIFY(window.shapeMessage().isEmpty());
    QCOMPARE(window.layouts().front().shape.kind, config::ShapeNode::Kind::Stacked);
    QVERIFY(!diagram.paneRect({1, 1}).isEmpty());

    // Removing a pane collapses its group.
    window.selectPane({1, 0});
    QCOMPARE(window.paneNameField().text(), QStringLiteral("a"));
    QVERIFY(window.removePane());
    QCOMPARE(window.shapeField().text(), QStringLiteral("main:70 / b"));
    QCOMPARE(window.currentPane(), (config::ShapePath{1}));

    // More panes than a layout may have: refused, with the reason.
    for (int i = 0; i < config::kMaxLayoutPanes - 2; ++i) {
        QVERIFY(window.splitPane(config::ShapeNode::Kind::Stacked));
    }

    QVERIFY(!window.splitPane(config::ShapeNode::Kind::Stacked));
    QVERIFY(window.shapeMessage().contains(QStringLiteral("too many panes"), Qt::CaseInsensitive));
    QCOMPARE(config::shapePanes(window.layouts().front().shape).size(), static_cast<std::size_t>(config::kMaxLayoutPanes));

    // Saved into a file that didn't exist.
    typeInto(window.shapeField(), QStringLiteral("main:70 / b"));
    QVERIFY(window.save());
    QVERIFY(read().startsWith(config::newFileTemplate()));
    QVERIFY(read().endsWith(QStringLiteral("\n[layouts.work]\nshape = \"main:70 / b\"\n")));
    QCOMPARE(store.settings().layouts.size(), std::size_t{1});
}

void TestSettingsWindow::layoutsWindowPaneDetails()
{
    write(QStringLiteral("[layouts.dev]\nshape = \"_ | side\"\n"));
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // A command on an unnamed pane names it (details belong to a name).
    QVERIFY(window.paneNameField().text().isEmpty());
    QVERIFY(!window.execBox().isEnabled());
    window.commandEdit().setPlainText(QStringLiteral("make watch"));
    QCOMPARE(window.paneNameField().text(), QStringLiteral("pane"));
    QCOMPARE(window.shapeField().text(), QStringLiteral("pane | side"));
    QCOMPARE(window.layouts().front().panes.at(QStringLiteral("pane")).command, QStringLiteral("make watch"));

    // Several lines are several commands; empty lines at the end don't count.
    window.commandEdit().setPlainText(QStringLiteral("cd src\nmake watch\n\n"));
    QCOMPARE(window.layouts().front().panes.at(QStringLiteral("pane")).command, QStringLiteral("cd src\nmake watch"));

    // exec needs the command, hold needs exec.
    QVERIFY(window.execBox().isEnabled());
    QVERIFY(!window.holdBox().isEnabled());
    window.execBox().click();
    QVERIFY(window.holdBox().isEnabled());
    window.holdBox().click();
    QVERIFY(window.layouts().front().panes.at(QStringLiteral("pane")).hold);
    typeInto(window.paneDirectoryField(), QStringLiteral("build"));

    // Renaming keeps the details, as it is typed. A name another pane has
    // is refused: the layout keeps the last good one ("sid"), and the field
    // goes back to it when it is left.
    typeInto(window.paneNameField(), QStringLiteral("watch"));
    QCOMPARE(window.shapeField().text(), QStringLiteral("watch | side"));
    QVERIFY(window.layouts().front().panes.contains(QStringLiteral("watch")));
    QVERIFY(!window.layouts().front().panes.contains(QStringLiteral("pane")));
    typeInto(window.paneNameField(), QStringLiteral("side"));
    QVERIFY(window.shapeMessage().contains(QStringLiteral("already named")));
    QCOMPARE(window.paneNameField().text(), QStringLiteral("side"));
    QCOMPARE(window.shapeField().text(), QStringLiteral("sid | side"));
    Q_EMIT window.paneNameField().editingFinished();
    QCOMPARE(window.paneNameField().text(), QStringLiteral("sid"));
    QVERIFY(window.shapeMessage().isEmpty());

    // A pane with details can't lose its name.
    typeInto(window.paneNameField(), QString());
    QVERIFY(window.shapeMessage().contains(QStringLiteral("needs a name")));
    Q_EMIT window.paneNameField().editingFinished();
    QCOMPARE(window.paneNameField().text(), QStringLiteral("sid"));
    typeInto(window.paneNameField(), QStringLiteral("watch"));
    QVERIFY(window.layouts().front().panes.at(QStringLiteral("watch")).hold);

    // The first pane has the focus unless another takes it.
    QVERIFY(window.focusBox().isChecked());
    window.selectPane({1});
    QVERIFY(!window.focusBox().isChecked());
    QVERIFY(window.commandEdit().toPlainText().isEmpty());
    window.focusBox().click();
    QCOMPARE(window.layouts().front().focus, QStringLiteral("side"));
    window.selectPane({0});
    QVERIFY(!window.focusBox().isChecked());
    window.focusBox().click();
    QVERIFY(window.layouts().front().focus.isEmpty());

    // Unchecking exec drops hold with it.
    window.execBox().click();
    QVERIFY(!window.holdBox().isChecked());
    window.execBox().click();
    window.selectPane({1});
    window.focusBox().click();
    QVERIFY(window.save());

    QCOMPARE(
        read(),
        QStringLiteral(
            "[layouts.dev]\n"
            "shape = \"watch | side\"\n"
            "focus = \"side\"\n"
            "\n"
            "[layouts.dev.panes]\n"
            "watch = { command = [\"cd src\", \"make watch\"], cwd = \"build\", exec = true }\n"
        )
    );

    // A removed pane takes its details and the focus along.
    QVERIFY(window.removePane());
    QCOMPARE(window.shapeField().text(), QStringLiteral("watch"));
    QVERIFY(window.layouts().front().focus.isEmpty());
    window.selectPane({});
    QVERIFY(window.removePane() == false);
}

void TestSettingsWindow::layoutsWindowListAndProblems()
{
    write(kLayoutsFile);
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // A copy sits after its original, under a name of its own.
    window.duplicateLayout();
    QCOMPARE(window.currentLayout(), 1);
    QCOMPARE(window.idField().text(), QStringLiteral("dev-copy"));
    QCOMPARE(window.commandEdit().toPlainText(), QStringLiteral("nvim ."));
    QCOMPARE(window.layoutList().count(), 3);

    // Two layouts can't share a name, and one needs a name at all.
    typeInto(window.idField(), QStringLiteral("pair"));
    QVERIFY(window.statusText().contains(QStringLiteral("Two layouts are named")));
    QVERIFY(!window.saveButton().isEnabled());
    QVERIFY(!window.save());
    typeInto(window.idField(), QString());
    QVERIFY(window.statusText().contains(QStringLiteral("needs a name")));
    QCOMPARE(window.layoutList().item(1)->text(), QStringLiteral("(no name)"));
    typeInto(window.idField(), QStringLiteral("dev 2"));
    QVERIFY(window.saveButton().isEnabled());

    // Moving changes the order in the file; the list's rows select.
    window.moveLayout(1);
    QCOMPARE(window.currentLayout(), 2);
    window.moveLayout(1);
    QCOMPARE(window.currentLayout(), 2);
    window.layoutList().setCurrentRow(0);
    QCOMPARE(window.idField().text(), QStringLiteral("dev"));
    window.addLayout();
    QCOMPARE(window.currentLayout(), 3);
    QCOMPARE(window.idField().text(), QStringLiteral("layout"));
    QVERIFY(window.save());
    QCOMPARE(store.settings().layouts.size(), std::size_t{4});
    QCOMPARE(store.settings().layouts.at(0).id, QStringLiteral("dev"));
    QCOMPARE(store.settings().layouts.at(1).id, QStringLiteral("pair"));
    QCOMPARE(store.settings().layouts.at(2).id, QStringLiteral("dev 2"));
    QCOMPARE(store.settings().layouts.at(2).panes.at(QStringLiteral("editor")).command, QStringLiteral("nvim ."));
    QCOMPARE(store.settings().layouts.at(3).id, QStringLiteral("layout"));
    QVERIFY(read().contains(QStringLiteral("# the one I use\n[layouts.dev]\nshape = \"editor:60 | (shell / logs)\"  # wide editor\n")));
    QVERIFY(read().contains(QStringLiteral("[layouts.\"dev 2\"]\n")));
}

// A layout's subtabs: typed or picked, checked against the layouts there
// are, and following a layout that is renamed or removed.
void TestSettingsWindow::layoutsWindowSubtabs()
{
    write(kLayoutsFile);
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCOMPARE(window.idField().text(), QStringLiteral("dev"));
    QVERIFY(window.subtabsField().text().isEmpty());

    // The picker offers the other layouts.
    QCOMPARE(window.subtabChoices(), QStringList{QStringLiteral("pair")});
    QVERIFY(window.addSubtabButton().isEnabled());
    window.addSubtab(QStringLiteral("pair"));
    QCOMPARE(window.subtabsField().text(), QStringLiteral("pair"));
    QCOMPARE(window.layouts().at(0).subtabs, QStringList{QStringLiteral("pair")});

    // Typed: commas or spaces; a name no layout has, or its own, stops Save.
    typeInto(window.subtabsField(), QStringLiteral("pair, nope"));
    QVERIFY(window.statusText().contains(QStringLiteral("no layout “nope”")));
    QVERIFY(!window.saveButton().isEnabled());
    typeInto(window.subtabsField(), QStringLiteral("pair dev"));
    QVERIFY(window.statusText().contains(QStringLiteral("its own subtab")));
    typeInto(window.subtabsField(), QStringLiteral("pair  pair"));
    QCOMPARE(window.layouts().at(0).subtabs, (QStringList{QStringLiteral("pair"), QStringLiteral("pair")}));
    QVERIFY(window.saveButton().isEnabled());

    // Renaming the layout it names follows through, also when the typing
    // passes through another layout's name ("dev") and no name at all.
    window.selectLayout(1);
    typeInto(window.idField(), QStringLiteral("dev"));
    QCOMPARE(window.layouts().at(0).subtabs, (QStringList{QStringLiteral("de"), QStringLiteral("de")}));
    typeInto(window.idField(), QString());
    QCOMPARE(window.layouts().at(0).subtabs, (QStringList{QStringLiteral("de"), QStringLiteral("de")}));
    typeInto(window.idField(), QStringLiteral("duo"));
    QCOMPARE(window.layouts().at(0).subtabs, (QStringList{QStringLiteral("duo"), QStringLiteral("duo")}));
    QVERIFY(window.save());
    QCOMPARE(store.settings().layouts.at(0).subtabs, (QStringList{QStringLiteral("duo"), QStringLiteral("duo")}));
    QVERIFY(read().contains(QStringLiteral("subtabs = [\"duo\", \"duo\"]\n")));
    window.selectLayout(0);
    QCOMPARE(window.subtabsField().text(), QStringLiteral("duo, duo"));

    // Removing it leaves no layout naming it.
    window.selectLayout(1);
    window.removeLayout();
    QVERIFY(window.layouts().at(0).subtabs.isEmpty());
    QVERIFY(window.subtabsField().text().isEmpty());
    QVERIFY(!window.addSubtabButton().isEnabled());
    QVERIFY(window.save());
    QVERIFY(!read().contains(QStringLiteral("subtabs")));
}

void TestSettingsWindow::layoutsWindowBlockedAndOutsideChanges()
{
    // A file with errors: nothing to edit, and the reason shown.
    write(QStringLiteral("[font]\nsize = \"huge\"\n\n[layouts.dev]\nshape = \"a | b\"\n"));
    SettingsStore store(m_path);
    store.load();
    LayoutsWindow window(store);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(!window.isEditable());
    QVERIFY(window.blockedReason().contains(QStringLiteral("errors")));
    QVERIFY(window.layouts().empty());
    window.addLayout();
    QVERIFY(window.layouts().empty());
    QVERIFY(!window.save());
    QSignalSpy settingsRequested(&window, &LayoutsWindow::settingsRequested);
    const QList<TextButton*> buttons = window.findChildren<TextButton*>();

    const auto openSettings = std::ranges::find_if(buttons, [&window](const TextButton* button) {
        return button->text() == QStringLiteral("Open Settings") && button->isVisibleTo(&window);
    });

    QVERIFY(openSettings != buttons.end());
    (*openSettings)->click();
    QCOMPARE(settingsRequested.count(), 1);

    // Fixed from outside: the layouts show up.
    write(QStringLiteral("[font]\nsize = 14\n\n[layouts.dev]\nshape = \"a | b\"\n"));
    QTRY_VERIFY(window.isEditable());
    QCOMPARE(window.layouts().size(), std::size_t{1});

    // Nothing unsaved: outside changes are taken.
    write(QStringLiteral("[font]\nsize = 14\n\n[layouts.dev]\nshape = \"a | b | c\"\n"));
    QTRY_COMPARE(window.shapeField().text(), QStringLiteral("a | b | c"));

    // Unsaved edits stay, and the status says the file changed.
    typeInto(window.tabNameField(), QStringLiteral("Mine"));
    write(QStringLiteral("[font]\nsize = 15\n\n[layouts.dev]\nshape = \"a / b\"\n"));
    QTRY_VERIFY(window.statusText().contains(QStringLiteral("changed on disk")));
    QCOMPARE(window.shapeField().text(), QStringLiteral("a | b | c"));
    QCOMPARE(window.tabNameField().text(), QStringLiteral("Mine"));

    // Save replaces the file's layouts and keeps its other settings.
    QVERIFY(window.save());
    QCOMPARE(read(), QStringLiteral("[font]\nsize = 15\n\n[layouts.dev]\nshape = \"a | b | c\"\nname = \"Mine\"\n"));

    // Layouts written in a form that can't be replaced are left to Settings.
    write(QStringLiteral("[layouts]\ndev = { shape = \"a | b\" }\n"));
    QTRY_VERIFY(!window.isEditable());
    QVERIFY(window.blockedReason().contains(QStringLiteral("inline table")));
    QCOMPARE(store.settings().layouts.size(), std::size_t{1});
}

void TestSettingsWindow::layoutsWindowFromTheMainWindow()
{
    const QByteArray saved = qgetenv("MATUTE_CONFIG_DIR");
    qputenv("MATUTE_CONFIG_DIR", m_dir->path().toLocal8Bit());
    write(kLayoutsFile);

    {
        MainWindow window;
        window.settingsStore().load();
        QVERIFY(window.layoutsWindow() == nullptr);
        window.runAction(Action::Layouts);
        LayoutsWindow* layouts = window.layoutsWindow();
        QVERIFY(layouts != nullptr);
        QVERIFY(layouts->isVisible());
        QCOMPARE(layouts->layouts().size(), std::size_t{2});

        // One window: asking again raises it.
        window.openLayouts();
        QCOMPARE(window.layoutsWindow(), layouts);

        // A save is in effect at once (the New Tab picker reads these).
        layouts->selectLayout(1);
        layouts->removeLayout();
        QVERIFY(layouts->save());
        QCOMPARE(theme::settings().layouts.size(), std::size_t{1});

        // "Open Settings" shows the same file as text.
        Q_EMIT layouts->settingsRequested();
        QVERIFY(window.settingsWindow() != nullptr);
        QVERIFY(window.settingsWindow()->fileEditor().toPlainText().contains(QStringLiteral("[layouts.dev]")));
        window.settingsWindow()->close();
        layouts->close();
    }

    theme::setSettings(config::Settings{});
    qputenv("MATUTE_CONFIG_DIR", saved);
}

QTEST_MAIN(TestSettingsWindow)
#include "test_settings_window.moc"
