// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/settings_window.h"

#include "client/code_editor.h"
#include "client/controls.h"
#include "client/overlay.h"
#include "client/settings_store.h"
#include "client/theme.h"
#include "config/config_file.h"
#include "config/tab_symbols.h"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QTabBar>
#include <QTextBlock>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <iterator>

namespace matute::client {

namespace {

constexpr QSize kWindowSize(920, 660);

// Typing pause before the text is checked again.
constexpr int kCheckDelayMs = 300;

// The problem list shows about this many rows before scrolling.
constexpr int kProblemListHeight = 112;

constexpr int kBarHeight = 52;
constexpr int kSearchWidth = 240;

QString shortenHomePath(const QString& path)
{
    const QString home = QDir::homePath();
    return path.startsWith(home + QLatin1Char('/')) ? QLatin1Char('~') + path.mid(home.size()) : path;
}

QRgb severityColor(config::Severity severity)
{
    switch (severity) {
    case config::Severity::Error:
        return theme::kDanger;
    case config::Severity::Warning:
        return theme::kStateAttention;
    case config::Severity::Hint:
        break;
    }

    return theme::kTextMuted;
}

// A small filled circle in a severity color (problem list rows).
QIcon dotIcon(QRgb color, qreal dpr)
{
    constexpr int kSize = 12;
    QPixmap pixmap(QSize(kSize, kSize) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme::color(color));
    painter.drawEllipse(QRectF(3, 3, 6, 6));
    return {pixmap};
}

QString plural(int count, const QString& word)
{
    return QStringLiteral("%1 %2%3").arg(count).arg(word, count == 1 ? QString() : QStringLiteral("s"));
}

// Nerd Font names that complete `typed`, each shown with its glyph.
std::vector<CompletionItem> glyphCompletions(const QString& typed)
{
    constexpr std::size_t kLimit = 60;
    std::vector<CompletionItem> items;

    for (const config::NerdFontGlyph& glyph : config::tabSymbolCandidates(typed, kLimit)) {
        const QString name = QString::fromLatin1(glyph.name);
        items.push_back(CompletionItem{.label = QString::fromUcs4(&glyph.codePoint, 1) + QStringLiteral("  ") + name, .insert = name});
    }

    return items;
}

// Action names ([keybindings]) that complete `typed`, each with its label:
// the names that start with it, then those that only contain it.
std::vector<CompletionItem> actionCompletions(const QString& typed)
{
    std::vector<CompletionItem> starting;
    std::vector<CompletionItem> containing;

    for (const config::ActionSpec& spec : config::actionSpecs()) {
        const QString name = spec.name;
        CompletionItem item{.label = name + QStringLiteral("  ") + spec.label, .insert = name};

        if (name.startsWith(typed, Qt::CaseInsensitive)) {
            starting.push_back(std::move(item));
        } else if (name.contains(typed, Qt::CaseInsensitive)) {
            containing.push_back(std::move(item));
        }
    }

    starting.insert(starting.end(), std::make_move_iterator(containing.begin()), std::make_move_iterator(containing.end()));
    return starting;
}

// The settings editor's completion: Nerd Font names for an icon being typed
// (a [tabs.symbols] value, a layout's icon, a button's icon) and action
// names for a button's action. Something typed first, unless asked with
// Ctrl+Space.
std::optional<Completion> settingsCompletion(const QString& text, int position, bool explicitly)
{
    if (const auto symbol = config::tabSymbolCompletionAt(text, position)) {
        if (symbol->typed.isEmpty() && !explicitly) {
            return std::nullopt;
        }

        return Completion{.start = static_cast<int>(symbol->start), .items = glyphCompletions(symbol->typed)};
    }

    const auto button = config::buttonCompletionAt(text, position);

    if (!button || (button->typed.isEmpty() && !explicitly)) {
        return std::nullopt;
    }

    const bool icon = button->field == config::ButtonCompletion::Field::Icon;
    return Completion{.start = static_cast<int>(button->start), .items = icon ? glyphCompletions(button->typed) : actionCompletions(button->typed)};
}

// A search field for a tab's bar. Escape goes back to the text it
// searches, the caret where the match was (no selection left behind).
QLineEdit* setUpSearchField(QLineEdit* field, const QString& placeholder, CodeEditor* editor)
{
    field->setPlaceholderText(placeholder);
    field->setFixedWidth(kSearchWidth);
    field->setClearButtonEnabled(true);
    field->setFont(theme::uiFont(theme::kUiTextPx));

    field->setStyleSheet(QStringLiteral("QLineEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 6px; padding: 5px 8px; "
                                        "selection-background-color: %4; } QLineEdit:focus { border-color: %5; }")
                             .arg(
                                 theme::color(theme::kBgCard).name(),
                                 theme::color(theme::kText).name(),
                                 theme::color(theme::kBorder).name(),
                                 theme::color(theme::kSelection).name(QColor::HexArgb),
                                 theme::color(theme::kAccent).name()
                             ));

    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), field);
    escape->setContext(Qt::WidgetShortcut);

