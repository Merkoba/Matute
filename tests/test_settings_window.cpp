// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/background_switcher.h"
#include "client/code_editor.h"
#include "client/controls.h"
#include "client/main_window.h"
#include "client/settings_store.h"
#include "client/settings_window.h"
#include "client/sidebar.h"
#include "client/tab_list.h"
#include "client/theme.h"
#include "client/title_bar.h"
#include "config/config_file.h"

#include <QDir>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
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
    void saveRefusesErrors();
    void saveConfirmsWarnings();
    void fixReplacesTypo();
    void copyFromReference();
    void ctrlSlashTogglesComments();
    void searchFollowsTheShownTab();
    void missingFileStartsFromTemplate();
    void restartSettingsAreNamedOnSave();
    void outsideChangeReloadsOrAsks();
    void mainWindowAppliesAndShowsBanner();
    void backgroundSwitcherWritesTheFile();
    void switcherTooltipsGoAbove();
    void titleBarFollowsTheSetting();
    void titleInfoSkipsRepeatedDirectory();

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

    // Put the cursor on "size = 11.0" in the reference.
    const QTextCursor found = window.referenceView().document()->find(QStringLiteral("size = "));
    QVERIFY(!found.isNull());
    window.referenceView().setTextCursor(found);
    QVERIFY(window.copyCurrentSetting());
    QVERIFY(!window.isReferenceShown());
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("[colors]\ncursor = \"#ffffff\"\n\n[font]\nsize = 11.0\n"));

    // The value is selected, so typing replaces it.
    QCOMPARE(window.fileEditor().textCursor().selectedText(), QStringLiteral("11.0"));
    QTest::keyClicks(&window.fileEditor(), QStringLiteral("15"));
    QCOMPARE(window.fileEditor().toPlainText(), QStringLiteral("[colors]\ncursor = \"#ffffff\"\n\n[font]\nsize = 15\n"));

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
        QCOMPARE(read(), QStringLiteral("[font]\nsize = 17  # big\n\n[background]\nanimation = \"plasma\"\n"));

        // Then it's replaced in place.
        QTest::mouseClick(arrows.at(1), Qt::LeftButton);
        QCOMPARE(theme::settings().backgroundAnimation, QStringLiteral("drift"));
        QVERIFY(read().endsWith(QStringLiteral("[background]\nanimation = \"drift\"\n")));

        // Previous wraps around past the first preset to the last.
        QTest::mouseClick(arrows.at(0), Qt::LeftButton);
        QTest::mouseClick(arrows.at(0), Qt::LeftButton);
        QCOMPARE(theme::settings().backgroundAnimation, QString(config::kBackgroundAnimations.back()));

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

        // On by default: the title bar has the menu, the sidebar header is gone.
        QVERIFY(window.titleBar().isVisibleTo(&window));
        QVERIFY(!window.sidebar().header()->isVisibleTo(&window));

        // Off: the menu goes back to the top of the sidebar.
        write(QStringLiteral("[interface]\ntitlebar = false\n"));
        QTRY_VERIFY(!theme::settings().titleBar);
        QVERIFY(!window.titleBar().isVisibleTo(&window));
        QVERIFY(window.sidebar().header()->isVisibleTo(&window));

        // Fullscreen keeps the title bar.
        write(QStringLiteral("[interface]\ntitlebar = true\n"));
        QTRY_VERIFY(theme::settings().titleBar);
        QVERIFY(window.titleBar().isVisibleTo(&window));
        window.setWindowState(Qt::WindowFullScreen);
        QVERIFY(window.titleBar().isVisibleTo(&window));
        window.setWindowState(Qt::WindowNoState);
        QVERIFY(window.titleBar().isVisibleTo(&window));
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

QTEST_MAIN(TestSettingsWindow)
#include "test_settings_window.moc"