    QObject::connect(escape, &QShortcut::activated, editor, [editor] {
        QTextCursor cursor = editor->textCursor();
        cursor.clearSelection();
        editor->setTextCursor(cursor);
        editor->setFocus();
    });

    return field;
}

QLabel* makeLabel(QRgb color, int pixelSize = theme::kUiTextPx)
{
    auto* label = new QLabel();
    label->setFont(theme::uiFont(pixelSize));
    label->setTextFormat(Qt::PlainText);
    label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
    return label;
}

// A bottom bar: sidebar background with a hairline on top.
QWidget* makeBar()
{
    auto* bar = new QWidget();
    bar->setObjectName(QStringLiteral("bar"));
    bar->setAttribute(Qt::WA_StyledBackground);
    bar->setFixedHeight(kBarHeight);

    bar->setStyleSheet(QStringLiteral("#bar { background: %1; border-top: 1px solid %2; }")
                           .arg(theme::color(theme::kBgSidebar).name(), theme::color(theme::kBorder).name()));

    return bar;
}

} // namespace

SettingsWindow::SettingsWindow(SettingsStore& store, QWidget* parent)
    : QWidget(parent, Qt::Window)
    , m_store(store)
    , m_tabs(new QTabBar())
    , m_path(makeLabel(theme::kTextMuted, theme::kUiSmallPx + 1))
    , m_pages(new QStackedWidget())
    , m_editor(new CodeEditor())
    , m_fileSearch(new QLineEdit())
    , m_problems(new QListWidget())
    , m_problemsToggle(new TextButton(QString(), TextButton::Kind::Flat))
    , m_status(makeLabel(theme::kTextMuted))
    , m_fix(new TextButton(QString(), TextButton::Kind::Normal))
    , m_reload(new TextButton(QStringLiteral("Reload from Disk"), TextButton::Kind::Normal))
    , m_revert(new TextButton(QStringLiteral("Revert"), TextButton::Kind::Normal))
    , m_save(new TextButton(QStringLiteral("Save"), TextButton::Kind::Primary))
    , m_reference(new CodeEditor())
    , m_search(new QLineEdit())
    , m_referenceStatus(makeLabel(theme::kTextMuted))
    , m_copy(new TextButton(QStringLiteral("Copy to My Settings"), TextButton::Kind::Primary))
    , m_checkTimer(new QTimer(this))
{
    setWindowTitle(QStringLiteral("Matute Settings"));
    resize(kWindowSize);
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(QStringLiteral("SettingsWindow { background: %1; }").arg(theme::color(theme::kBgTerminal).name()));

    // Header: the two tabs and the file's path.
    auto* header = new QWidget();
    header->setObjectName(QStringLiteral("header"));
    header->setAttribute(Qt::WA_StyledBackground);

    header->setStyleSheet(QStringLiteral("#header { background: %1; border-bottom: 1px solid %2; }")
                              .arg(theme::color(theme::kBgSidebar).name(), theme::color(theme::kBorder).name()));

    m_tabs->addTab(QStringLiteral("My Settings"));
    m_tabs->addTab(QStringLiteral("Reference"));
    m_tabs->setDrawBase(false);
    m_tabs->setExpanding(false);
    m_tabs->setFocusPolicy(Qt::NoFocus);
    m_tabs->setFont(theme::uiFont(theme::kUiTextPx, QFont::Medium));

    m_tabs->setStyleSheet(QStringLiteral("QTabBar { background: transparent; }"
                                         "QTabBar::tab { background: transparent; color: %1; padding: 13px 14px 11px 14px; border: none; "
                                         "border-bottom: 2px solid transparent; }"
                                         "QTabBar::tab:hover { color: %2; }"
                                         "QTabBar::tab:selected { color: %2; border-bottom: 2px solid %3; }")
                              .arg(theme::color(theme::kTextMuted).name(), theme::color(theme::kText).name(), theme::color(theme::kAccent).name()));

    m_path->setText(shortenHomePath(m_store.path()));
    m_path->setToolTip(m_store.path());
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(8, 0, 16, 0);
    headerLayout->addWidget(m_tabs);
    headerLayout->addStretch(1);
    headerLayout->addWidget(m_path);

    // My Settings: editor, problems, bar.
    auto* filePage = new QWidget();
    auto* fileLayout = new QVBoxLayout(filePage);
    fileLayout->setContentsMargins(0, 0, 0, 0);
    fileLayout->setSpacing(0);
    fileLayout->addWidget(m_editor, 1);
    m_problems->setFixedHeight(kProblemListHeight);
    m_problems->hide();
    m_problems->setFont(theme::uiFont(theme::kUiTextPx));
    m_problems->setFocusPolicy(Qt::ClickFocus);
    m_problems->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_problems->setTextElideMode(Qt::ElideRight);

    m_problems->setStyleSheet(QStringLiteral("QListWidget { background: %1; color: %2; border: none; border-top: 1px solid %3; padding: 4px 0; outline: none; }"
                                             "QListWidget::item { padding: 3px 8px; border: none; }"
                                             "QListWidget::item:hover { background: %4; }"
                                             "QListWidget::item:selected { background: %5; color: %2; }")
                                  .arg(
                                      theme::color(theme::kBgSidebar).name(),
                                      theme::color(theme::kText).name(),
                                      theme::color(theme::kBorder).name(),
                                      theme::color(theme::kBgHover).name(),
                                      theme::color(theme::kBgActive).name()
                                  ));

    fileLayout->addWidget(m_problems);
    QWidget* fileBar = makeBar();
    buildFileBar(fileBar);
    fileLayout->addWidget(fileBar);

    // Reference: read-only view, search and copy.
    auto* referencePage = new QWidget();
    auto* referenceLayout = new QVBoxLayout(referencePage);
    referenceLayout->setContentsMargins(0, 0, 0, 0);
    referenceLayout->setSpacing(0);
    m_reference->setReadOnly(true);
    m_reference->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    referenceLayout->addWidget(m_reference, 1);
    QWidget* referenceBar = makeBar();
    buildReferenceBar(referenceBar);
    referenceLayout->addWidget(referenceBar);

    m_pages->addWidget(filePage);
    m_pages->addWidget(referencePage);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(header);
    layout->addWidget(m_pages, 1);

    connect(m_tabs, &QTabBar::currentChanged, this, [this](int index) {
        if (index == 1) {
            refreshReference();
        }

        m_pages->setCurrentIndex(index);
        (index == 0 ? m_editor : m_reference)->setFocus();
    });

    m_checkTimer->setSingleShot(true);
    m_checkTimer->setInterval(kCheckDelayMs);
    connect(m_checkTimer, &QTimer::timeout, this, &SettingsWindow::revalidate);

    // Any edit: check again soon, and a pending "save anyway" is off.
    connect(m_editor, &QPlainTextEdit::textChanged, this, [this] {
        m_checkTimer->start();
        m_message.clear();

        if (m_confirmWarnings) {
            m_confirmWarnings = false;
            m_save->setText(QStringLiteral("Save"));
        }

        updateStatus();
    });

    connect(m_editor, &QPlainTextEdit::cursorPositionChanged, this, &SettingsWindow::updateFixButton);
    m_editor->setCompletionProvider(&settingsCompletion);

    connect(m_problems, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        const auto index = item->data(Qt::UserRole).toInt();
        const auto& diagnostics = m_editor->diagnostics();

        if (index >= 0 && static_cast<std::size_t>(index) < diagnostics.size()) {
            const config::Diagnostic& diagnostic = diagnostics.at(static_cast<std::size_t>(index));
            m_editor->goTo(diagnostic.line, diagnostic.column);
        }
    });

    connect(m_problems, &QListWidget::itemDoubleClicked, this, [this] {
        applyFix();
    });

    connect(m_reference, &QPlainTextEdit::cursorPositionChanged, this, &SettingsWindow::updateCopyButton);
    connect(&m_store, &SettingsStore::fileReloaded, this, &SettingsWindow::onFileReloaded);

    const auto shortcut = [this](const QKeySequence& keys, auto run) {
        auto* created = new QShortcut(keys, this);
        connect(created, &QShortcut::activated, this, run);
    };

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_S), [this] {
        if (!isReferenceShown()) {
            save();
        }
    });

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), [this] {
        if (isReferenceShown()) {
            copyCurrentSetting();
        }
    });

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), [this] {
        if (isReferenceShown()) {
            copyCurrentSetting();
        }
    });

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Period), [this] {
        if (!isReferenceShown()) {
            applyFix();
        }
    });

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_F), [this] {
        startSearch();
    });

    shortcut(QKeySequence(Qt::Key_F3), [this] {
        findInShownTab(CodeEditor::FindStep::Next);
    });

    shortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3), [this] {
        findInShownTab(CodeEditor::FindStep::Previous);
    });

    // Shift+Enter in a search field: the previous match (Enter is returnPressed).
    for (QLineEdit* field : {m_fileSearch, m_search}) {
        for (const auto key : {Qt::Key_Return, Qt::Key_Enter}) {
            auto* previous = new QShortcut(QKeySequence(Qt::SHIFT | key), field);
            previous->setContext(Qt::WidgetShortcut);

            connect(previous, &QShortcut::activated, this, [this] {
                findInShownTab(CodeEditor::FindStep::Previous);
            });
        }
    }

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_PageUp), [this] {
        m_tabs->setCurrentIndex(0);
    });

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_PageDown), [this] {
        m_tabs->setCurrentIndex(1);
    });

    shortcut(QKeySequence(Qt::CTRL | Qt::Key_W), [this] {
        close();
    });

    loadFromStore();
}

SettingsWindow::~SettingsWindow() = default;

void SettingsWindow::buildFileBar(QWidget* bar)
{
    setUpSearchField(m_fileSearch, QStringLiteral("Find  Ctrl+F"), m_editor);
    auto* open = new TextButton(QStringLiteral("Open in Editor"), TextButton::Kind::Flat);
    open->setToolTip(QStringLiteral("Open config.toml in your default editor for .toml files"));
    m_fix->hide();
    m_reload->hide();
    m_problemsToggle->hide();
    m_problemsToggle->setToolTip(QStringLiteral("Show or hide the list of problems"));
    m_save->setToolTip(QStringLiteral("Save and apply  Ctrl+S"));

    // Long messages wrap instead of widening the window (the bar fits two lines).
    m_status->setWordWrap(true);

    m_revert->setToolTip(QStringLiteral("Back to the file on disk"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(12, 0, 12, 0);
    layout->setSpacing(8);
    layout->addWidget(m_fileSearch);
    layout->addSpacing(4);
    layout->addWidget(m_status, 1);
    layout->addWidget(m_problemsToggle);
    layout->addWidget(m_fix);
    layout->addWidget(m_reload);
    layout->addWidget(open);
    layout->addWidget(m_revert);
    layout->addWidget(m_save);

    connect(m_save, &TextButton::clicked, this, [this] {
        save();
    });

    connect(m_fix, &TextButton::clicked, this, [this] {
        applyFix();
    });

    connect(m_problemsToggle, &TextButton::clicked, this, [this] {
        setProblemsShown(!m_problemsShown);
    });

    connect(m_reload, &TextButton::clicked, this, [this] {
        loadFromStore();
    });

    connect(m_revert, &TextButton::clicked, this, [this] {
        loadFromStore();
        m_message = QStringLiteral("Reverted to the file on disk.");
        m_messageColor = theme::kTextMuted;
        updateStatus();
    });

    connect(m_fileSearch, &QLineEdit::textEdited, this, [this] {
        findInShownTab(CodeEditor::FindStep::FromSelection);
    });

    connect(m_fileSearch, &QLineEdit::returnPressed, this, [this] {
        findInShownTab(CodeEditor::FindStep::Next);
    });

    connect(open, &TextButton::clicked, this, [this] {
        // The file must exist for an editor to open it.
        if (!QFileInfo::exists(m_store.path())) {
            if (auto written = config::writeConfigText(m_store.path(), m_editor->toPlainText()); !written) {
                setStatus(written.error(), theme::kDanger);
                return;
            }
        }

        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(m_store.path()))) {
            setStatus(QStringLiteral("No editor is set up to open .toml files."), theme::kDanger);
        }
    });
}

void SettingsWindow::buildReferenceBar(QWidget* bar)
{
    setUpSearchField(m_search, QStringLiteral("Search settings  Ctrl+F"), m_reference);
    m_copy->setToolTip(QStringLiteral("Add the setting under the cursor to your file  Ctrl+Enter"));
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(12, 0, 12, 0);
    layout->setSpacing(12);
    layout->addWidget(m_search);
    layout->addWidget(m_referenceStatus, 1);
    layout->addWidget(m_copy);

    connect(m_search, &QLineEdit::textEdited, this, [this] {
        findInShownTab(CodeEditor::FindStep::FromSelection);
    });

    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        findInShownTab(CodeEditor::FindStep::Next);
    });

    connect(m_copy, &TextButton::clicked, this, [this] {
        copyCurrentSetting();
    });
}

void SettingsWindow::showFile(int line, int column)
{
    m_tabs->setCurrentIndex(0);

    if (line > 0) {
        m_editor->goTo(line, column);
    }

    m_editor->setFocus();
}

void SettingsWindow::showReference()
{
    m_tabs->setCurrentIndex(1);
}

bool SettingsWindow::isReferenceShown() const
{
    return m_tabs->currentIndex() == 1;
}

bool SettingsWindow::hasUnsavedChanges() const
{
    return m_editor->toPlainText() != m_baseline;
}

void SettingsWindow::loadFromStore()
{
    // No file yet: start from the template, which counts as unchanged until
    // edited (Save creates the file).
    const bool missing = !QFileInfo::exists(m_store.path()) && m_store.text().isEmpty();
    const QString text = missing ? config::newFileTemplate() : m_store.text();
    m_baseline = text;

    // Keep the view where it was (reloads after an outside edit).
    const int position = m_editor->textCursor().position();
    const int scroll = m_editor->verticalScrollBar()->value();
    m_editor->setPlainText(text);
    QTextCursor cursor = m_editor->textCursor();
    cursor.setPosition(std::min(position, static_cast<int>(text.size())));
    m_editor->setTextCursor(cursor);
    m_editor->verticalScrollBar()->setValue(scroll);
    m_reload->hide();
    revalidate();
}

void SettingsWindow::onFileReloaded()
{
    if (m_store.text() == m_baseline || (!QFileInfo::exists(m_store.path()) && m_store.text().isEmpty())) {
        updateStatus();
        return;
    }

    // Changed on disk: take it if nothing here is unsaved, else ask.
    if (!hasUnsavedChanges()) {
        loadFromStore();
        m_message = QStringLiteral("Reloaded: the file changed on disk.");
        m_messageColor = theme::kTextMuted;
        updateStatus();
        return;
    }

    // Kept until the next edit, like the other messages.
    m_reload->show();
    m_message = QStringLiteral("The file changed on disk. Reload it, or Save to replace it.");
    m_messageColor = theme::kStateAttention;
    updateStatus();
}

void SettingsWindow::revalidate()
{
    m_checkTimer->stop();
    const config::ParseResult result = config::parseSettings(m_editor->toPlainText());
    m_editor->setDiagnostics(result.diagnostics);
    updateProblems();
    updateStatus();
    updateFixButton();
}

void SettingsWindow::updateProblems()
{
    m_problems->clear();
    const qreal dpr = devicePixelRatio();
    const auto& diagnostics = m_editor->diagnostics();

    for (std::size_t i = 0; i < diagnostics.size(); ++i) {
        const config::Diagnostic& diagnostic = diagnostics.at(i);
        const QString where = diagnostic.line > 0 ? QStringLiteral("Line %1").arg(diagnostic.line) : QStringLiteral("File");
        auto* item = new QListWidgetItem(dotIcon(severityColor(diagnostic.severity), dpr), QStringLiteral("%1   %2").arg(where, diagnostic.message));
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setToolTip(diagnostic.replacement.isEmpty() ? diagnostic.message : diagnostic.message + QStringLiteral("\nDouble-click to fix."));

        if (diagnostic.severity == config::Severity::Hint) {
            item->setForeground(theme::color(theme::kTextMuted));
        }

        m_problems->addItem(item);
    }

    updateProblemsToggle();
}

void SettingsWindow::setProblemsShown(bool shown)
{
    m_problemsShown = shown;
    updateProblemsToggle();
}

// The list shows only when asked for and non-empty; the button (with the
// count) only when there is something to list.
void SettingsWindow::updateProblemsToggle()
{
    const int count = m_problems->count();
    m_problems->setVisible(m_problemsShown && count > 0);
    m_problemsToggle->setVisible(count > 0);
    m_problemsToggle->setText(m_problemsShown ? QStringLiteral("Hide Problems") : QStringLiteral("Problems (%1)").arg(count));
}

void SettingsWindow::setStatus(const QString& text, QRgb color)
{
    m_status->setText(text);
    m_status->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(theme::color(color).name()));
}

void SettingsWindow::updateStatus()
{
    if (!m_message.isEmpty()) {
        setStatus(m_message, m_messageColor);
        return;
    }

    const auto& diagnostics = m_editor->diagnostics();

    const auto count = [&diagnostics](config::Severity severity) {
        return static_cast<int>(std::ranges::count(diagnostics, severity, &config::Diagnostic::severity));
    };

    const int errors = count(config::Severity::Error);
    const int warnings = count(config::Severity::Warning);
    QStringList parts;
    QRgb color = theme::kTextMuted;

    if (hasUnsavedChanges()) {
        parts.append(QStringLiteral("Unsaved changes"));
    } else if (!QFileInfo::exists(m_store.path())) {
        parts.append(QStringLiteral("No settings file yet; Save creates it"));
    } else if (m_store.rejected()) {
        parts.append(QStringLiteral("This file has errors, so Matute keeps the previous settings"));
        color = theme::kDanger;
    } else {
        parts.append(QStringLiteral("Saved and applied"));
    }

    if (errors > 0) {
        parts.append(plural(errors, QStringLiteral("error")));
        color = theme::kDanger;
    }

    if (warnings > 0) {
        parts.append(plural(warnings, QStringLiteral("warning")));
        color = errors > 0 ? color : theme::kStateAttention;
    }

    setStatus(parts.join(QStringLiteral(" · ")), color);
}

QString SettingsWindow::statusText() const
{
    return m_status->text();
}

namespace {

// The fix offered: the problem under the cursor if it has one, else the
// selected row's, else the first fixable problem.
const config::Diagnostic* fixCandidate(const CodeEditor& editor, const QListWidget& problems)
{
    const config::Diagnostic* atCursor = editor.diagnosticAt(editor.textCursor().position());

    if (atCursor != nullptr && !atCursor->replacement.isEmpty()) {
        return atCursor;
    }

    const auto& diagnostics = editor.diagnostics();

    if (const QListWidgetItem* item = problems.currentItem()) {
        const auto index = static_cast<std::size_t>(item->data(Qt::UserRole).toInt());

        if (index < diagnostics.size() && !diagnostics.at(index).replacement.isEmpty()) {
            return &diagnostics.at(index);
        }
    }

    const auto found = std::ranges::find_if(diagnostics, [](const config::Diagnostic& diagnostic) {
        return !diagnostic.replacement.isEmpty();
    });

    return found != diagnostics.end() ? &*found : nullptr;
}

} // namespace

void SettingsWindow::updateFixButton()
{
    const config::Diagnostic* candidate = fixCandidate(*m_editor, *m_problems);
    m_fix->setVisible(candidate != nullptr);

    if (candidate != nullptr) {
        m_fix->setText(QStringLiteral("Use “%1”").arg(candidate->replacement));
        m_fix->setToolTip(QStringLiteral("%1  Ctrl+.").arg(candidate->message));
    }
}

bool SettingsWindow::applyFix()
{
    const config::Diagnostic* candidate = fixCandidate(*m_editor, *m_problems);

    if (candidate == nullptr) {
        return false;
    }

    // Copied first: the edit below re-checks the text and replaces the list.
    const config::Diagnostic diagnostic = *candidate;
    const auto [start, end] = m_editor->range(diagnostic);
    QTextCursor cursor(m_editor->document());
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    const QString before = cursor.selectedText();
    cursor.insertText(diagnostic.replacement);
    m_editor->setTextCursor(cursor);
    revalidate();
    m_message = QStringLiteral("Replaced “%1” with “%2”.").arg(before, diagnostic.replacement);
    m_messageColor = theme::kTextMuted;
    updateStatus();
    m_editor->setFocus();
    return true;
}

bool SettingsWindow::save()
{
    revalidate();
    const QString text = m_editor->toPlainText();
    const config::ParseResult result = config::parseSettings(text);
    const int errors = result.count(config::Severity::Error);
    const int warnings = result.count(config::Severity::Warning);

    if (errors > 0) {
        const config::Diagnostic& first = *std::ranges::find(result.diagnostics, config::Severity::Error, &config::Diagnostic::severity);
        m_editor->goTo(first.line, first.column);
        m_message = QStringLiteral("Not saved: fix the %1 first (underlined in red).").arg(plural(errors, QStringLiteral("error")));
        m_messageColor = theme::kDanger;
        setProblemsShown(true);
        updateStatus();
        return false;
    }

    // Warnings: explain once, then the second Save goes through.
    if (warnings > 0 && !m_confirmWarnings) {
        m_confirmWarnings = true;
        m_save->setText(QStringLiteral("Save Anyway"));

        m_message = QStringLiteral("Not saved yet: %1 (those lines would be ignored). Save again to save anyway.")
                        .arg(plural(warnings, QStringLiteral("warning")));

        m_messageColor = theme::kStateAttention;
        setProblemsShown(true);
        updateStatus();
        return false;
    }

    const config::Settings before = m_store.settings();

    if (auto saved = m_store.save(text); !saved) {
        m_message = QStringLiteral("Not saved: %1").arg(saved.error());
        m_messageColor = theme::kDanger;
        updateStatus();
        return false;
    }

    m_baseline = text;
    m_confirmWarnings = false;
    m_save->setText(QStringLiteral("Save"));
    m_reload->hide();
    m_message = warnings > 0 ? QStringLiteral("Saved and applied; the lines with warnings are ignored.") : QStringLiteral("Saved and applied.");
    m_messageColor = theme::kStateDone;

    // Settings that only a restart applies (interface.scale).
    QStringList pending;

    for (const config::SettingSpec& spec : config::settingSpecs()) {
        if (spec.apply == config::Apply::Restart && config::formatValue(spec, before) != config::formatValue(spec, m_store.settings())) {
            pending.append(spec.name());
        }
    }

    if (!pending.isEmpty()) {
        m_message += QStringLiteral(" %1 takes effect when you reopen the window (sessions keep running).").arg(pending.join(QStringLiteral(", ")));
    }
    updateStatus();
    return true;
}

void SettingsWindow::refreshReference()
{
    // Settings the file sets show the user's value; a rejected file shows none.
    const bool valid = !m_store.rejected();
    const std::vector<const config::SettingSpec*> present = valid ? m_store.lastResult().present : std::vector<const config::SettingSpec*>{};
    config::Reference generated = config::buildReference(&m_store.settings(), present);

    if (generated.text == m_generated.text) {
        return;
    }

    const int position = m_reference->textCursor().position();
    const int scroll = m_reference->verticalScrollBar()->value();
    m_generated = std::move(generated);
    m_reference->setPlainText(m_generated.text);
    QTextCursor cursor = m_reference->textCursor();
    cursor.setPosition(std::min(position, static_cast<int>(m_generated.text.size())));
    m_reference->setTextCursor(cursor);
    m_reference->verticalScrollBar()->setValue(scroll);
    updateCopyButton();
}

const config::ReferenceEntry* SettingsWindow::referenceEntryAtCursor() const
{
    return m_generated.entryAt(m_reference->textCursor().blockNumber());
}

namespace {

// "font.size" or "keybindings.new-tab".
QString entryName(const config::ReferenceEntry& entry)
{
    if (entry.spec != nullptr) {
        return entry.spec->name();
    }

    return entry.action ? QStringLiteral("keybindings.") + config::actionSpec(*entry.action).name : QString();
}

} // namespace

void SettingsWindow::updateCopyButton()
{
    const config::ReferenceEntry* entry = referenceEntryAtCursor();
    m_copy->setEnabled(entry != nullptr);

    if (entry == nullptr) {
        m_referenceStatus->setText(QStringLiteral("Put the cursor on a setting to copy it."));
        return;
    }

    // Keybindings apply at once.
    const config::Apply apply = entry->spec != nullptr ? entry->spec->apply : config::Apply::Live;
    m_referenceStatus->setText(QStringLiteral("%1 · %2").arg(entryName(*entry), config::describeApply(apply)));
}

bool SettingsWindow::copyCurrentSetting()
{
    const config::ReferenceEntry* entry = referenceEntryAtCursor();

    // Every entry is a setting or a keybinding; checked so neither is assumed.
    if (entry == nullptr || (entry->spec == nullptr && !entry->action)) {
        return false;
    }

    const QString name = entryName(*entry);
    const QString text = m_editor->toPlainText();

    // A setting is copied with its value in effect for the edited text, so a
    // color comes from the chosen theme rather than Matute's default.
    const auto insertion = entry->action ? config::insertKeyBinding(text, *entry->action) : config::insertSetting(text, *entry->spec, config::parseSettings(text).settings);

    if (!insertion) {
        m_referenceStatus->setText(insertion.error());
        return false;
    }

    // One undoable edit for the whole change.
    if (insertion->inserted) {
        QTextCursor all(m_editor->document());
        all.select(QTextCursor::Document);
        all.insertText(insertion->text);
    }

    showFile();

    // Select a one-line value so typing replaces it.
    QTextCursor cursor = m_editor->textCursor();
    cursor.setPosition(static_cast<int>(insertion->position));
    const QTextBlock block = cursor.block();
    const QString rest = block.text().mid(cursor.positionInBlock());

    if (!rest.startsWith(QLatin1Char('['))) {
        cursor.setPosition(block.position() + block.length() - 1, QTextCursor::KeepAnchor);
    }

    m_editor->setTextCursor(cursor);
    m_editor->centerCursor();
    revalidate();

    m_message = insertion->inserted ? QStringLiteral("Added %1 with its default value. Change it, then Save.").arg(name)
                                    : QStringLiteral("%1 is already in your file; here it is.").arg(name);

    m_messageColor = theme::kTextMuted;
    updateStatus();
    return true;
}

void SettingsWindow::startSearch()
{
    const bool reference = isReferenceShown();
    CodeEditor* editor = reference ? m_reference : m_editor;
    QLineEdit* field = reference ? m_search : m_fileSearch;

    // Like other editors: a selection on one line is what to look for.
    // (selectedText() marks line breaks with U+2029.)
    const QString selected = editor->textCursor().selectedText();

    if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator)) {
        field->setText(selected);
    }

    field->setFocus();
    field->selectAll();
}

void SettingsWindow::findInShownTab(CodeEditor::FindStep step)
{
    const bool reference = isReferenceShown();
    const QString needle = (reference ? m_search : m_fileSearch)->text();

    // F3 with nothing to look for yet: like Ctrl+F.
    if (needle.isEmpty() && step != CodeEditor::FindStep::FromSelection) {
        startSearch();
        return;
    }

    if (needle.isEmpty() || (reference ? m_reference : m_editor)->findText(needle, step)) {
        // A "no match" message from before goes away.
        if (!reference && m_message.startsWith(QStringLiteral("No match"))) {
            m_message.clear();
            updateStatus();
        }

        return;
    }

    if (reference) {
        m_referenceStatus->setText(QStringLiteral("No setting matches “%1”.").arg(needle));
        return;
    }

    m_message = QStringLiteral("No match for “%1”.").arg(needle);
    m_messageColor = theme::kTextMuted;
    updateStatus();
}

void SettingsWindow::closeEvent(QCloseEvent* event)
{
    if (!hasUnsavedChanges()) {
        event->accept();
        return;
    }

    event->ignore();
    auto* confirm = new Overlay(this);
    confirm->setTitle(QStringLiteral("Discard unsaved changes?"));
    confirm->setMessage(QStringLiteral("Your edits to config.toml haven't been saved."));

    confirm->setButtons({
        Overlay::Button{.label = QStringLiteral("Keep Editing"), .cancel = true},
        Overlay::Button{
            .label = QStringLiteral("Discard"),
            .kind = TextButton::Kind::Destructive,
            .run =
                [this] {
                    // Back to the file, so the second close goes through.
                    loadFromStore();
                    close();
                },
            .accept = true,
        },
    });

    confirm->open();
}

SettingsBanner::SettingsBanner(QWidget* parent)
    : QWidget(parent)
    , m_text(makeLabel(theme::kText))
{
    constexpr int kWidth = 460;
    m_text->setWordWrap(true);
    auto* open = new TextButton(QStringLiteral("Open Settings"), TextButton::Kind::Normal);
    auto* dismiss = new IconButton(Icon::X);
    dismiss->setAction(QStringLiteral("Dismiss"));
    auto* layout = new QHBoxLayout(this);

    // Room for the card's shadow around the visible card.
    layout->setContentsMargins(theme::kShadowRadius + 14, theme::kShadowRadius + 10, theme::kShadowRadius + 8, theme::kShadowRadius + 10);
    layout->setSpacing(10);
    layout->addWidget(m_text, 1);
    layout->addWidget(open, 0, Qt::AlignVCenter);
    layout->addWidget(dismiss, 0, Qt::AlignVCenter);
    setFixedWidth(kWidth + (2 * theme::kShadowRadius));
    hide();

    connect(open, &TextButton::clicked, this, [this] {
        hide();
        Q_EMIT openRequested();
    });

    connect(dismiss, &IconButton::clicked, this, &QWidget::hide);
}

SettingsBanner::~SettingsBanner() = default;

QString SettingsBanner::messageFor(const SettingsStore& store, bool applied)
{
    if (!store.readError().isEmpty()) {
        return QStringLiteral("Can't read the settings file: %1").arg(store.readError());
    }

    const config::ParseResult& result = store.lastResult();

    if (const int errors = result.count(config::Severity::Error); errors > 0) {
        return QStringLiteral("config.toml has %1, so Matute is using %2 settings.")
            .arg(plural(errors, QStringLiteral("error")), applied ? QStringLiteral("the previous") : QStringLiteral("the default"));
    }

    if (const int warnings = result.count(config::Severity::Warning); warnings > 0) {
        return QStringLiteral("config.toml: %1 ignored (unknown settings, probably typos).").arg(plural(warnings, QStringLiteral("line")));
    }

    return {};
}

void SettingsBanner::setMessage(const QString& message, bool error)
{
    m_text->setText(message);
    m_error = error;
    adjustSize();
    reposition();
    update();
}

QString SettingsBanner::message() const
{
    return m_text->text();
}

void SettingsBanner::reposition()
{
    if (parentWidget() != nullptr) {
        // Below a pane header, flush right; the shadow margin is the gap.
        move(parentWidget()->width() - width(), theme::kPaneHeaderHeight - (theme::kShadowRadius / 2));
        raise();
    }
}

void SettingsBanner::paintEvent(QPaintEvent* /*event*/)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF card = QRectF(rect()).adjusted(theme::kShadowRadius, theme::kShadowRadius, -theme::kShadowRadius, -theme::kShadowRadius);
    paintCard(painter, card);

    // A colored edge: red when the file isn't applied, amber for warnings.
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme::color(m_error ? theme::kDanger : theme::kStateAttention));
    painter.drawRoundedRect(QRectF(card.left(), card.top(), 3, card.height()).adjusted(0, 6, 0, -6), 1.5, 1.5);
}

} // namespace matute::client
